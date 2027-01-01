#include "umbra/observability/playback_history.h"

#include <vector>

#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"

namespace umbra::observability {
namespace {

constexpr absl::Duration kHistoryWindow = absl::Seconds(60);

}

void PlaybackHistory::Clear() { entries_.clear(); }

void PlaybackHistory::Add(base::TimeTicks at, PlaybackHistorySample sample) {
  if (!entries_.empty() && at - entries_.back().at < kPlaybackHistoryPeriod) {
    return;
  }
  while (!entries_.empty() && at - entries_.front().at >= kHistoryWindow) {
    entries_.pop_front();
  }
  entries_.push_back({.at = at, .sample = sample});
}

std::vector<PlaybackHistoryPoint> PlaybackHistory::Read(
    base::TimeTicks now) const {
  std::vector<PlaybackHistoryPoint> points;
  points.reserve(entries_.size());
  for (const Entry& entry : entries_) {
    const auto age = now - entry.at;
    if (age >= absl::ZeroDuration() && age < kHistoryWindow) {
      points.push_back({.age = age, .sample = entry.sample});
    }
  }
  return points;
}

}
