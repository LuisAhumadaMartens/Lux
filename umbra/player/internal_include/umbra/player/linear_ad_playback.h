#ifndef UMBRA_PLAYER_LINEAR_AD_PLAYBACK_H_
#define UMBRA_PLAYER_LINEAR_AD_PLAYBACK_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/media_time.h"
#include "umbra/player/media_state.h"

namespace umbra::base {
class SequencedTaskRunner;
}

namespace umbra::player {
class Player;

namespace internal {

struct LinearAdPlayback {
  penumbra::TimeDelta position = penumbra::TimeDelta::Zero();
  bool paused = false;
  bool complete = false;
  int vast_error = 0;
  penumbra::MediaTime duration = penumbra::MediaTime::Unknown();
  ReadyState ready_state = ReadyState::kHaveNothing;
};

[[nodiscard]] bool PrepareLinearAd(Player& player, std::string url);
void DiscardPreparedLinearAd(Player& player);
[[nodiscard]] std::optional<LinearAdPlayback> PollPreparedLinearAd(
    Player& player);
[[nodiscard]] bool StartLinearAd(Player& player, std::string url,
                                 std::string_view break_id = {});
void SetLinearAdBreakElapsed(Player& player, penumbra::TimeDelta elapsed);
[[nodiscard]] std::optional<LinearAdPlayback> PollLinearAd(Player& player);
void SetLinearAdPaused(Player& player, bool paused);
void EndLinearAd(Player& player);
[[nodiscard]] std::uint64_t LinearAdBandwidthEstimate(Player& player);
[[nodiscard]] std::shared_ptr<base::SequencedTaskRunner> LinearAdTaskRunner(
    Player& player);
[[nodiscard]] std::weak_ptr<void> LinearAdPlayerLifetime(Player& player);

}
}

#endif
