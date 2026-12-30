#ifndef UMBRA_THEME_DEFAULT_ICONS_H_
#define UMBRA_THEME_DEFAULT_ICONS_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct DefaultIcon {
  std::string name;
  std::string svg;
  std::string legacy_svg;
};

struct ResolvedIcon {
  std::string name;
  std::string svg;
  std::string file;
  bool from_theme = false;
};

[[nodiscard]] std::string_view EmbeddedIconsJson();

[[nodiscard]] absl::StatusOr<std::vector<DefaultIcon>> ParseDefaultIcons(
    std::string_view json);

[[nodiscard]] const std::vector<DefaultIcon>& EmbeddedIcons();

[[nodiscard]] const DefaultIcon* FindDefaultIcon(std::string_view name);

[[nodiscard]] absl::StatusOr<std::map<std::string, ResolvedIcon>> ResolveIcons(
    const ThemeFiles& files, const Contract& contract);

}

#endif
