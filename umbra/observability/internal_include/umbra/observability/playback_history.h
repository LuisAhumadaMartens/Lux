#ifndef UMBRA_OBSERVABILITY_PLAYBACK_HISTORY_H_
#define UMBRA_OBSERVABILITY_PLAYBACK_HISTORY_H_

#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"

namespace umbra::observability {

inline constexpr absl::Duration kPlaybackHistoryPeriod = absl::Seconds(1);

struct PlaybackHistorySample {
  std::optional<std::int64_t> buffer_ahead_ms;
  std::optional<std::uint64_t> bandwidth_bps;
  std::optional<std::uint64_t> quality_bps;
  std::optional<std::uint64_t> dropped_frames;
  std::optional<std::int64_t> live_latency_ms;
  bool stalled = false;
};

struct PlaybackHistoryPoint {
  absl::Duration age;
  PlaybackHistorySample sample;
};

class PlaybackHistory {
 public:
  void Clear();
  void Add(base::TimeTicks at, PlaybackHistorySample sample);
  [[nodiscard]] std::vector<PlaybackHistoryPoint> Read(
      base::TimeTicks now) const;

 private:
  struct Entry {
    base::TimeTicks at;
    PlaybackHistorySample sample;
  };

  std::deque<Entry> entries_;
};

}

#endif
