#ifndef UMBRA_PLAYER_VIDEO_FILL_H_
#define UMBRA_PLAYER_VIDEO_FILL_H_

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/port_types.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player {

class Player;

namespace internal {

using ColourTokens = std::map<std::string, penumbra::VideoColour, std::less<>>;
using AmbientFilters =
    std::map<std::string, penumbra::VideoFilterStack, std::less<>>;

struct ThemePaint {
  ColourTokens colours;
  AmbientFilters ambient_filters;
};

[[nodiscard]] std::optional<penumbra::VideoColour> ParseHexColour(
    std::string_view text);

[[nodiscard]] penumbra::VideoFill ResolveVideoFill(
    settings::UiVideoFillMode mode, std::string_view colour,
    std::string_view filter, const ThemePaint& paint);

void SetThemePaint(Player& player, ThemePaint paint);

void SetDecorationReduced(Player& player, bool reduced);

[[nodiscard]] penumbra::VideoFill VideoFillInForce(Player& player);

}

}

#endif
