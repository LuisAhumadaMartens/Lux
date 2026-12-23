#include "umbra/theme/feed.h"

#include <string_view>

#include "umbra/theme/colour.h"

namespace umbra::theme {

std::string_view ThemeSectionName(ThemeSection section) {
  switch (section) {
    case ThemeSection::kPalette:
      return "theme_palette";
    case ThemeSection::kTokens:
      return "theme_tokens";
    case ThemeSection::kIcons:
      return "theme_icons";
    case ThemeSection::kAnimations:
      return "theme_animations";
    case ThemeSection::kSurfaces:
      return "theme_surfaces";
  }
  return {};
}

std::string_view PaletteIdentifier(Palette palette) {
  switch (palette) {
    case Palette::kDisplayP3:
      return "display-p3";
    case Palette::kRec2020:
      return "rec2020";
    case Palette::kSrgb:
      break;
  }
  return "srgb";
}

}
