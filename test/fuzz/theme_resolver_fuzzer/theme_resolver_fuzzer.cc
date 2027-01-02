#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace {

using umbra::theme::Contexts;
using umbra::theme::Diagnostic;
using umbra::theme::Palette;
using umbra::theme::ResolvedTheme;
using umbra::theme::Selection;
using umbra::theme::ThemeFiles;
using umbra::theme::ThemeResolver;

struct BaseTheme {
  ThemeFiles files;
  std::string replaced;
};

struct Script {
  Selection selection;
  std::string file;
  std::string theme;
};

void Require(bool condition) {
  if (!condition) {
    std::abort();
  }
}

BaseTheme Load(const std::filesystem::path& folder, std::string replaced) {
  std::vector<Diagnostic> diagnostics;
  std::optional<ThemeFiles> files =
      umbra::theme::ReadFolder(folder, diagnostics);
  Require(files.has_value() && files->contains(replaced));
  Require(ThemeResolver::Create(*files, umbra::theme::EmbeddedContract(),
                                diagnostics) != nullptr);
  return BaseTheme{.files = *std::move(files), .replaced = std::move(replaced)};
}

using BaseThemes = std::map<std::string, BaseTheme, std::less<>>;

BaseThemes LoadBaseThemes() {
  BaseThemes themes;
  std::error_code error;
  for (const std::filesystem::directory_entry& entry :
       std::filesystem::directory_iterator(LUX_FUZZ_OFFICIAL_THEMES, error)) {
    if (entry.is_directory()) {
      themes.emplace(entry.path().filename().string(),
                     Load(entry.path(), "tokens/components.tokens.json"));
    }
  }
  Require(themes.contains("daylight"));
  themes.emplace("corpus",
                 Load(LUX_FUZZ_CORPUS_THEME, "tokens/base.tokens.json"));
  return themes;
}

const BaseTheme& Base(std::string_view name) {
  static const BaseThemes themes = LoadBaseThemes();
  const auto found = themes.find(name);
  return found != themes.end() ? found->second
                               : themes.find("daylight")->second;
}

Palette ReadPalette(std::string_view name) {
  if (name == "p3") {
    return Palette::kDisplayP3;
  }
  if (name == "rec2020") {
    return Palette::kRec2020;
  }
  return Palette::kSrgb;
}

void ReadContext(std::string_view key, std::string_view value,
                 Contexts& contexts) {
  if (key == "scheme") {
    contexts.scheme = value;
  } else if (key == "contrast") {
    contexts.high_contrast = value == "high";
  } else if (key == "density") {
    contexts.density = value;
  } else if (key == "motion") {
    contexts.reduced_motion = value == "reduced";
  } else if (key == "dynamic-range") {
    contexts.hdr = value == "hdr";
  }
}

void ReadOverride(std::string_view value, Selection& selection) {
  const size_t assign = value.find('=');
  if (assign != std::string_view::npos) {
    selection.token_overrides[std::string(value.substr(0, assign))] =
        value.substr(assign + 1);
  }
}

void ReadLine(std::string_view key, std::string_view value, Script& script) {
  if (key == "file") {
    script.file = value;
  } else if (key == "theme") {
    script.theme = value;
  } else if (key == "palette") {
    script.selection.palette = ReadPalette(value);
  } else if (key == "option") {
    script.selection.options.emplace_back(value);
  } else if (key == "set") {
    ReadOverride(value, script.selection);
  } else {
    ReadContext(key, value, script.selection.contexts);
  }
}

Script ReadScript(std::string_view text) {
  Script script;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    const std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    const size_t split = line.find('=');
    if (split != std::string_view::npos) {
      ReadLine(line.substr(0, split), line.substr(split + 1), script);
    }
  }
  return script;
}

bool IsManifest(std::string_view document) {
  const absl::StatusOr<umbra::base::JsonValue> parsed = umbra::base::ParseJson(
      document,
      umbra::base::JsonLimits{.max_nesting = umbra::theme::kMaxJsonNesting,
                              .max_entries = umbra::theme::kMaxTokens});
  return parsed.ok() && parsed->Find("format") != nullptr;
}

std::string TargetFile(const Script& script, std::string_view document,
                       const BaseTheme& base) {
  if (!script.file.empty()) {
    return script.file;
  }
  return IsManifest(document) ? std::string("theme.json") : base.replaced;
}

bool InRange(double value) {
  return std::isfinite(value) && value >= 0 && value <= 1;
}

void CheckPublished(const ResolvedTheme& theme, const Selection& selection) {
  Require(theme.palette == selection.palette);
  Require(theme.icons != nullptr);
  for (const auto& [name, type] :
       umbra::theme::EmbeddedContract().semantic_tokens) {
    const auto token = theme.tokens.find(name);
    Require(token != theme.tokens.end() && token->second.type == type);
  }
  for (const auto& [name, token] : theme.tokens) {
    Require(token.type != "color" || token.colours.size() == 1);
    for (const umbra::theme::Rgba& colour : token.colours) {
      Require(InRange(colour.red) && InRange(colour.green) &&
              InRange(colour.blue) && InRange(colour.alpha));
    }
  }
}

bool RejectsContext(const std::vector<Diagnostic>& diagnostics) {
  return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
    return diagnostic.rule.starts_with("theme.context.");
  });
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const size_t split = input.find('\0');
  const std::string_view document = input.substr(0, split);
  const Script script =
      ReadScript(split == std::string_view::npos ? std::string_view()
                                                 : input.substr(split + 1));
  const bool corpus =
      document.find("tokens/base.tokens.json") != std::string_view::npos;
  const BaseTheme& base = Base(corpus ? "corpus" : script.theme);
  ThemeFiles files = base.files;
  if (!document.empty()) {
    files[TargetFile(script, document, base)] = document;
  }

  std::vector<Diagnostic> created;
  const std::unique_ptr<ThemeResolver> resolver = ThemeResolver::Create(
      std::move(files), umbra::theme::EmbeddedContract(), created);
  Require(created.size() <= umbra::theme::kMaxDiagnostics + 1);
  Require((resolver == nullptr) == umbra::theme::HasErrors(created));
  if (resolver == nullptr) {
    return 0;
  }

  const Selection& selection = script.selection;
  std::vector<Diagnostic> diagnostics;
  const std::shared_ptr<const ResolvedTheme> resolved =
      resolver->Resolve(selection, diagnostics);
  Require(diagnostics.size() <= umbra::theme::kMaxDiagnostics + 1);
  Require((resolved == nullptr) == umbra::theme::HasErrors(diagnostics));
  if (selection.options.empty() && selection.token_overrides.empty()) {
    Require(resolved != nullptr || RejectsContext(diagnostics));
  }

  std::vector<Diagnostic> selected;
  Require(resolver->Current() == nullptr);
  Require(resolver->Select(selection, selected) == (resolved != nullptr));
  Require((resolver->Current() == nullptr) == (resolved == nullptr));
  if (resolved == nullptr) {
    return 0;
  }
  CheckPublished(*resolved, selection);
  Require(resolver->Current()->options == resolved->options);
  Require(resolver->Current()->tokens.size() == resolved->tokens.size());

  Selection other = selection;
  other.palette =
      selection.palette == Palette::kSrgb ? Palette::kRec2020 : Palette::kSrgb;
  std::vector<Diagnostic> repeated;
  const std::shared_ptr<const ResolvedTheme> again =
      resolver->Resolve(other, repeated);
  Require(again != nullptr);
  CheckPublished(*again, other);
  Require(again->options == resolved->options);
  Require(again->tokens.size() == resolved->tokens.size());
  return 0;
}
