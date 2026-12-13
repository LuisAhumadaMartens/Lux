#include "umbra/ads/interstitial_schedule.h"

#include <algorithm>
#include <span>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

int PlacementOrder(InterstitialPlacement placement) {
  switch (placement) {
    case InterstitialPlacement::kPreRoll:
      return 0;
    case InterstitialPlacement::kMidRoll:
      return 1;
    case InterstitialPlacement::kPostRoll:
      return 2;
  }
  return 1;
}

penumbra::MediaTime ResolveAt(
    const manifest::AdBreak& ad_break, penumbra::MediaTime start,
    std::span<const manifest::HlsInterstitialPreload> preloads,
    const InterstitialScheduleOptions& options) {
  if (!start.is_finite()) {
    return penumbra::MediaTime::Unknown();
  }
  penumbra::MediaTime resolve_at = start - options.lookahead;
  for (const manifest::HlsInterstitialPreload& preload : preloads) {
    const bool class_matches =
        !preload.target_class.has_value() ||
        !ad_break.interstitial.has_value() ||
        *preload.target_class == ad_break.interstitial->date_range_class;
    if (preload.target_id == ad_break.id && class_matches &&
        preload.start.is_finite()) {
      resolve_at = std::min(resolve_at, preload.start);
    }
  }
  return std::max(resolve_at, options.join);
}

penumbra::MediaTime ResumeAt(const manifest::AdBreak& ad_break,
                             penumbra::MediaTime start) {
  if (!start.is_finite()) {
    return penumbra::MediaTime::Unknown();
  }
  if (ad_break.resume_offset.has_value()) {
    return start + *ad_break.resume_offset;
  }
  penumbra::TimeDelta offset = ad_break.duration.is_finite()
                                   ? ad_break.duration
                                   : penumbra::TimeDelta::FromMicroseconds(0);
  if (ad_break.playout_limit.has_value() &&
      (!ad_break.duration.is_finite() || *ad_break.playout_limit < offset)) {
    offset = *ad_break.playout_limit;
  }
  return start + offset;
}

}

InterstitialScheduleOptions InterstitialScheduleOptionsFrom(
    const settings::Store& settings) {
  InterstitialScheduleOptions options;
  options.enabled = settings.Get(settings::kAdsInterstitialsEnabled);
  options.lookahead = penumbra::TimeDelta::FromMilliseconds(
      settings.Get(settings::kAdsInterstitialsLookaheadMs));
  return options;
}

InterstitialSchedule ScheduleInterstitials(
    std::span<const manifest::AdBreak> breaks,
    std::span<const manifest::HlsInterstitialPreload> preloads,
    const InterstitialScheduleOptions& options) {
  InterstitialSchedule schedule;
  if (!options.enabled) {
    return schedule;
  }
  for (const manifest::AdBreak& ad_break : breaks) {
    if (!ad_break.interstitial.has_value()) {
      continue;
    }
    const manifest::HlsInterstitial& interstitial = *ad_break.interstitial;
    if (!interstitial.HasOneAsset()) {
      schedule.warnings.push_back(
          absl::StrCat("HLS interstitial ", ad_break.id,
                       " needs exactly one of X-ASSET-URI and X-ASSET-LIST; "
                       "it is not scheduled"));
      continue;
    }
    if (interstitial.cue.once &&
        std::ranges::find(options.played_once, ad_break.id) !=
            options.played_once.end()) {
      continue;
    }
    ScheduledInterstitial entry;
    entry.ad_break = ad_break;
    if (interstitial.cue.pre) {
      entry.placement = InterstitialPlacement::kPreRoll;
      entry.start = options.join;
    } else if (interstitial.cue.post) {
      entry.placement = InterstitialPlacement::kPostRoll;
      entry.start = options.end;
    } else {
      entry.placement = InterstitialPlacement::kMidRoll;
      entry.start = ad_break.start;
      if (!entry.start.is_finite()) {
        schedule.warnings.push_back(
            absl::StrCat("HLS interstitial ", ad_break.id,
                         " has no position on the primary timeline; it is not "
                         "scheduled"));
        continue;
      }
      if (entry.start < options.join) {
        continue;
      }
    }
    entry.resolve_at = ResolveAt(ad_break, entry.start, preloads, options);
    entry.resume_at = ResumeAt(ad_break, entry.start);
    schedule.entries.push_back(std::move(entry));
  }
  std::ranges::stable_sort(
      schedule.entries,
      [](const ScheduledInterstitial& a, const ScheduledInterstitial& b) {
        const int order_a = PlacementOrder(a.placement);
        const int order_b = PlacementOrder(b.placement);
        if (order_a != order_b) {
          return order_a < order_b;
        }
        if (a.placement == InterstitialPlacement::kMidRoll) {
          return a.start < b.start;
        }
        return false;
      });
  return schedule;
}

}
