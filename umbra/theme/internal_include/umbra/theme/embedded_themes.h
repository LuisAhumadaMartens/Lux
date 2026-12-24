#ifndef UMBRA_THEME_EMBEDDED_THEMES_H_
#define UMBRA_THEME_EMBEDDED_THEMES_H_

#include <cstdint>
#include <span>
#include <string_view>

namespace umbra::theme {

struct EmbeddedTheme {
  std::string_view id;
  std::span<const std::uint8_t> compiled;
};

[[nodiscard]] std::span<const EmbeddedTheme> EmbeddedThemes();

}

#endif
