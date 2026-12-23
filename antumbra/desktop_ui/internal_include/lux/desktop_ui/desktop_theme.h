#ifndef LUX_DESKTOP_UI_DESKTOP_THEME_H_
#define LUX_DESKTOP_UI_DESKTOP_THEME_H_

#include <memory>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/resolver.h"

namespace lux::desktop_ui {

struct ThemeRequest {
  std::string id;
  std::vector<std::string> options;
  std::string layout;

  friend bool operator==(const ThemeRequest&, const ThemeRequest&) = default;
};

struct DesktopTheme {
  std::string id;
  std::shared_ptr<const umbra::theme::ThemeResolver> resolver;
  std::shared_ptr<const umbra::theme::ThemeLayout> layout;
  std::vector<std::string> problems;
};

[[nodiscard]] absl::StatusOr<DesktopTheme> OpenDesktopTheme(
    const ThemeRequest& request);

}

#endif
