#include "umbra/ads/interstitial_session.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/interstitial_asset_list.h"
#include "umbra/ads/interstitial_schedule.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

}

InterstitialStrategy ResolveInterstitialStrategy(
    const settings::Store& settings, bool concurrent_decoders) {
  if (concurrent_decoders &&
      settings.Get(settings::kAdsInterstitialsStrategy) ==
          settings::AdsInterstitialsStrategy::kSecondPipeline) {
    return InterstitialStrategy::kSecondPipeline;
  }
  return InterstitialStrategy::kInPlace;
}

InterstitialSessionOptions InterstitialSessionOptionsFrom(
    const settings::Store& settings) {
  InterstitialSessionOptions options;
  options.asset_list_timeout =
      InterstitialAssetListOptionsFrom(settings).timeout;
  return options;
}

InterstitialSession::InterstitialSession(ScheduledInterstitial entry,
                                         InterstitialSessionOptions options)
    : entry_(std::move(entry)),
      options_(std::move(options)),
      languages_(options_.languages) {}

TimeDelta InterstitialSession::BreakElapsed() const {
  return completed_ + asset_position_;
}

InterstitialEvent InterstitialSession::Event(InterstitialEventType type) const {
  InterstitialEvent event;
  event.type = type;
  event.break_id = entry_.ad_break.id;
  event.asset_index = asset_index_;
  event.asset_count = assets_.size();
  event.languages = languages_;
  return event;
}

std::string InterstitialSession::AssetRequestUri(const std::string& uri) const {
  InterstitialRequestContext context;
  context.interstitial_id = entry_.ad_break.id;
  context.primary_id = options_.primary_id;
  if (options_.join_offset > TimeDelta::Zero()) {
    context.start_offset = options_.join_offset;
  }
  return AddInterstitialQuery(uri, context);
}

std::vector<InterstitialEvent> InterstitialSession::Start(MediaTime now) {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kIdle) {
    return events;
  }
  const std::optional<manifest::HlsInterstitial>& interstitial =
      entry_.ad_break.interstitial;
  if (!interstitial.has_value() || !interstitial->HasOneAsset()) {
    Finish(InterstitialEventType::kBreakCancelled, entry_.start,
           "interstitial has no single asset source", events);
    return events;
  }
  if (interstitial->asset_uri.has_value()) {
    InterstitialAsset asset;
    asset.uri = *interstitial->asset_uri;
    asset.duration = entry_.ad_break.duration;
    assets_.push_back(std::move(asset));
    skip_control_ = ResolveSkipControl(*interstitial, std::nullopt);
    BeginAssets(events);
    return events;
  }
  if (!interstitial->asset_list.has_value()) {
    Finish(InterstitialEventType::kBreakCancelled, entry_.start,
           "interstitial has no single asset source", events);
    return events;
  }
  state_ = InterstitialSessionState::kResolving;
  list_requested_at_ = now;
  InterstitialEvent event = Event(InterstitialEventType::kAssetListRequested);
  event.uri = AssetRequestUri(*interstitial->asset_list);
  events.push_back(std::move(event));
  return events;
}

std::vector<InterstitialEvent> InterstitialSession::AssetListLoaded(
    const absl::StatusOr<InterstitialAssetList>& list) {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kResolving) {
    return events;
  }
  if (!list.ok() || !entry_.ad_break.interstitial.has_value()) {
    Finish(InterstitialEventType::kBreakCancelled, entry_.start,
           std::string(list.status().message()), events);
    return events;
  }
  assets_ = list->assets;
  skip_control_ =
      ResolveSkipControl(*entry_.ad_break.interstitial, list->skip_control);
  BeginAssets(events);
  return events;
}

void InterstitialSession::BeginAssets(std::vector<InterstitialEvent>& events) {
  state_ = InterstitialSessionState::kPlaying;
  TimeDelta skipped = TimeDelta::Zero();
  std::size_t index = 0;
  while (index < assets_.size()) {
    const TimeDelta duration = assets_[index].duration;
    if (!duration.is_finite() || skipped + duration > options_.join_offset) {
      break;
    }
    skipped = skipped + duration;
    ++index;
  }
  completed_ = skipped;
  asset_index_ = index;
  events.push_back(Event(InterstitialEventType::kBreakStarted));
  if (index >= assets_.size() || PlayoutLimitReached()) {
    Finish(InterstitialEventType::kBreakEnded, entry_.resume_at, "", events);
    return;
  }
  TimeDelta start = options_.join_offset - skipped;
  if (start < TimeDelta::Zero()) {
    start = TimeDelta::Zero();
  }
  StartAsset(index, start, events);
}

void InterstitialSession::StartAsset(std::size_t index, TimeDelta start,
                                     std::vector<InterstitialEvent>& events) {
  asset_index_ = index;
  asset_start_ = start;
  asset_position_ = start;
  InterstitialEvent started = Event(InterstitialEventType::kAssetStarted);
  started.uri = AssetRequestUri(assets_[index].uri);
  started.asset_start = start;
  started.asset_duration = assets_[index].duration;
  events.push_back(std::move(started));
  if (index + 1 < assets_.size()) {
    InterstitialEvent preload = Event(InterstitialEventType::kAssetPreload);
    preload.asset_index = index + 1;
    preload.uri = AssetRequestUri(assets_[index + 1].uri);
    preload.asset_duration = assets_[index + 1].duration;
    events.push_back(std::move(preload));
  }
  UpdateSkip(events);
}

std::vector<InterstitialEvent> InterstitialSession::Tick(MediaTime now) {
  std::vector<InterstitialEvent> events;
  if (state_ == InterstitialSessionState::kResolving && now.is_finite() &&
      list_requested_at_.is_finite() &&
      now - list_requested_at_ >= options_.asset_list_timeout) {
    Finish(InterstitialEventType::kBreakCancelled, entry_.start,
           "asset list request timed out", events);
  }
  return events;
}

std::vector<InterstitialEvent> InterstitialSession::Progress(
    TimeDelta asset_position) {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kPlaying ||
      !asset_position.is_finite()) {
    return events;
  }
  if (asset_position > asset_position_) {
    asset_position_ = asset_position;
  }
  UpdateSkip(events);
  if (PlayoutLimitReached()) {
    Finish(InterstitialEventType::kBreakEnded, entry_.resume_at, "", events);
  }
  return events;
}

std::vector<InterstitialEvent> InterstitialSession::AssetEnded() {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kPlaying) {
    return events;
  }
  events.push_back(Event(InterstitialEventType::kAssetEnded));
  const TimeDelta duration = assets_[asset_index_].duration;
  completed_ = completed_ + (duration.is_finite() && duration > asset_position_
                                 ? duration
                                 : asset_position_);
  asset_position_ = TimeDelta::Zero();
  NextAsset(events);
  return events;
}

std::vector<InterstitialEvent> InterstitialSession::AssetFailed(
    const std::string& message) {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kPlaying) {
    return events;
  }
  InterstitialEvent failed = Event(InterstitialEventType::kAssetFailed);
  failed.message = message;
  events.push_back(std::move(failed));
  const std::optional<manifest::HlsInterstitial>& interstitial =
      entry_.ad_break.interstitial;
  if (!interstitial.has_value() || !interstitial->asset_list.has_value()) {
    Finish(InterstitialEventType::kBreakCancelled, entry_.start, message,
           events);
    return events;
  }
  completed_ = completed_ + asset_position_;
  asset_position_ = TimeDelta::Zero();
  NextAsset(events);
  return events;
}

std::vector<InterstitialEvent> InterstitialSession::Skip() {
  std::vector<InterstitialEvent> events;
  if (state_ != InterstitialSessionState::kPlaying || !skip_visible_) {
    return events;
  }
  events.push_back(Event(InterstitialEventType::kSkipped));
  Finish(InterstitialEventType::kBreakEnded, entry_.resume_at, "", events);
  return events;
}

void InterstitialSession::SelectLanguages(TrackLanguages languages) {
  languages_ = std::move(languages);
}

void InterstitialSession::NextAsset(std::vector<InterstitialEvent>& events) {
  if (asset_index_ + 1 >= assets_.size() || PlayoutLimitReached()) {
    Finish(InterstitialEventType::kBreakEnded, entry_.resume_at, "", events);
    return;
  }
  StartAsset(asset_index_ + 1, TimeDelta::Zero(), events);
}

void InterstitialSession::UpdateSkip(std::vector<InterstitialEvent>& events) {
  if (!skip_control_.offset.has_value()) {
    return;
  }
  const TimeDelta elapsed = BreakElapsed();
  const TimeDelta offset = *skip_control_.offset;
  const bool after_window = skip_control_.duration.has_value() &&
                            elapsed >= offset + *skip_control_.duration;
  const bool visible = elapsed >= offset && !after_window;
  if (visible == skip_visible_) {
    return;
  }
  skip_visible_ = visible;
  InterstitialEvent event = Event(visible ? InterstitialEventType::kSkipShown
                                          : InterstitialEventType::kSkipHidden);
  if (visible) {
    event.skip_label_id = skip_control_.label_id;
  }
  events.push_back(std::move(event));
}

bool InterstitialSession::PlayoutLimitReached() const {
  const std::optional<TimeDelta>& limit = entry_.ad_break.playout_limit;
  return limit.has_value() && limit->is_finite() && BreakElapsed() >= *limit;
}

void InterstitialSession::Finish(InterstitialEventType type,
                                 MediaTime resume_at,
                                 const std::string& message,
                                 std::vector<InterstitialEvent>& events) {
  if (skip_visible_) {
    skip_visible_ = false;
    events.push_back(Event(InterstitialEventType::kSkipHidden));
  }
  InterstitialEvent event = Event(type);
  event.resume_at = resume_at.is_finite() ? resume_at : entry_.start;
  event.message = message;
  events.push_back(std::move(event));
  state_ = InterstitialSessionState::kEnded;
}

std::optional<ScheduledInterstitial> InterstitialForSeek(
    const InterstitialSchedule& schedule, MediaTime target) {
  if (!target.is_finite()) {
    return std::nullopt;
  }
  for (const ScheduledInterstitial& entry : schedule.entries) {
    if (entry.start.is_finite() && entry.resume_at.is_finite() &&
        entry.start < entry.resume_at && entry.start <= target &&
        target < entry.resume_at) {
      return entry;
    }
  }
  return std::nullopt;
}

}
