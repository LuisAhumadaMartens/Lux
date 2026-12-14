#ifndef UMBRA_ADS_AD_CLOCK_H_
#define UMBRA_ADS_AD_CLOCK_H_

#include <optional>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {

class ProviderTimeMapping {
 public:
  virtual ~ProviderTimeMapping() = default;
  [[nodiscard]] virtual bool HasMapping() const = 0;
  [[nodiscard]] virtual penumbra::MediaTime ContentTimeForStreamTime(
      penumbra::MediaTime stream_time) const = 0;
  [[nodiscard]] virtual penumbra::MediaTime StreamTimeForContentTime(
      penumbra::MediaTime content_time) const = 0;
  [[nodiscard]] virtual std::optional<TimelineBreak> PreviousBreakForStreamTime(
      penumbra::MediaTime stream_time) const = 0;
};

using AdTimes = ElementTimes;

class AdClock {
 public:
  AdClock() = default;
  AdClock(AdModel model, AdTimeline timeline);

  void SetTimeline(AdTimeline timeline);
  void SetProviderMapping(const ProviderTimeMapping* mapping);

  [[nodiscard]] AdModel Model() const { return model_; }
  [[nodiscard]] bool ProviderOwnsMapping() const;

  [[nodiscard]] AdTimes TimesAt(penumbra::MediaTime stream_time) const;
  [[nodiscard]] penumbra::MediaTime CurrentTimeForStreamTime(
      penumbra::MediaTime stream_time) const;
  [[nodiscard]] penumbra::MediaTime StreamTimeForCurrentTime(
      penumbra::MediaTime current_time) const;
  [[nodiscard]] penumbra::MediaTime ContentTimeForStreamTime(
      penumbra::MediaTime stream_time) const;
  [[nodiscard]] penumbra::MediaTime StreamTimeForContentTime(
      penumbra::MediaTime content_time) const;
  [[nodiscard]] std::optional<TimelineBreak> PreviousBreakForStreamTime(
      penumbra::MediaTime stream_time) const;
  [[nodiscard]] std::optional<BreakPosition> BreakAtStreamTime(
      penumbra::MediaTime stream_time) const;

 private:
  AdModel model_ = AdModel::kNone;
  AdTimeline timeline_;
  const ProviderTimeMapping* provider_ = nullptr;
};

}

#endif
