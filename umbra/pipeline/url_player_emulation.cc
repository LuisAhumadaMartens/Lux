#include "umbra/pipeline/url_player_emulation.h"

#include <algorithm>
#include <cassert>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/url_player_emulation_table.h"

namespace umbra::pipeline {
namespace {

base::ErrorDetail GapDetail(UrlPlayerGap gap,
                            std::map<std::string, std::string> context) {
  const base::ErrorCatalogueEntry* entry =
      base::FindError(base::ErrorCode::kUrlPlayerApiGap);
  assert(entry != nullptr);
  const UrlPlayerGapRow& row = UrlPlayerGapInfo(gap);
  context.emplace("gap", std::string(row.id));
  context.emplace("member", std::string(row.member));
  return {base::ErrorCode::kUrlPlayerApiGap,
          entry->category,
          entry->severity,
          entry->retryable,
          std::move(context),
          nullptr};
}

}

bool UrlPlayerHasFeature(const penumbra::UrlPlayerFeatures& features,
                         UrlPlayerFeature feature) {
  switch (feature) {
    case UrlPlayerFeature::kNone:
      return true;
    case UrlPlayerFeature::kExternalPlayback:
      return features.external_playback;
    case UrlPlayerFeature::kInterstitials:
      return features.interstitials;
    case UrlPlayerFeature::kAudioSelection:
      return features.audio_selection;
    case UrlPlayerFeature::kTextSelection:
      return features.text_selection;
    case UrlPlayerFeature::kVideoCeiling:
      return features.video_ceiling;
    case UrlPlayerFeature::kPitchControl:
      return features.pitch_control;
    case UrlPlayerFeature::kFastSeek:
      return features.fast_seek;
    case UrlPlayerFeature::kWallClock:
      return features.wall_clock;
  }
  return false;
}

const UrlPlayerGapRow& UrlPlayerGapInfo(UrlPlayerGap gap) {
  for (const UrlPlayerGapRow& row : kUrlPlayerGaps) {
    if (row.gap == gap) {
      return row;
    }
  }
  assert(false);
  return kUrlPlayerGaps.front();
}

base::ErrorDetail UrlPlayerGapDetail(UrlPlayerGap gap) {
  return GapDetail(gap, {});
}

std::optional<base::ErrorDetail> CheckUrlPlayerGap(
    UrlPlayerGap gap, const penumbra::UrlPlayerCapabilities& capabilities) {
  const UrlPlayerGapRow& row = UrlPlayerGapInfo(gap);
  switch (row.rule) {
    case UrlPlayerGapRule::kAlways:
      return UrlPlayerGapDetail(gap);
    case UrlPlayerGapRule::kWithoutFeature:
      if (UrlPlayerHasFeature(capabilities.features, row.feature)) {
        return std::nullopt;
      }
      return UrlPlayerGapDetail(gap);
    case UrlPlayerGapRule::kByValue:
      return std::nullopt;
  }
  return std::nullopt;
}

std::optional<base::ErrorDetail> CheckUrlPlayerRate(
    double rate, const penumbra::UrlPlayerCapabilities& capabilities) {
  if (rate == 0.0 || (rate >= capabilities.minimum_rate &&
                      rate <= capabilities.maximum_rate)) {
    return std::nullopt;
  }
  return GapDetail(UrlPlayerGap::kPlaybackRateRange,
                   {{"rate", absl::StrCat(rate)},
                    {"minimum_rate", absl::StrCat(capabilities.minimum_rate)},
                    {"maximum_rate", absl::StrCat(capabilities.maximum_rate)}});
}

bool UrlPlayerHonoursSetting(std::string_view key) {
  return std::ranges::none_of(
      kUrlPlayerUnhonouredSettings, [key](std::string_view prefix) {
        return prefix.ends_with('.') ? key.starts_with(prefix) : key == prefix;
      });
}

std::optional<base::ErrorDetail> CheckUrlPlayerSetting(std::string_view key) {
  if (UrlPlayerHonoursSetting(key)) {
    return std::nullopt;
  }
  return GapDetail(UrlPlayerGap::kUnhonouredSetting,
                   {{"setting", std::string(key)}});
}

}
