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

[[nodiscard]] std::optional<penumbra::VideoColour> ParseHexColour(
    std::string_view text);

[[nodiscard]] penumbra::VideoFill ResolveVideoFill(
    settings::UiVideoFillMode mode, std::string_view colour,
    const ColourTokens& tokens);

void SetColourTokens(Player& player, ColourTokens tokens);

void SetDecorationReduced(Player& player, bool reduced);

}

}

#endif
