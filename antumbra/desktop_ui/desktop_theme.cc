#include "lux/desktop_ui/desktop_theme.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/library.h"
#include "umbra/theme/theme_files.h"

namespace lux::desktop_ui {
namespace {

constexpr const char* kLayoutClass = "desktop";

std::vector<std::string> Errors(
    const std::vector<umbra::theme::Diagnostic>& diagnostics) {
  std::vector<std::string> errors;
  for (const umbra::theme::Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.severity == umbra::theme::Severity::kError) {
      errors.push_back(diagnostic.message);
    }
  }
  return errors;
}

}

absl::StatusOr<DesktopTheme> OpenDesktopTheme(const ThemeRequest& request) {
  umbra::theme::ThemeLibrary library;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  if (!library.AddEmbedded(umbra::theme::EmbeddedThemes(), diagnostics)) {
    return absl::InternalError("The embedded themes cannot be read");
  }
  const std::vector<umbra::theme::ThemeInfo> themes = library.Themes();
  const auto open =
      [&](std::string_view id) -> std::shared_ptr<umbra::theme::ThemeFeed> {
    std::shared_ptr<umbra::theme::ThemeFeed> feed = library.Open(
        id, request.options, umbra::theme::Palette::kSrgb, diagnostics);
    const bool embedded =
        id.empty() ||
        std::ranges::any_of(themes, [id](const umbra::theme::ThemeInfo& info) {
          return info.id == id;
        });
    if (feed == nullptr && embedded && !request.options.empty()) {
      feed = library.Open(id, {}, umbra::theme::Palette::kSrgb, diagnostics);
    }
    return feed;
  };
  DesktopTheme theme;
  theme.id = request.id.empty() ? std::string(library.DefaultId()) : request.id;
  theme.feed = open(request.id);
  if (theme.feed == nullptr && !request.id.empty()) {
    theme.id = std::string(library.DefaultId());
    theme.feed = open({});
  }
  if (theme.feed == nullptr) {
    return absl::InternalError("No embedded theme can be loaded");
  }
  umbra::theme::LayoutSelector selector(theme.feed->Layouts());
  if (!selector.Select(kLayoutClass, request.layout, diagnostics) &&
      !request.layout.empty()) {
    selector.Select(kLayoutClass, {}, diagnostics);
  }
  theme.layout = selector.Current();
  theme.problems = Errors(diagnostics);
  return theme;
}

}
