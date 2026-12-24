#ifndef UMBRA_PLAYER_UI_THEME_PRESENTATION_H_
#define UMBRA_PLAYER_UI_THEME_PRESENTATION_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include "penumbra/interface/port_types.h"
#include "umbra/player/player.h"
#include "umbra/player/video_fill.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"

namespace umbra::player_ui {

[[nodiscard]] inline std::uint8_t ThemeColourChannel(double value) {
  constexpr double kMaxChannel = 255.0;
  return static_cast<std::uint8_t>(
      std::lround(std::clamp(value, 0.0, 1.0) * kMaxChannel));
}

inline void ShareThemePresentation(player::Player& player,
                                   const theme::ThemeFeed& feed,
                                   const theme::Contexts& contexts) {
  player::internal::ColourTokens colours;
  for (const auto& [name, rgba] : feed.SrgbColours()) {
    colours.emplace(
        name, penumbra::VideoColour{.red = ThemeColourChannel(rgba.red),
                                    .green = ThemeColourChannel(rgba.green),
                                    .blue = ThemeColourChannel(rgba.blue),
                                    .alpha = ThemeColourChannel(rgba.alpha)});
  }
  player::internal::SetThemePaint(player,
                                  {.colours = std::move(colours),
                                   .ambient_filters = feed.AmbientFilters()});
  player::internal::SetDecorationReduced(
      player, contexts.reduced_motion || contexts.high_contrast);
}

}

#endif
