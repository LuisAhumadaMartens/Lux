#include "umbra/player_ui/theme_presentation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include "penumbra/interface/port_types.h"
#include "umbra/player/video_fill.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"

namespace umbra::player_ui {
namespace {

std::uint8_t ToChannel(double value) {
  constexpr double kMaxChannel = 255.0;
  return static_cast<std::uint8_t>(
      std::lround(std::clamp(value, 0.0, 1.0) * kMaxChannel));
}

umbra::player::internal::ColourTokens ColourTokensOf(
    const umbra::theme::ThemeColours& colours) {
  umbra::player::internal::ColourTokens tokens;
  for (const auto& [name, rgba] : colours) {
    tokens.emplace(name, penumbra::VideoColour{.red = ToChannel(rgba.red),
                                               .green = ToChannel(rgba.green),
                                               .blue = ToChannel(rgba.blue),
                                               .alpha = ToChannel(rgba.alpha)});
  }
  return tokens;
}

}

void ShareThemePresentation(umbra::player::Player& player,
                            const umbra::theme::ThemeFeed& feed,
                            const umbra::theme::Contexts& contexts) {
  umbra::player::internal::SetThemePaint(
      player, {.colours = ColourTokensOf(feed.SrgbColours()),
               .ambient_filters = feed.AmbientFilters()});
  umbra::player::internal::SetDecorationReduced(
      player, contexts.reduced_motion || contexts.high_contrast);
}

}
