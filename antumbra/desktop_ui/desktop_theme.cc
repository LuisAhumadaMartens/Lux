#include "lux/desktop_ui/desktop_theme.h"

#include <memory>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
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
  umbra::theme::ThemeLibrary library(umbra::theme::EmbeddedContract());
  std::vector<umbra::theme::Diagnostic> diagnostics;
  if (!library.AddEmbedded(umbra::theme::EmbeddedThemes(), diagnostics)) {
    return absl::InternalError("The embedded themes cannot be read");
  }
  DesktopTheme theme;
  theme.id = request.id.empty() ? std::string(library.DefaultId()) : request.id;
  theme.resolver = library.Load(request.id, diagnostics);
  if (theme.resolver == nullptr && !request.id.empty()) {
    theme.id = std::string(library.DefaultId());
    theme.resolver = library.Load({}, diagnostics);
  }
  if (theme.resolver == nullptr) {
    return absl::InternalError("No embedded theme can be loaded");
  }
  umbra::theme::LayoutSelector selector(theme.resolver->Layouts());
  if (!selector.Select(kLayoutClass, request.layout, diagnostics) &&
      !request.layout.empty()) {
    selector.Select(kLayoutClass, {}, diagnostics);
  }
  theme.layout = selector.Current();
  theme.problems = Errors(diagnostics);
  return theme;
}

}
