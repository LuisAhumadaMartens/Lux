#include "umbra/pipeline/playback_path.h"

#include <cassert>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/source/source_type.h"
#include "umbra/source/url.h"

namespace umbra::pipeline {
namespace {

bool Plays(const penumbra::UrlPlayerCapabilities& capabilities,
           source::SourceType type) {
  return type == source::SourceType::kHls && capabilities.protocols.hls;
}

base::ErrorDetail Unavailable(PlaybackPathReason reason) {
  const base::ErrorCatalogueEntry* entry =
      base::FindError(base::ErrorCode::kPlaybackPathUnavailable);
  assert(entry != nullptr);
  return {base::ErrorCode::kPlaybackPathUnavailable,
          entry->category,
          entry->severity,
          entry->retryable,
          std::map<std::string, std::string>{
              {"path",
               std::string(PlaybackPathName(PlaybackPathChoice::kUrlPlayer))},
              {"reason", std::string(PlaybackPathReasonName(reason))}},
          nullptr};
}

}

PlaybackPathResult SelectPlaybackPath(const PlaybackPathRequest& request) {
  const penumbra::UrlPlayerCapabilities& capabilities = request.capabilities;
  const bool plays = Plays(capabilities, request.source_type);
  switch (request.preference) {
    case settings::PlaybackPath::kPipeline:
      return PlaybackPathDecision{.path = PlaybackPathChoice::kPipeline,
                                  .reason = PlaybackPathReason::kRequested};
    case settings::PlaybackPath::kAvplayer:
      if (!capabilities.supported) {
        return Unavailable(PlaybackPathReason::kNoUrlPlayer);
      }
      if (!plays) {
        return Unavailable(PlaybackPathReason::kUnsupportedSource);
      }
      return PlaybackPathDecision{.path = PlaybackPathChoice::kUrlPlayer,
                                  .reason = PlaybackPathReason::kRequested};
    case settings::PlaybackPath::kAuto:
      break;
  }
  const bool external = request.needs.external_playback;
  const bool interstitials = request.needs.interstitials;
  if (!external && !interstitials) {
    return PlaybackPathDecision{.path = PlaybackPathChoice::kPipeline,
                                .reason = PlaybackPathReason::kDefault};
  }
  const bool serves_external =
      capabilities.supported && capabilities.features.external_playback;
  const bool serves_interstitials =
      capabilities.supported && capabilities.features.interstitials;
  if (!(external && serves_external) &&
      !(interstitials && serves_interstitials)) {
    return PlaybackPathDecision{.path = PlaybackPathChoice::kPipeline,
                                .reason = PlaybackPathReason::kNoUrlPlayer};
  }
  if (!plays) {
    return PlaybackPathDecision{
        .path = PlaybackPathChoice::kPipeline,
        .reason = PlaybackPathReason::kUnsupportedSource};
  }
  return PlaybackPathDecision{
      .path = PlaybackPathChoice::kUrlPlayer,
      .reason = external && serves_external
                    ? PlaybackPathReason::kExternalPlayback
                    : PlaybackPathReason::kInterstitials};
}

std::optional<source::SourceType> ClassifyPlaybackSource(
    std::string_view url, std::string_view type_hint) {
  const std::optional<source::SourceType> hinted =
      source::ParseSourceType(type_hint);
  if (hinted.has_value()) {
    return hinted;
  }
  const auto parsed = source::UrlReference::Parse(url);
  if (!parsed.ok()) {
    return std::nullopt;
  }
  const std::string extension = parsed->PathExtension();
  if (extension == "m3u8" || extension == "m3u") {
    return source::SourceType::kHls;
  }
  if (extension == "mpd") {
    return source::SourceType::kDash;
  }
  return std::nullopt;
}

std::string_view PlaybackPathName(PlaybackPathChoice path) {
  switch (path) {
    case PlaybackPathChoice::kPipeline:
      return "pipeline";
    case PlaybackPathChoice::kUrlPlayer:
      return "url_player";
  }
  return "pipeline";
}

std::string_view PlaybackPathReasonName(PlaybackPathReason reason) {
  switch (reason) {
    case PlaybackPathReason::kDefault:
      return "default";
    case PlaybackPathReason::kRequested:
      return "requested";
    case PlaybackPathReason::kExternalPlayback:
      return "external_playback";
    case PlaybackPathReason::kInterstitials:
      return "interstitials";
    case PlaybackPathReason::kNoUrlPlayer:
      return "no_url_player";
    case PlaybackPathReason::kUnsupportedSource:
      return "unsupported_source";
  }
  return "default";
}

}
