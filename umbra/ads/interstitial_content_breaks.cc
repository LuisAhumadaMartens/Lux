#include "umbra/ads/interstitial_content_breaks.h"

#include <string>
#include <utility>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_timeline.h"
#include "umbra/ads/interstitial_schedule.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

bool IsFiniteNonNegative(MediaTime time) {
  return time.is_finite() && time >= MediaTime::Zero();
}

bool IsFiniteNonNegative(TimeDelta delta) {
  return delta.is_finite() && delta >= TimeDelta::Zero();
}

}

InterstitialContentBreaks ContentBreaksFromInterstitials(
    const InterstitialSchedule& schedule) {
  InterstitialContentBreaks result;
  MediaTime previous_resume = MediaTime::Zero();
  for (const ScheduledInterstitial& entry : schedule.entries) {
    const std::string& id = entry.ad_break.id;
    if (!IsFiniteNonNegative(entry.start)) {
      result.warnings.push_back(
          absl::StrCat("interstitial '", id, "' has no start time"));
      continue;
    }
    TimeDelta ad_duration = entry.ad_break.duration;
    if (entry.ad_break.playout_limit.has_value() &&
        (!ad_duration.is_finite() ||
         *entry.ad_break.playout_limit < ad_duration)) {
      ad_duration = *entry.ad_break.playout_limit;
    }
    if (!IsFiniteNonNegative(ad_duration)) {
      result.warnings.push_back(
          absl::StrCat("interstitial '", id, "' has no known duration"));
      continue;
    }
    if (entry.start < previous_resume) {
      result.warnings.push_back(absl::StrCat(
          "interstitial '", id,
          "' starts inside content that an earlier interstitial replaces"));
      continue;
    }
    TimeDelta advance = entry.resume_at.is_finite()
                            ? entry.resume_at - entry.start
                            : TimeDelta::Zero();
    if (!IsFiniteNonNegative(advance)) {
      advance = TimeDelta::Zero();
    }
    previous_resume = entry.start + advance;
    ContentBreak content_break;
    content_break.id = id;
    content_break.content_start = entry.start;
    content_break.ad_duration = ad_duration;
    content_break.content_advance = advance;
    result.breaks.push_back(std::move(content_break));
  }
  return result;
}

}
