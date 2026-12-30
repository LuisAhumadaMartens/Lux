#include "umbra/theme/library.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

constexpr std::string_view kManifest = "theme.json";

}

bool ThemeLibrary::AddEmbedded(std::span<const EmbeddedTheme> themes,
                               std::vector<Diagnostic>& diagnostics) {
  bool accepted = true;
  for (const EmbeddedTheme& theme : themes) {
    bool known = false;
    for (const Entry& entry : entries_) {
      known = known || entry.id == theme.id;
    }
    if (theme.id.empty() || theme.compiled.empty() || known) {
      Report(diagnostics, Severity::kError, "theme.library.embedded",
             std::string(kManifest), "/id",
             known ? "the build embeds the theme " + std::string(theme.id) +
                         " twice"
                   : "an embedded theme has no identifier or no data");
      accepted = false;
      continue;
    }
    entries_.push_back(
        Entry{.id = std::string(theme.id), .compiled = theme.compiled});
  }
  return accepted;
}

std::string_view PublisherStateName(PublisherState state) {
  switch (state) {
    case PublisherState::kEmbedded:
      return "embedded";
    case PublisherState::kLuxOfficial:
      return "lux_official";
    case PublisherState::kVerified:
      return "verified";
    case PublisherState::kUnverified:
      break;
  }
  return "unverified";
}

std::vector<ThemeInfo> ThemeLibrary::Themes() const {
  std::vector<ThemeInfo> themes;
  themes.reserve(entries_.size());
  for (const Entry& entry : entries_) {
    themes.push_back(ThemeInfo{.id = entry.id, .publisher = Publisher()});
  }
  return themes;
}

std::string_view ThemeLibrary::DefaultId() const {
  return entries_.empty() ? std::string_view()
                          : std::string_view(entries_[0].id);
}

std::unique_ptr<ThemeFeed> ThemeLibrary::Open(
    std::string_view id, std::span<const std::string> options, Palette palette,
    std::vector<Diagnostic>& diagnostics) const {
  const std::string_view wanted = id.empty() ? DefaultId() : id;
  for (const Entry& entry : entries_) {
    if (entry.id != wanted) {
      continue;
    }
    std::optional<CompiledTheme> theme = ReadCompiledTheme(entry.compiled);
    if (!theme.has_value() || theme->id != entry.id) {
      Report(diagnostics, Severity::kError, "theme.library.compiled",
             std::string(kManifest), "",
             "the embedded theme " + entry.id + " cannot be read");
      return nullptr;
    }
    return OpenCompiledTheme(*std::move(theme), options, palette, diagnostics);
  }
  Report(diagnostics, Severity::kError, "theme.library.unknown",
         std::string(kManifest), "/id",
         "no embedded theme has the identifier " + std::string(wanted));
  return nullptr;
}

}
