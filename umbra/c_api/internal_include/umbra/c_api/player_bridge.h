#ifndef UMBRA_C_API_PLAYER_BRIDGE_H_
#define UMBRA_C_API_PLAYER_BRIDGE_H_

#include <chrono>
#include <functional>
#include <memory>

#include "umbra/c_api/c_api.h"
#include "umbra/player/player.h"
#include "umbra/player/text_track.h"

namespace umbra::c_api::internal {

struct PlayerBridge {
  player::Player* player = nullptr;
  std::function<void(std::function<void()> task,
                     std::chrono::microseconds delay)>
      post_task;
  std::function<void()> notify;
};

[[nodiscard]] lux_status AcquirePlayer(lux_handle player, PlayerBridge* bridge);
[[nodiscard]] lux_status PumpPlayer(lux_handle player);
void PumpPlayerTasks(lux_handle player);
[[nodiscard]] lux_status AcquireTextTrack(
    lux_track_handle track, std::shared_ptr<player::TextTrack>* text_track);
void ReleasePlayerUi(lux_handle player);
void ReleasePlayerCaptions(lux_handle player);

}

#endif
