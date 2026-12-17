#ifndef UMBRA_ADS_INTERSTITIAL_CONTENT_BREAKS_H_
#define UMBRA_ADS_INTERSTITIAL_CONTENT_BREAKS_H_

#include <string>
#include <vector>

#include "umbra/ads/ad_timeline.h"
#include "umbra/ads/interstitial_schedule.h"

namespace umbra::ads {

struct InterstitialContentBreaks {
  std::vector<ContentBreak> breaks;
  std::vector<std::string> warnings;
};

[[nodiscard]] InterstitialContentBreaks ContentBreaksFromInterstitials(
    const InterstitialSchedule& schedule);

}

#endif
