#include "theme_tool.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "font_subsetter.h"
#include "lottie_import.h"
#include "signature_check.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/check.h"
#include "umbra/theme/compiler.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"
#include "umbra/theme/trust_snapshot.h"
#include "woff2_encoder.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;
namespace base = umbra::base;

constexpr size_t kOfficialFontBytes = size_t{128} << 10;

enum class Command { kCheck, kPack, kCompile, kImportLottie, kVerify };

struct Options {
  Command command = Command::kCheck;
  bool strict = false;
  bool json = false;
  std::string input;
  std::string output;
  std::string slot;
  std::string signature;
  std::string trust;
  std::map<std::string, std::string> colours;
};

struct Result {
  std::vector<theme::Diagnostic> diagnostics;
  int exit_code = kExitOk;
  std::string output;
  std::string digest;
  SignatureCheck signature;
};

constexpr std::string_view kUsage =
    "usage: lux-theme check [--strict] [--json] <folder|bundle>\n"
    "       lux-theme pack [--strict] [--json] [-o <file>] <folder>\n"
    "       lux-theme compile [--strict] [--json] [-o <file>] <folder|bundle>\n"
    "       lux-theme import-lottie [--json] --slot <slot>\n"
    "                               [--colour <#rrggbb>=<token>]...\n"
    "                               -o <folder> <file.json>\n"
    "       lux-theme verify [--json] [--signature <file>] [--trust <file>]\n"
    "                        <bundle>\n"
    "\n"
    "check validates a theme folder or a .lux bundle, including the\n"
    "contrast of every colour pair in every context. With --strict every\n"
    "warning except a contrast warning is an error. pack writes the canonical\n"
    "bundle and prints its SHA-256 digest; without -o it writes\n"
    "<id>-<version>.lux in the current directory. compile resolves every\n"
    "option and palette of a theme ahead of time and writes the data a player\n"
    "embeds; without -o it writes <id>-<version>.luxc. With --json the result\n"
    "is one JSON document on standard output.\n"
    "\n"
    "import-lottie converts the shape layers of a Lottie file into the\n"
    "animation of one slot. It writes animation.json and any decorations\n"
    "under the folder given with -o, and rejects what a theme cannot play.\n"
    "Each animated colour needs a --colour mapping from its #rrggbb value to\n"
    "a colour token such as {color.accent.played}.\n"
    "\n"
    "verify checks the Sigstore signature of a bundle offline and prints who\n"
    "published it. Without --signature it reads <bundle>.sigstore.json, and\n"
    "without --trust it uses the trust snapshot of this build. It is accepted\n"
    "only when the signature verifies; a signature that cannot be evaluated\n"
    "is reported as unverified with the reason.\n"
    "\n"
    "exit status: 0 accepted, 1 rejected, 2 usage or input error\n";

bool IsOption(std::string_view argument) {
  return argument.size() > 1 && argument.front() == '-';
}

std::optional<std::string> ParseColour(std::string_view text,
                                       Options& options) {
  const size_t equals = text.find('=');
  if (equals == std::string_view::npos) {
    return "--colour needs <#rrggbb>=<{token}>";
  }
  std::string hex(text.substr(0, equals));
  const std::string_view token = text.substr(equals + 1);
  std::ranges::transform(hex, hex.begin(), [](char c) {
    return c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  const bool valid_hex =
      hex.size() == 7 && hex.front() == '#' &&
      std::ranges::all_of(std::string_view(hex).substr(1), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      });
  if (!valid_hex) {
    return absl::StrCat("--colour needs a colour written #rrggbb, not ", hex);
  }
  if (token.size() < 3 || token.front() != '{' || token.back() != '}') {
    return absl::StrCat("--colour needs a token written {color.name}, not ",
                        token);
  }
  options.colours[hex] = std::string(token);
  return std::nullopt;
}

struct Taken {
  bool matched = false;
  std::optional<std::string> problem;
};

Taken TakeVerifyOption(std::span<const std::string_view> args, size_t& index,
                       Options& options) {
  const std::string_view argument = args[index];
  for (const auto& [flag, value] :
       {std::pair<std::string_view, std::string*>{"--signature",
                                                  &options.signature},
        std::pair<std::string_view, std::string*>{"--trust", &options.trust}}) {
    if (argument.starts_with(flag) && argument.size() > flag.size() &&
        argument[flag.size()] == '=') {
      *value = std::string(argument.substr(flag.size() + 1));
      return {.matched = true, .problem = std::nullopt};
    }
    if (argument != flag) {
      continue;
    }
    if (index + 1 == args.size()) {
      return {.matched = true,
              .problem = absl::StrCat(argument, " needs a file")};
    }
    *value = std::string(args[++index]);
    return {.matched = true, .problem = std::nullopt};
  }
  return {};
}

Taken TakeOutputOption(std::span<const std::string_view> args, size_t& index,
                       Options& options) {
  const std::string_view argument = args[index];
  if (options.command == Command::kCheck ||
      options.command == Command::kVerify) {
    return {};
  }
  if (argument.starts_with("--output=")) {
    options.output = std::string(argument.substr(9));
    return {.matched = true, .problem = std::nullopt};
  }
  if (argument != "-o" && argument != "--output") {
    return {};
  }
  if (index + 1 == args.size()) {
    return {.matched = true,
            .problem = absl::StrCat(argument, " needs a name")};
  }
  options.output = std::string(args[++index]);
  return {.matched = true, .problem = std::nullopt};
}

Taken TakeImportOption(std::span<const std::string_view> args, size_t& index,
                       Options& options) {
  const std::string_view argument = args[index];
  std::string_view flag;
  std::string_view value;
  if (argument == "--slot" || argument == "--colour") {
    if (index + 1 == args.size()) {
      return {.matched = true,
              .problem = absl::StrCat(argument, " needs a value")};
    }
    flag = argument;
    value = args[++index];
  } else if (argument.starts_with("--slot=")) {
    flag = "--slot";
    value = argument.substr(7);
  } else if (argument.starts_with("--colour=")) {
    flag = "--colour";
    value = argument.substr(9);
  } else {
    return {};
  }
  if (flag == "--slot") {
    options.slot = std::string(value);
    return {.matched = true, .problem = std::nullopt};
  }
  return {.matched = true, .problem = ParseColour(value, options)};
}

std::string MissingInput(Command command) {
  switch (command) {
    case Command::kCheck:
      return "check needs a theme folder or bundle";
    case Command::kPack:
      return "pack needs a theme folder";
    case Command::kCompile:
      return "compile needs a theme folder or bundle";
    case Command::kImportLottie:
      return "import-lottie needs a Lottie file";
    case Command::kVerify:
      return "verify needs a bundle";
  }
  return "a command needs an input";
}

std::optional<std::string> ParseCommand(std::string_view name,
                                        Options& options) {
  if (name == "check") {
    options.command = Command::kCheck;
  } else if (name == "pack") {
    options.command = Command::kPack;
  } else if (name == "compile") {
    options.command = Command::kCompile;
  } else if (name == "import-lottie") {
    options.command = Command::kImportLottie;
  } else if (name == "verify") {
    options.command = Command::kVerify;
  } else {
    return absl::StrCat("unknown command ", name);
  }
  return std::nullopt;
}

Taken TakeCommandOption(std::span<const std::string_view> args, size_t& index,
                        Options& options) {
  Taken taken = TakeOutputOption(args, index, options);
  if (!taken.matched && options.command == Command::kImportLottie) {
    taken = TakeImportOption(args, index, options);
  }
  if (!taken.matched && options.command == Command::kVerify) {
    taken = TakeVerifyOption(args, index, options);
  }
  return taken;
}

std::optional<std::string> ParseOptions(std::span<const std::string_view> args,
                                        Options& options) {
  if (args.empty()) {
    return "a command is required";
  }
  if (auto problem = ParseCommand(args.front(), options)) {
    return problem;
  }
  const bool imports = options.command == Command::kImportLottie;
  const bool verifies = options.command == Command::kVerify;
  bool has_input = false;
  for (size_t index = 1; index < args.size(); ++index) {
    const std::string_view argument = args[index];
    if (argument == "--json") {
      options.json = true;
      continue;
    }
    if (argument == "--strict" && !imports && !verifies) {
      options.strict = true;
      continue;
    }
    const Taken taken = TakeCommandOption(args, index, options);
    if (taken.problem.has_value()) {
      return taken.problem;
    }
    if (taken.matched) {
      continue;
    }
    if (IsOption(argument)) {
      return absl::StrCat("unknown option ", argument);
    }
    if (has_input) {
      return absl::StrCat("unexpected argument ", argument);
    }
    options.input = std::string(argument);
    has_input = true;
  }
  if (!has_input) {
    return MissingInput(options.command);
  }
  if (imports && options.slot.empty()) {
    return "import-lottie needs --slot";
  }
  if (imports && options.output.empty()) {
    return "import-lottie needs -o and a folder to write to";
  }
  return std::nullopt;
}

void Fail(Result& result, int exit_code, std::string rule, std::string file,
          std::string message) {
  theme::Report(result.diagnostics, theme::Severity::kError, std::move(rule),
                std::move(file), "", std::move(message));
  result.exit_code = exit_code;
}

std::optional<std::string> ReadFileBytes(const std::filesystem::path& path,
                                         size_t max_bytes,
                                         std::string_view too_big_rule,
                                         Result& result) {
  std::error_code error;
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (error) {
    Fail(result, kExitUsage, "theme.input.read", path.string(),
         "the file cannot be read");
    return std::nullopt;
  }
  if (size > max_bytes) {
    Fail(result, kExitRejected, std::string(too_big_rule), path.string(),
         absl::StrCat("a file is at most ", max_bytes, " bytes, not ", size));
    return std::nullopt;
  }
  const std::ifstream stream(path, std::ios::binary);
  std::ostringstream content;
  content << stream.rdbuf();
  if (!stream && !stream.eof()) {
    Fail(result, kExitUsage, "theme.input.read", path.string(),
         "the file cannot be read");
    return std::nullopt;
  }
  return content.str();
}

std::optional<theme::ThemeFiles> Load(const std::string& input,
                                      Result& result) {
  const std::filesystem::path path(input);
  std::error_code error;
  if (std::filesystem::is_directory(path, error)) {
    return theme::ReadFolder(path, result.diagnostics);
  }
  if (!std::filesystem::is_regular_file(path, error)) {
    Fail(result, kExitUsage, "theme.input.missing", input,
         "there is no theme folder or bundle at this path");
    return std::nullopt;
  }
  const std::optional<std::string> bytes =
      ReadFileBytes(path, theme::kMaxBundleBytes, "theme.bundle.size", result);
  if (!bytes.has_value()) {
    return std::nullopt;
  }
  return theme::UnpackBundle(*bytes, result.diagnostics);
}

std::optional<std::string> DefaultOutput(const theme::ThemeFiles& files,
                                         std::string_view extension) {
  const auto manifest = files.find("theme.json");
  if (manifest == files.end()) {
    return std::nullopt;
  }
  const absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      manifest->second, base::JsonLimits{.max_nesting = theme::kMaxJsonNesting,
                                         .max_entries = theme::kMaxTokens});
  if (!parsed.ok()) {
    return std::nullopt;
  }
  const base::JsonValue* id = parsed->Find("id");
  const base::JsonValue* version = parsed->Find("version");
  const auto* id_text =
      id == nullptr ? nullptr : std::get_if<std::string>(&id->value);
  const auto* version_text =
      version == nullptr ? nullptr : std::get_if<std::string>(&version->value);
  if (id_text == nullptr || version_text == nullptr) {
    return std::nullopt;
  }
  return absl::StrCat(*id_text, "-", *version_text, extension);
}

bool IsFontFile(std::string_view path) {
  return path.starts_with("fonts/") &&
         (path.ends_with(".woff2") || path.ends_with(".otf") ||
          path.ends_with(".ttf"));
}

bool SanitiseFonts(theme::ThemeFiles& files, theme::FontMode mode, bool strict,
                   Result& result) {
  const std::unique_ptr<theme::FontSanitiser> sanitiser =
      theme::CreateOpenTypeSanitiser();
  bool accepted = theme::RewriteThemeFonts(files, *sanitiser, mode, EncodeWoff2,
                                           SubsetFont, result.diagnostics);
  if (strict) {
    size_t total = 0;
    for (const auto& [path, content] : files) {
      total += IsFontFile(path) ? content.size() : 0;
    }
    if (total > kOfficialFontBytes) {
      theme::Report(result.diagnostics, theme::Severity::kError,
                    "theme.limit.fonts.official", "", "",
                    absl::StrCat("an official theme keeps its fonts within ",
                                 kOfficialFontBytes, " bytes, not ", total));
      accepted = false;
    }
  }
  theme::ApplyStrictness(strict, result.diagnostics);
  return accepted && !theme::HasErrors(result.diagnostics);
}

bool WriteFileBytes(const std::string& path, std::string_view bytes) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  stream.close();
  return !stream.fail();
}

void Pack(const Options& options, theme::ThemeFiles files,
          const Environment& env, Result& result) {
  const std::optional<std::string> name =
      options.output.empty() ? DefaultOutput(files, ".lux")
                             : std::optional<std::string>(options.output);
  if (!name.has_value()) {
    Fail(result, kExitRejected, "theme.manifest.required", "theme.json",
         "the manifest has no id and version to name the bundle");
    return;
  }
  if (!theme::NormaliseSvgFiles(files, result.diagnostics) ||
      !SanitiseFonts(files, theme::FontMode::kPack, options.strict, result)) {
    result.exit_code = kExitRejected;
    return;
  }
  const std::optional<std::string> bundle =
      theme::PackBundle(files, result.diagnostics);
  if (!bundle.has_value()) {
    result.exit_code = kExitRejected;
    return;
  }
  const absl::StatusOr<std::string> digest =
      theme::BundleDigest(*env.crypto, *bundle);
  if (!digest.ok()) {
    Fail(result, kExitUsage, "theme.digest.unavailable", "",
         std::string(digest.status().message()));
    return;
  }
  if (!WriteFileBytes(*name, *bundle)) {
    Fail(result, kExitUsage, "theme.output.write", *name,
         "the bundle cannot be written");
    return;
  }
  result.output = *name;
  result.digest = absl::StrCat("sha256:", *digest);
}

void AppendUnseen(std::vector<theme::Diagnostic>& all,
                  std::vector<theme::Diagnostic> more) {
  for (theme::Diagnostic& diagnostic : more) {
    const bool seen =
        std::ranges::any_of(all, [&diagnostic](const theme::Diagnostic& other) {
          return std::tie(other.rule, other.file, other.member,
                          other.message) ==
                 std::tie(diagnostic.rule, diagnostic.file, diagnostic.member,
                          diagnostic.message);
        });
    if (!seen) {
      all.push_back(std::move(diagnostic));
    }
  }
}

void Compile(const Options& options, theme::ThemeFiles files, Result& result) {
  const std::optional<std::string> name =
      options.output.empty() ? DefaultOutput(files, ".luxc")
                             : std::optional<std::string>(options.output);
  if (!name.has_value()) {
    Fail(result, kExitRejected, "theme.manifest.required", "theme.json",
         "the manifest has no id and version to name the compiled theme");
    return;
  }
  if (!theme::NormaliseSvgFiles(files, result.diagnostics)) {
    result.exit_code = kExitRejected;
    return;
  }
  std::vector<theme::Diagnostic> diagnostics;
  const theme::ThemeFonts fonts = theme::StoredThemeFonts(files);
  const std::unique_ptr<theme::ThemeResolver> resolver =
      theme::ThemeResolver::Create(std::move(files), theme::EmbeddedContract(),
                                   diagnostics);
  std::optional<std::string> compiled;
  if (resolver != nullptr) {
    compiled = theme::CompileTheme(*resolver, diagnostics, fonts);
  }
  AppendUnseen(result.diagnostics, std::move(diagnostics));
  ApplyStrictness(options.strict, result.diagnostics);
  if (!compiled.has_value() || theme::HasErrors(result.diagnostics)) {
    result.exit_code = kExitRejected;
    return;
  }
  if (!WriteFileBytes(*name, *compiled)) {
    Fail(result, kExitUsage, "theme.output.write", *name,
         "the compiled theme cannot be written");
    return;
  }
  result.output = *name;
}

base::JsonValue Text(std::string text) {
  return base::JsonValue{std::move(text)};
}

void Add(base::JsonValue::Object& object, std::string key,
         base::JsonValue value) {
  object.push_back({.key = std::move(key), .value = std::move(value)});
}

bool WriteFolderFile(const std::filesystem::path& path, std::string_view bytes,
                     Result& result) {
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error || !WriteFileBytes(path.string(), bytes)) {
    Fail(result, kExitUsage, "theme.output.write", path.string(),
         "the file cannot be written");
    return false;
  }
  return true;
}

void ImportLottieFile(const Options& options, Result& result) {
  const std::filesystem::path input(options.input);
  std::error_code error;
  if (!std::filesystem::is_regular_file(input, error)) {
    Fail(result, kExitUsage, "theme.input.missing", options.input,
         "there is no Lottie file at this path");
    return;
  }
  const std::optional<std::string> source =
      ReadFileBytes(input, kMaxLottieBytes, "lottie.size", result);
  if (!source.has_value()) {
    return;
  }
  const LottieOptions lottie{.slot = options.slot, .colours = options.colours};
  LottieImport imported;
  if (!ImportLottie(*source, options.input, lottie, theme::EmbeddedContract(),
                    imported, result.diagnostics)) {
    result.exit_code = kExitRejected;
    return;
  }
  const std::filesystem::path folder(options.output);
  base::JsonValue::Object decorations;
  for (const auto& [name, path] : imported.decorations) {
    Add(decorations, name, Text(path));
  }
  base::JsonValue::Object document;
  Add(document, "slot", Text(options.slot));
  Add(document, "animation", std::move(imported.animation));
  Add(document, "decorations", base::JsonValue{std::move(decorations)});
  const absl::StatusOr<std::string> text =
      base::SerializeCanonicalJson(base::JsonValue{std::move(document)});
  if (!text.ok()) {
    Fail(result, kExitUsage, "theme.output.write", options.output,
         "the animation cannot be serialised");
    return;
  }
  for (const auto& [path, svg] : imported.files) {
    if (!WriteFolderFile(folder / path, svg, result)) {
      return;
    }
  }
  const std::filesystem::path manifest = folder / "animation.json";
  if (WriteFolderFile(manifest, absl::StrCat(*text, "\n"), result)) {
    result.output = manifest.string();
  }
}

void Verify(const Options& options, const Environment& env, Result& result) {
  if (env.crypto == nullptr) {
    Fail(result, kExitUsage, "theme.digest.unavailable", "",
         "this build of lux-theme has no cryptography provider");
    return;
  }
  const std::string beside = options.signature.empty()
                                 ? absl::StrCat(options.input, ".sigstore.json")
                                 : options.signature;
  const std::optional<std::string> bundle = ReadFileBytes(
      options.input, theme::kMaxBundleBytes, "theme.bundle.size", result);
  const std::optional<std::string> signature =
      bundle.has_value() ? ReadFileBytes(beside, theme::kMaxSigstoreBundleBytes,
                                         "theme.signature.malformed", result)
                         : std::nullopt;
  std::optional<std::string> trust = std::string();
  if (signature.has_value() && !options.trust.empty()) {
    trust = ReadFileBytes(options.trust, theme::kMaxTrustSnapshotBytes,
                          "theme.trust.read", result);
  }
  if (!signature.has_value() || !trust.has_value()) {
    return;
  }
  result.signature = CheckSignature(*bundle, *signature, *trust, *env.crypto,
                                    result.diagnostics);
  if (!result.signature.verified) {
    result.exit_code = kExitRejected;
  }
}

Result Execute(const Options& options, const Environment& env) {
  Result result;
  if (options.command == Command::kImportLottie) {
    ImportLottieFile(options, result);
    return result;
  }
  if (options.command == Command::kVerify) {
    Verify(options, env, result);
    return result;
  }
  std::error_code error;
  if (options.command == Command::kPack &&
      std::filesystem::is_regular_file(options.input, error)) {
    Fail(result, kExitUsage, "theme.input.folder", options.input,
         "pack takes a theme folder, not a bundle");
    return result;
  }
  std::optional<theme::ThemeFiles> files = Load(options.input, result);
  if (!files.has_value()) {
    if (result.exit_code == kExitOk) {
      result.exit_code = kExitRejected;
    }
    return result;
  }
  if (!theme::CheckTheme(*files, options.strict, result.diagnostics)) {
    result.exit_code = kExitRejected;
    return result;
  }
  if (options.command == Command::kPack) {
    Pack(options, *std::move(files), env, result);
    return result;
  }
  theme::ThemeFiles sanitised = *std::move(files);
  const theme::FontMode mode =
      std::filesystem::is_regular_file(options.input, error)
          ? theme::FontMode::kRuntime
          : theme::FontMode::kPack;
  if (!SanitiseFonts(sanitised, mode, options.strict, result)) {
    result.exit_code = kExitRejected;
    return result;
  }
  if (options.command == Command::kCompile) {
    Compile(options, std::move(sanitised), result);
  }
  return result;
}

std::string_view CommandName(Command command) {
  switch (command) {
    case Command::kCheck:
      return "check";
    case Command::kPack:
      return "pack";
    case Command::kCompile:
      return "compile";
    case Command::kImportLottie:
      return "import-lottie";
    case Command::kVerify:
      return "verify";
  }
  return "check";
}

std::string_view SeverityName(theme::Severity severity) {
  return severity == theme::Severity::kError ? "error" : "warning";
}

base::JsonValue Count(size_t count) {
  return base::JsonValue{base::JsonNumber::FromLiteral(absl::StrCat(count))
                             .value_or(base::JsonNumber())};
}

size_t CountOf(const std::vector<theme::Diagnostic>& diagnostics,
               theme::Severity severity) {
  return static_cast<size_t>(std::ranges::count_if(
      diagnostics, [severity](const theme::Diagnostic& diagnostic) {
        return diagnostic.severity == severity;
      }));
}

void PrintJson(const Options& options, const Result& result,
               std::ostream& out) {
  base::JsonValue::Object document;
  Add(document, "command", Text(std::string(CommandName(options.command))));
  Add(document, "input", Text(options.input));
  Add(document, "strict", base::JsonValue{options.strict});
  Add(document, "ok", base::JsonValue{result.exit_code == kExitOk});
  Add(document, "errors",
      Count(CountOf(result.diagnostics, theme::Severity::kError)));
  Add(document, "warnings",
      Count(CountOf(result.diagnostics, theme::Severity::kWarning)));
  Add(document, "diagnostics",
      base::JsonValue{theme::DiagnosticsJson(result.diagnostics)});
  if (options.command == Command::kVerify) {
    Add(document, "state", Text(result.signature.state));
    Add(document, "identity", Text(result.signature.identity));
    Add(document, "publisher", Text(result.signature.publisher));
    Add(document, "reason", Text(result.signature.reason));
    Add(document, "signedAt", Text(result.signature.signed_at));
  }
  if (!result.output.empty()) {
    Add(document, "output", Text(result.output));
    if (!result.digest.empty()) {
      Add(document, "digest", Text(result.digest));
    }
  }
  const absl::StatusOr<std::string> text =
      base::SerializeCanonicalJson(base::JsonValue{std::move(document)});
  out << (text.ok() ? *text : std::string("{}")) << '\n';
}

void PrintText(const Options& options, const Result& result,
               const Environment& env) {
  for (const theme::Diagnostic& diagnostic : result.diagnostics) {
    *env.err << SeverityName(diagnostic.severity) << " [" << diagnostic.rule
             << "]";
    if (!diagnostic.file.empty()) {
      *env.err << ' ' << diagnostic.file;
    }
    if (!diagnostic.member.empty()) {
      *env.err << ' ' << diagnostic.member;
    }
    *env.err << ": " << diagnostic.message << '\n';
  }
  const size_t errors = CountOf(result.diagnostics, theme::Severity::kError);
  const size_t warnings =
      CountOf(result.diagnostics, theme::Severity::kWarning);
  if (options.command == Command::kVerify && errors == 0) {
    const SignatureCheck& signature = result.signature;
    if (!signature.verified) {
      *env.err << "lux-theme: " << options.input << " is unverified ("
               << signature.reason << ")\n";
      return;
    }
    *env.out << options.input << ": " << signature.state << ", published by "
             << signature.publisher << " (" << signature.identity
             << "), signed at " << signature.signed_at << '\n';
    return;
  }
  if (result.exit_code != kExitOk) {
    *env.err << "lux-theme: " << options.input << " is rejected with " << errors
             << " errors and " << warnings << " warnings\n";
    return;
  }
  if (result.output.empty()) {
    *env.out << options.input << ": accepted with " << warnings
             << " warnings\n";
    return;
  }
  if (options.command == Command::kCompile) {
    *env.out << result.output << ": written with " << warnings << " warnings\n";
    return;
  }
  if (options.command == Command::kImportLottie) {
    *env.out << result.output << ": written with " << warnings << " warnings\n";
    return;
  }
  *env.out << result.digest << "  " << result.output << '\n';
}

}

int Run(std::span<const std::string_view> args, const Environment& env) {
  if (!args.empty() && (args.front() == "--help" || args.front() == "-h" ||
                        args.front() == "help")) {
    *env.out << kUsage;
    return kExitOk;
  }
  Options options;
  if (const std::optional<std::string> problem = ParseOptions(args, options);
      problem.has_value()) {
    *env.err << "lux-theme: " << *problem << "\n\n" << kUsage;
    return kExitUsage;
  }
  const Result result = Execute(options, env);
  if (options.json) {
    PrintJson(options, result, *env.out);
  } else {
    PrintText(options, result, env);
  }
  return result.exit_code;
}

}
