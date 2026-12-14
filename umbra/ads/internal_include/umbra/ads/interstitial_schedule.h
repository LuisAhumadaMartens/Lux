#ifndef UMBRA_ADS_INTERSTITIAL_SCHEDULE_H_
#define UMBRA_ADS_INTERSTITIAL_SCHEDULE_H_

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/store.h"

namespace umbra::ads {

struct InterstitialScheduleOptions {
  bool enabled = true;
  penumbra::TimeDelta lookahead = penumbra::TimeDelta::FromMilliseconds(10000);
  penumbra::MediaTime join = penumbra::MediaTime::FromMicroseconds(0);
  penumbra::MediaTime end = penumbra::MediaTime::Unknown();
  std::vector<std::string> played_once;
};

[[nodiscard]] InterstitialScheduleOptions InterstitialScheduleOptionsFrom(
    const settings::Store& settings);

enum class InterstitialPlacement : std::uint8_t {
  kPreRoll,
  kMidRoll,
  kPostRoll,
};

struct ScheduledInterstitial {
  manifest::AdBreak ad_break;
  InterstitialPlacement placement = InterstitialPlacement::kMidRoll;
  penumbra::MediaTime start = penumbra::MediaTime::Unknown();
  penumbra::MediaTime resolve_at = penumbra::MediaTime::Unknown();
  penumbra::MediaTime resume_at = penumbra::MediaTime::Unknown();

  friend bool operator==(const ScheduledInterstitial&,
                         const ScheduledInterstitial&) = default;
};

struct InterstitialSchedule {
  std::vector<ScheduledInterstitial> entries;
  std::vector<std::string> warnings;
};

[[nodiscard]] InterstitialScheduleOptions AlternativeMpdScheduleOptionsFrom(
    const settings::Store& settings);

[[nodiscard]] InterstitialSchedule ScheduleAlternativeMpdBreaks(
    std::span<const manifest::AdBreak> breaks,
    const InterstitialScheduleOptions& options);

[[nodiscard]] InterstitialSchedule ScheduleInterstitials(
    std::span<const manifest::AdBreak> breaks,
    std::span<const manifest::HlsInterstitialPreload> preloads,
    const InterstitialScheduleOptions& options);

}

#endif
