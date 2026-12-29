#ifndef UMBRA_PLAYER_TEXT_TRACK_BUDGET_H_
#define UMBRA_PLAYER_TEXT_TRACK_BUDGET_H_

#include <cstddef>

#include "umbra/player/text_track.h"

namespace umbra::player::internal {

class TextTrackBudget {
 public:
  static void Set(TextTrack& track, std::size_t memory_budget_bytes);
  [[nodiscard]] static bool HoldsBitmaps(const TextTrack& track);
};

}

#endif
