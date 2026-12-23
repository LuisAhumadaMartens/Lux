#ifndef UMBRA_PLAYER_DEFAULT_PLAYER_H_
#define UMBRA_PLAYER_DEFAULT_PLAYER_H_

#include <memory>

#include "penumbra/interface/default_port.h"
#include "umbra/player/player.h"

namespace umbra::player::internal {

[[nodiscard]] std::unique_ptr<Player> CreateDefaultPlayer(
    PlayerOptions options, penumbra::PortServices services);

}

#endif
