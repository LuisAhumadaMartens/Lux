#ifndef UMBRA_THEME_EMBEDDED_THEMES_H_
#define UMBRA_THEME_EMBEDDED_THEMES_H_

#include <cstdint>
#include <span>
#include <string_view>

namespace umbra::theme {

struct SharedThemeData {
  std::span<const std::uint8_t> fragments;
  std::span<const std::uint32_t> fragment_ends;
  std::span<const std::uint8_t> structure;
};

struct EmbeddedTheme {
  std::string_view id;
  std::span<const std::uint8_t> compiled;
  SharedThemeData shared = {};
};

[[nodiscard]] std::span<const EmbeddedTheme> EmbeddedThemes();

}

#endif
