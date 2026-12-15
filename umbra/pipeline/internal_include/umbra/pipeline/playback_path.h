#ifndef UMBRA_PIPELINE_PLAYBACK_PATH_H_
#define UMBRA_PIPELINE_PLAYBACK_PATH_H_

#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>

#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_detail.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/source/source_type.h"

namespace umbra::pipeline {

enum class PlaybackPathChoice : uint8_t { kPipeline, kUrlPlayer };

enum class PlaybackPathReason : uint8_t {
  kDefault,
  kRequested,
  kExternalPlayback,
  kInterstitials,
  kNoUrlPlayer,
  kUnsupportedSource,
};

struct PlaybackPathNeeds {
  bool external_playback = false;
  bool interstitials = false;

  friend constexpr bool operator==(const PlaybackPathNeeds&,
                                   const PlaybackPathNeeds&) = default;
};

struct PlaybackPathRequest {
  settings::PlaybackPath preference = settings::PlaybackPath::kAuto;
  source::SourceType source_type = source::SourceType::kHls;
  penumbra::UrlPlayerCapabilities capabilities;
  PlaybackPathNeeds needs;
};

struct PlaybackPathDecision {
  PlaybackPathChoice path = PlaybackPathChoice::kPipeline;
  PlaybackPathReason reason = PlaybackPathReason::kDefault;

  friend constexpr bool operator==(const PlaybackPathDecision&,
                                   const PlaybackPathDecision&) = default;
};

using PlaybackPathResult =
    std::variant<PlaybackPathDecision, base::ErrorDetail>;

[[nodiscard]] PlaybackPathResult SelectPlaybackPath(
    const PlaybackPathRequest& request);
[[nodiscard]] std::optional<source::SourceType> ClassifyPlaybackSource(
    std::string_view url, std::string_view type_hint);
[[nodiscard]] std::string_view PlaybackPathName(PlaybackPathChoice path);
[[nodiscard]] std::string_view PlaybackPathReasonName(
    PlaybackPathReason reason);

}

#endif
