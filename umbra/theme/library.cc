#include "umbra/theme/library.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/bundle.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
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
    if (theme.id.empty() || theme.bundle.empty() || known) {
      Report(diagnostics, Severity::kError, "theme.library.embedded",
             std::string(kManifest), "/id",
             known ? "the build embeds the theme " + std::string(theme.id) +
                         " twice"
                   : "an embedded theme has no identifier or no bundle");
      accepted = false;
      continue;
    }
    entries_.push_back(
        Entry{.id = std::string(theme.id), .bundle = theme.bundle});
  }
  return accepted;
}

std::vector<ThemeInfo> ThemeLibrary::Themes() const {
  std::vector<ThemeInfo> themes;
  themes.reserve(entries_.size());
  for (const Entry& entry : entries_) {
    themes.push_back(
        ThemeInfo{.id = entry.id, .publisher = PublisherState::kEmbedded});
  }
  return themes;
}

std::string_view ThemeLibrary::DefaultId() const {
  return entries_.empty() ? std::string_view()
                          : std::string_view(entries_[0].id);
}

std::unique_ptr<ThemeResolver> ThemeLibrary::Load(
    std::string_view id, std::vector<Diagnostic>& diagnostics) const {
  const std::string_view wanted = id.empty() ? DefaultId() : id;
  for (const Entry& entry : entries_) {
    if (entry.id != wanted) {
      continue;
    }
    std::optional<ThemeFiles> files = UnpackBundle(
        std::string_view(reinterpret_cast<const char*>(entry.bundle.data()),
                         entry.bundle.size()),
        diagnostics);
    if (!files.has_value()) {
      return nullptr;
    }
    return ThemeResolver::Create(*std::move(files), *contract_, diagnostics);
  }
  Report(diagnostics, Severity::kError, "theme.library.unknown",
         std::string(kManifest), "/id",
         "no embedded theme has the identifier " + std::string(wanted));
  return nullptr;
}

std::unique_ptr<ThemeFeed> ThemeLibrary::Open(
    std::string_view id, Selection selection,
    std::vector<Diagnostic>& diagnostics) const {
  return MakeThemeFeed(Load(id, diagnostics), std::move(selection),
                       diagnostics);
}

}
