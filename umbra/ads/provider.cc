#include "umbra/ads/provider.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/click_through.h"

namespace umbra::ads {

namespace {

ProviderResult InvalidPodIndex() {
  return {.ok = false,
          .provider_code = "invalid_pod_index",
          .message = "the ad pod has no creative at this position"};
}

}

ProviderResult ProviderLifecycle::StartScheduledAd(const AdBreak& ad_break,
                                                   std::size_t pod_index) {
  if (pod_index >= ad_break.pod.ads.size()) {
    return InvalidPodIndex();
  }
  return StartAd(ad_break.pod.ads[pod_index]);
}

void ProviderLifecycle::OnTimedMetadata(const TimedMetadata& metadata) {
  static_cast<void>(metadata);
}

ProviderResult ProviderLifecycle::ClickAd() {
  return {.ok = false,
          .provider_code = "click_unsupported",
          .message = "provider does not accept click-through requests"};
}

BuiltInAdProvider::BuiltInAdProvider(RequestHandler request_handler)
    : request_handler_(std::move(request_handler)) {}

ProviderCapabilities BuiltInAdProvider::Capabilities() const {
  return {.renders_own_ui = false,
          .owns_skip_control = false,
          .fires_own_beacons = false,
          .supports_preloading = true,
          .needs_content_video_element = false};
}

ProviderResult BuiltInAdProvider::RequestAds(const AdRequest& request) {
  if (destroyed_) {
    return {.ok = false,
            .provider_code = "destroyed",
            .message = "provider has been destroyed"};
  }
  if (!request_handler_) {
    return {.ok = false,
            .provider_code = "request_unavailable",
            .message = "ad request handler is unavailable"};
  }
  std::vector<AdBreak> requested_breaks;
  ProviderResult result = request_handler_(request, requested_breaks);
  if (!result.ok) {
    AdProviderEvent event = Event(AdProviderEvent::Type::kAdError);
    event.provider_code = result.provider_code;
    Emit(event);
    return result;
  }
  breaks_ = std::move(requested_breaks);
  const AdProviderEvent event = Event(AdProviderEvent::Type::kAdsLoaded);
  Emit(event);
  return result;
}

ProviderResult BuiltInAdProvider::StartAd(const Ad& ad) {
  const AdBreak* match = nullptr;
  std::size_t pod_index = 0;
  for (const AdBreak& ad_break : breaks_) {
    for (std::size_t index = 0; index < ad_break.pod.ads.size(); ++index) {
      if (ad_break.pod.ads[index].id == ad.id) {
        if (match != nullptr) {
          return {.ok = false,
                  .provider_code = "ambiguous_ad",
                  .message = "the ad id identifies multiple pod entries"};
        }
        match = &ad_break;
        pod_index = index;
      }
    }
  }
  return StartCreative(ad, match, pod_index);
}

ProviderResult BuiltInAdProvider::StartScheduledAd(const AdBreak& ad_break,
                                                   std::size_t pod_index) {
  if (pod_index >= ad_break.pod.ads.size()) {
    return InvalidPodIndex();
  }
  return StartCreative(ad_break.pod.ads[pod_index], &ad_break, pod_index);
}

ProviderResult BuiltInAdProvider::StartCreative(const Ad& ad,
                                                const AdBreak* ad_break,
                                                std::size_t pod_index) {
  if (destroyed_) {
    return {.ok = false,
            .provider_code = "destroyed",
            .message = "provider has been destroyed"};
  }
  const std::uint64_t generation = ++ad_generation_;
  ++break_generation_;
  active_ad_ = ad;
  paused_ = false;
  if (!IsOpenableClickThrough(active_ad_->click_through_url)) {
    active_ad_->click_through_url.clear();
  }
  elapsed_ = penumbra::TimeDelta::Zero();
  const bool begin_break =
      !active_break_ || ad_break == nullptr || active_break_id_ != ad_break->id;
  active_break_ = true;
  active_break_id_ = ad_break == nullptr ? std::string() : ad_break->id;
  active_pod_position_ = pod_index;
  active_pod_size_ = 1;
  if (ad_break != nullptr) {
    active_pod_size_ =
        ad_break->pod.size == 0 ? ad_break->pod.ads.size() : ad_break->pod.size;
  }
  last_quartile_ = 0;
  skippable_ = ad.skippable && ad.skip_offset.is_finite() &&
               ad.skip_offset == penumbra::TimeDelta::Zero();
  if (begin_break) {
    const AdProviderEvent break_event =
        Event(AdProviderEvent::Type::kAdBreakStart);
    Emit(break_event);
    if (generation != ad_generation_) {
      return {};
    }
  }
  const AdProviderEvent event = Event(AdProviderEvent::Type::kAdStart);
  Emit(event);
  if (generation != ad_generation_) {
    return {};
  }
  AdProviderEvent skip_state_event =
      Event(AdProviderEvent::Type::kAdSkippableStateChange);
  skip_state_event.skippable = skippable_;
  Emit(skip_state_event);
  return {};
}

ProviderResult BuiltInAdProvider::PauseAd() {
  if (active_ad_ && !paused_) {
    paused_ = true;
    const AdProviderEvent event = Event(AdProviderEvent::Type::kAdPause);
    Emit(event);
  }
  return {};
}

ProviderResult BuiltInAdProvider::ResumeAd() {
  if (active_ad_ && paused_) {
    paused_ = false;
    const AdProviderEvent event = Event(AdProviderEvent::Type::kAdResume);
    Emit(event);
  }
  return {};
}

ProviderResult BuiltInAdProvider::SkipAd() {
  if (destroyed_) {
    return {.ok = false,
            .provider_code = "destroyed",
            .message = "provider has been destroyed"};
  }
  if (!active_ad_) {
    return {.ok = false,
            .provider_code = "no_active_ad",
            .message = "there is no active ad to skip"};
  }
  if (!skippable_) {
    return {.ok = false,
            .provider_code = "not_skippable",
            .message = "the active ad cannot be skipped yet"};
  }
  const AdProviderEvent event = Event(AdProviderEvent::Type::kAdSkip);
  active_ad_.reset();
  ++ad_generation_;
  Emit(event);
  return {};
}

ProviderResult BuiltInAdProvider::ClickAd() {
  if (destroyed_) {
    return {.ok = false,
            .provider_code = "destroyed",
            .message = "provider has been destroyed"};
  }
  if (!active_ad_) {
    return {.ok = false,
            .provider_code = "no_active_ad",
            .message = "there is no active ad to click"};
  }
  if (active_ad_->click_through_url.empty()) {
    return {.ok = false,
            .provider_code = "no_click_through",
            .message = "the active ad has no click-through to open"};
  }
  ReportClick();
  return {};
}

ProviderResult BuiltInAdProvider::Resize(AdSize size) {
  if (size.width < 0 || size.height < 0) {
    return {.ok = false,
            .provider_code = "invalid_size",
            .message = "ad size must be non-negative"};
  }
  return {};
}

void BuiltInAdProvider::ContentProgress(penumbra::MediaTime position) {
  static_cast<void>(position);
}

void BuiltInAdProvider::ContentComplete() {
  if (!destroyed_) {
    const AdProviderEvent event =
        Event(AdProviderEvent::Type::kAllAdsCompleted);
    Emit(event);
  }
}

void BuiltInAdProvider::SetEventCallback(AdProviderEventCallback callback) {
  event_callback_ =
      callback ? std::make_shared<AdProviderEventCallback>(std::move(callback))
               : nullptr;
}

void BuiltInAdProvider::Destroy() {
  ++ad_generation_;
  destroyed_ = true;
  active_ad_.reset();
  active_break_ = false;
  breaks_.clear();
  event_callback_ = {};
}

void BuiltInAdProvider::ReportProgress(penumbra::TimeDelta elapsed) {
  if (destroyed_ || !active_ad_ || !elapsed.is_finite() ||
      elapsed < penumbra::TimeDelta::Zero()) {
    return;
  }
  elapsed_ = elapsed;
  AdProviderEvent progress = Event(AdProviderEvent::Type::kAdProgress);
  progress.current_time = elapsed;
  const std::uint64_t generation = ad_generation_;
  Emit(progress);
  if (destroyed_ || !active_ad_ || ad_generation_ != generation) {
    return;
  }
  if (active_ad_->skippable && active_ad_->skip_offset.is_finite() &&
      active_ad_->skip_offset >= penumbra::TimeDelta::Zero() &&
      elapsed >= active_ad_->skip_offset) {
    SetSkippable(true);
    if (generation != ad_generation_ || !active_ad_) {
      return;
    }
  }
  const penumbra::TimeDelta duration = active_ad_->duration;
  if (!duration.is_finite() || duration <= penumbra::TimeDelta::Zero()) {
    return;
  }
  const std::int64_t duration_us = duration.InMicroseconds();
  for (std::uint8_t quartile = 1; quartile <= 3; ++quartile) {
    const std::int64_t threshold =
        ((duration_us / 4) * quartile) + (((duration_us % 4) * quartile) / 4);
    if (quartile <= last_quartile_ || elapsed.InMicroseconds() < threshold) {
      continue;
    }
    AdProviderEvent event = Event(AdProviderEvent::Type::kAdQuartile);
    event.current_time = elapsed;
    event.quartile = quartile;
    last_quartile_ = quartile;
    Emit(event);
    if (destroyed_ || !active_ad_ || ad_generation_ != generation) {
      return;
    }
  }
}

void BuiltInAdProvider::ReportClick() {
  if (!destroyed_ && active_ad_) {
    const AdProviderEvent event = Event(AdProviderEvent::Type::kAdClick);
    Emit(event);
  }
}

void BuiltInAdProvider::ReportMuted(bool muted) {
  if (!destroyed_ && active_ad_) {
    const AdProviderEvent::Type type = muted ? AdProviderEvent::Type::kAdMute
                                             : AdProviderEvent::Type::kAdUnmute;
    const AdProviderEvent event = Event(type);
    Emit(event);
  }
}

void BuiltInAdProvider::SetSkippable(bool skippable) {
  if (destroyed_ || !active_ad_ || skippable_ == skippable) {
    return;
  }
  if (skippable &&
      (!active_ad_->skippable || !active_ad_->skip_offset.is_finite() ||
       active_ad_->skip_offset < penumbra::TimeDelta::Zero() ||
       elapsed_ < active_ad_->skip_offset)) {
    return;
  }
  skippable_ = skippable;
  AdProviderEvent event = Event(AdProviderEvent::Type::kAdSkippableStateChange);
  event.skippable = skippable_;
  Emit(event);
}

void BuiltInAdProvider::CompleteAd() {
  if (!destroyed_ && active_ad_) {
    const AdProviderEvent event = Event(AdProviderEvent::Type::kAdComplete);
    active_ad_.reset();
    ++ad_generation_;
    Emit(event);
  }
}

void BuiltInAdProvider::EndBreak() {
  if (!destroyed_ && active_break_) {
    const AdProviderEvent event = Event(AdProviderEvent::Type::kAdBreakEnd);
    active_break_ = false;
    active_ad_.reset();
    ++ad_generation_;
    Emit(event);
  }
}

void BuiltInAdProvider::ReportError(std::string provider_code) {
  if (!destroyed_) {
    AdProviderEvent event = Event(AdProviderEvent::Type::kAdError);
    event.provider_code = std::move(provider_code);
    const std::uint64_t generation = break_generation_;
    Emit(event);
    if (generation == break_generation_) {
      EndBreak();
    }
  }
}

const std::vector<AdBreak>& BuiltInAdProvider::Breaks() const {
  return breaks_;
}

void BuiltInAdProvider::Emit(const AdProviderEvent& event) const {
  const std::shared_ptr<AdProviderEventCallback> callback = event_callback_;
  if (callback) {
    (*callback)(event);
  }
}

AdProviderEvent BuiltInAdProvider::Event(AdProviderEvent::Type type) const {
  AdProviderEvent event;
  event.type = type;
  event.break_id = active_break_id_;
  if (active_ad_) {
    event.ad_id = active_ad_->id;
    event.creative_id = active_ad_->id;
    event.pod_position = active_pod_position_;
    event.pod_size = active_pod_size_;
    event.duration = active_ad_->duration;
    event.skip_offset = active_ad_->skip_offset;
    event.click_through_url = active_ad_->click_through_url;
  }
  return event;
}

}
