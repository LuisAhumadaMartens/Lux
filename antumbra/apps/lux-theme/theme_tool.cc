#include "theme_tool.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "font_subsetter.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"
#include "woff2_encoder.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;
namespace base = umbra::base;

constexpr std::string_view kContrastWarning = "theme.contrast.warning";
constexpr std::string_view kTruncated = "theme.diagnostics.truncated";
constexpr size_t kOfficialFontBytes = size_t{128} << 10;

enum class Command { kCheck, kPack };

struct Options {
  Command command = Command::kCheck;
  bool strict = false;
  bool json = false;
  std::string input;
  std::string output;
};

struct Result {
  std::vector<theme::Diagnostic> diagnostics;
  int exit_code = kExitOk;
  std::string output;
  std::string digest;
};

constexpr std::string_view kUsage =
    "usage: lux-theme check [--strict] [--json] <folder|bundle>\n"
    "       lux-theme pack [--strict] [--json] [-o <file>] <folder>\n"
    "\n"
    "check validates a theme folder or a .luxtheme bundle, including the\n"
    "contrast of every colour pair in every context. With --strict every\n"
    "warning except a contrast warning is an error. pack writes the canonical\n"
    "bundle and prints its SHA-256 digest; without -o it writes\n"
    "<id>-<version>.luxtheme in the current directory. With --json the result\n"
    "is one JSON document on standard output.\n"
    "\n"
    "exit status: 0 accepted, 1 rejected, 2 usage or input error\n";

bool IsOption(std::string_view argument) {
  return argument.size() > 1 && argument.front() == '-';
}

std::optional<std::string> ParseOptions(std::span<const std::string_view> args,
                                        Options& options) {
  if (args.empty()) {
    return "a command is required";
  }
  if (args.front() == "check") {
    options.command = Command::kCheck;
  } else if (args.front() == "pack") {
    options.command = Command::kPack;
  } else {
    return absl::StrCat("unknown command ", args.front());
  }
  bool has_input = false;
  for (size_t index = 1; index < args.size(); ++index) {
    const std::string_view argument = args[index];
    if (argument == "--strict") {
      options.strict = true;
    } else if (argument == "--json") {
      options.json = true;
    } else if (options.command == Command::kPack &&
               (argument == "-o" || argument == "--output")) {
      if (index + 1 == args.size()) {
        return absl::StrCat(argument, " needs a file name");
      }
      options.output = std::string(args[++index]);
    } else if (options.command == Command::kPack &&
               argument.starts_with("--output=")) {
      options.output = std::string(argument.substr(9));
    } else if (IsOption(argument)) {
      return absl::StrCat("unknown option ", argument);
    } else if (has_input) {
      return absl::StrCat("unexpected argument ", argument);
    } else {
      options.input = std::string(argument);
      has_input = true;
    }
  }
  if (!has_input) {
    return options.command == Command::kCheck
               ? "check needs a theme folder or bundle"
               : "pack needs a theme folder";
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
                                         Result& result) {
  std::error_code error;
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (error) {
    Fail(result, kExitUsage, "theme.input.read", path.string(),
         "the file cannot be read");
    return std::nullopt;
  }
  if (size > theme::kMaxBundleBytes) {
    Fail(result, kExitRejected, "theme.bundle.size", path.string(),
         absl::StrCat("a bundle is at most ", theme::kMaxBundleBytes,
                      " bytes, not ", size));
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
  const std::optional<std::string> bytes = ReadFileBytes(path, result);
  if (!bytes.has_value()) {
    return std::nullopt;
  }
  return theme::UnpackBundle(*bytes, result.diagnostics);
}

void ApplyStrictness(bool strict, std::vector<theme::Diagnostic>& diagnostics) {
  if (!strict) {
    return;
  }
  for (theme::Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.severity == theme::Severity::kWarning &&
        diagnostic.rule != kContrastWarning && diagnostic.rule != kTruncated) {
      diagnostic.severity = theme::Severity::kError;
    }
  }
}

bool Accepts(const theme::ThemeFiles& files, Result& result) {
  const theme::Contract& contract = theme::EmbeddedContract();
  const std::unique_ptr<theme::ThemeResolver> resolver =
      theme::ThemeResolver::Create(files, contract, result.diagnostics);
  return resolver != nullptr;
}

std::optional<std::string> DefaultOutput(const theme::ThemeFiles& files) {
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
  return absl::StrCat(*id_text, "-", *version_text, ".luxtheme");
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
  ApplyStrictness(strict, result.diagnostics);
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
      options.output.empty() ? DefaultOutput(files)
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

Result Execute(const Options& options, const Environment& env) {
  Result result;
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
  const bool accepted = Accepts(*files, result);
  ApplyStrictness(options.strict, result.diagnostics);
  if (!accepted || theme::HasErrors(result.diagnostics)) {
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
  }
  return result;
}

std::string_view SeverityName(theme::Severity severity) {
  return severity == theme::Severity::kError ? "error" : "warning";
}

base::JsonValue Text(std::string text) {
  return base::JsonValue{std::move(text)};
}

base::JsonValue Count(size_t count) {
  return base::JsonValue{base::JsonNumber::FromLiteral(absl::StrCat(count))
                             .value_or(base::JsonNumber())};
}

void Add(base::JsonValue::Object& object, std::string key,
         base::JsonValue value) {
  object.push_back({.key = std::move(key), .value = std::move(value)});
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
  base::JsonValue::Array diagnostics;
  for (const theme::Diagnostic& diagnostic : result.diagnostics) {
    base::JsonValue::Object entry;
    Add(entry, "severity",
        Text(std::string(SeverityName(diagnostic.severity))));
    Add(entry, "rule", Text(diagnostic.rule));
    Add(entry, "file", Text(diagnostic.file));
    Add(entry, "member", Text(diagnostic.member));
    Add(entry, "message", Text(diagnostic.message));
    diagnostics.push_back(base::JsonValue{std::move(entry)});
  }
  base::JsonValue::Object document;
  Add(document, "command",
      Text(options.command == Command::kCheck ? "check" : "pack"));
  Add(document, "input", Text(options.input));
  Add(document, "strict", base::JsonValue{options.strict});
  Add(document, "ok", base::JsonValue{result.exit_code == kExitOk});
  Add(document, "errors",
      Count(CountOf(result.diagnostics, theme::Severity::kError)));
  Add(document, "warnings",
      Count(CountOf(result.diagnostics, theme::Severity::kWarning)));
  Add(document, "diagnostics", base::JsonValue{std::move(diagnostics)});
  if (!result.output.empty()) {
    Add(document, "output", Text(result.output));
    Add(document, "digest", Text(result.digest));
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
