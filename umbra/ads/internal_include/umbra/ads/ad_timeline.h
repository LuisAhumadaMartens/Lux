#ifndef UMBRA_ADS_AD_TIMELINE_H_
#define UMBRA_ADS_AD_TIMELINE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/interstitial_schedule.h"

namespace umbra::ads {

struct ContentBreak {
  std::string id;
  penumbra::MediaTime content_start;
  penumbra::TimeDelta ad_duration;
  penumbra::TimeDelta content_advance;
};

struct StreamBreak {
  std::string id;
  penumbra::MediaTime stream_start;
  penumbra::TimeDelta ad_duration;
};

enum class BoundaryPreference : std::uint8_t { kBeforeBreak, kAfterBreak };

struct TimelineBreak {
  std::string id;
  penumbra::MediaTime stream_start;
  penumbra::MediaTime stream_end;
  penumbra::MediaTime content_start;
  penumbra::MediaTime content_resume;

  friend bool operator==(const TimelineBreak&, const TimelineBreak&) = default;
};

struct BreakPosition {
  TimelineBreak ad_break;
  penumbra::TimeDelta offset;

  friend bool operator==(const BreakPosition&, const BreakPosition&) = default;
};

class AdTimeline {
 public:
  AdTimeline() = default;

  [[nodiscard]] static absl::StatusOr<AdTimeline> FromContentBreaks(
      std::vector<ContentBreak> breaks);
  [[nodiscard]] static absl::StatusOr<AdTimeline> FromStreamBreaks(
      std::vector<StreamBreak> breaks);
  [[nodiscard]] static absl::StatusOr<AdTimeline> FromLiveStreamBreaks(
      std::vector<StreamBreak> breaks);

  [[nodiscard]] penumbra::MediaTime ContentTimeForStreamTime(
      penumbra::MediaTime stream_time) const;
  [[nodiscard]] penumbra::MediaTime StreamTimeForContentTime(
      penumbra::MediaTime content_time,
      BoundaryPreference preference = BoundaryPreference::kAfterBreak) const;
  [[nodiscard]] std::optional<TimelineBreak> PreviousBreakForStreamTime(
      penumbra::MediaTime stream_time) const;
  [[nodiscard]] std::optional<BreakPosition> BreakAtStreamTime(
      penumbra::MediaTime stream_time) const;

  [[nodiscard]] const std::vector<TimelineBreak>& Breaks() const {
    return breaks_;
  }
  [[nodiscard]] bool ContentEqualsStream() const {
    return content_equals_stream_;
  }
  [[nodiscard]] penumbra::TimeDelta TotalAdDuration() const;

 private:
  AdTimeline(std::vector<TimelineBreak> breaks, bool content_equals_stream)
      : breaks_(std::move(breaks)),
        content_equals_stream_(content_equals_stream) {}

  std::vector<TimelineBreak> breaks_;
  bool content_equals_stream_ = false;
};

enum class AdModel : std::uint8_t {
  kNone,
  kClientSide,
  kServerGuided,
  kStitched,
};

struct ElementTimes {
  penumbra::MediaTime current_time = penumbra::MediaTime::Unknown();
  penumbra::MediaTime content_time = penumbra::MediaTime::Unknown();
  std::optional<BreakPosition> current_break;

  friend bool operator==(const ElementTimes&, const ElementTimes&) = default;
};

[[nodiscard]] ElementTimes ElementTimesForStreamTime(
    AdModel model, const AdTimeline& timeline, penumbra::MediaTime stream_time);
[[nodiscard]] penumbra::MediaTime StreamTimeForCurrentTime(
    AdModel model, const AdTimeline& timeline, penumbra::MediaTime current_time,
    BoundaryPreference preference = BoundaryPreference::kAfterBreak);
[[nodiscard]] penumbra::TimeDelta ContentDuration(
    const AdTimeline& timeline, penumbra::TimeDelta stream_duration);
[[nodiscard]] penumbra::TimeDelta ElementDuration(
    AdModel model, const AdTimeline& timeline,
    penumbra::TimeDelta stream_duration);

struct InterstitialContentBreaks {
  std::vector<ContentBreak> breaks;
  std::vector<std::string> warnings;
};

[[nodiscard]] InterstitialContentBreaks ContentBreaksFromInterstitials(
    const InterstitialSchedule& schedule);

}

#endif
