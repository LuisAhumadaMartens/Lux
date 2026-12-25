#include "lux/desktop_ui/desktop_ad_session.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/beacon_dispatcher.h"
#include "umbra/ads/click_through.h"
#include "umbra/ads/media_file_selector.h"
#include "umbra/ads/provider.h"
#include "umbra/ads/vast_parser.h"
#include "umbra/ads/vmap_parser.h"
#include "umbra/observability/log.h"
#include "umbra/player/linear_ad_playback.h"
#include "umbra/player/player.h"
#include "umbra/player/settings_access.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"

namespace lux::desktop_ui {
namespace ads = umbra::ads;
namespace media = umbra::player::internal;
namespace settings = umbra::settings;

namespace {

using Event = ads::AdProviderEvent::Type;

ads::AdManagerOptions ManagerOptions(umbra::player::Player& player) {
  ads::AdManagerOptions options;
  options.on_break_progress = [&player](const ads::AdBreak&,
                                        penumbra::TimeDelta elapsed) {
    media::SetLinearAdBreakElapsed(player, elapsed);
  };
  return options;
}

ads::PreferredDelivery Delivery(settings::AdsMediaPreferredDelivery value) {
  switch (value) {
    case settings::AdsMediaPreferredDelivery::kProgressive:
      return ads::PreferredDelivery::kProgressive;
    case settings::AdsMediaPreferredDelivery::kStreaming:
      return ads::PreferredDelivery::kStreaming;
    case settings::AdsMediaPreferredDelivery::kAny:
      return ads::PreferredDelivery::kAny;
  }
  return ads::PreferredDelivery::kAny;
}

}

std::shared_ptr<ads::BeaconDispatcher> CreateDesktopAdBeacons(
    umbra::player::Player& player, penumbra::Port& port) {
  const auto transport = port.GetHttpTransport();
  if (!transport.ok()) {
    return {};
  }
  const auto settings = media::SettingsAccess::Snapshot(player.settings());
  return std::make_shared<ads::BeaconDispatcher>(
      *transport, media::LinearAdTaskRunner(player),
      absl::Milliseconds(settings.Get(settings::kAdsBeaconTimeoutMs)), nullptr);
}

DesktopAdSession::DesktopAdSession(
    umbra::player::Player& player, penumbra::Port& port,
    umbra::ui::UiDriver& driver, int width, int height,
    std::shared_ptr<ads::BeaconDispatcher> beacons,
    std::function<void(const std::string&)> open_click_through)
    : player_(player),
      port_(port),
      driver_(driver),
      player_lifetime_(media::LinearAdPlayerLifetime(player)),
      beacons_(std::move(beacons)),
      provider_({}),
      bridge_(provider_,
              [&driver](umbra::ui::EngineEvent event) {
                driver.Dispatch(std::move(event));
              },
              {.pause_on_click = true,
               .open_click_through = std::move(open_click_through),
               .on_refused = {}}),
      manager_(ManagerOptions(player), *this, *this,
               [this](const ads::AdErrorEvent& event) {
                 error_ = event.stage == ads::ProviderStage::kTimeout
                              ? "402"
                              : event.provider_code;
                 provider_.ReportError(error_);
               }) {
  const auto snapshot = media::SettingsAccess::Snapshot(player.settings());
  selection_.preferred_delivery =
      Delivery(snapshot.Get(settings::kAdsMediaPreferredDelivery));
  selection_.max_bitrate_bps = static_cast<std::uint64_t>(snapshot.Get(
                                   settings::kAdsMediaMaxBitrateKbps)) *
                               1000;
  Resize(width, height);
  provider_.SetEventCallback(
      [this](const ads::AdProviderEvent& event) { OnProviderEvent(event); });
}

void DesktopAdSession::Resize(int width, int height) {
  selection_.viewport_width = width;
  selection_.viewport_height = height;
  macros_.player_width = std::to_string(width);
  macros_.player_height = std::to_string(height);
}

DesktopAdSession::~DesktopAdSession() {
  if (owns_playback_ && !player_lifetime_.expired()) {
    media::EndLinearAd(player_);
  }
}

bool DesktopAdSession::Play(std::string_view response,
                            std::function<void(std::string_view)> on_error) {
  const auto snapshot = media::SettingsAccess::Snapshot(player_.settings());
  if (!snapshot.Get(settings::kAdsEnabled)) {
    return false;
  }
  ads::VastParserOptions limits;
  limits.max_response_bytes = static_cast<std::size_t>(
      snapshot.Get(settings::kAdsVastMaxResponseBytes));
  auto parsed = ads::ParseVast(response, limits);
  if (!parsed.ok() ||
      std::ranges::any_of(parsed->ads, &ads::VastAd::is_wrapper)) {
    return false;
  }
  document_ = std::move(*parsed);
  auto entry = ads::MakeVastPreroll(document_, response);
  if (entry.pod.ads.empty()) {
    return false;
  }
  for (auto& ad : document_.ads) {
    for (auto& creative : ad.creatives) {
      std::erase_if(creative.media_files, [](const ads::VastMediaFile& file) {
        return !ads::IsOpenableClickThrough(file.url);
      });
      creatives_.push_back({.ad = &ad, .creative = &creative});
    }
  }
  if (!manager_.SetBreaks({std::move(entry)}, penumbra::TimeDelta::Zero()).ok) {
    return false;
  }
  on_error_ = std::move(on_error);
  manager_.StartContent(
      penumbra::MediaTime::FromMicroseconds(driver_.NowMicros()));
  DeliverError();
  return true;
}

bool DesktopAdSession::Done() const { return !manager_.InAdBreak(); }

void DesktopAdSession::Tick() {
  if (!Done()) {
    manager_.Tick(penumbra::MediaTime::FromMicroseconds(driver_.NowMicros()));
    DeliverError();
  }
}

void DesktopAdSession::DeliverError() {
  if (!error_.empty()) {
    auto code = std::exchange(error_, {});
    LUX_LOG(kAds, kWarning)
        << "Desktop linear ad failed with VAST code " << code;
    if (on_error_) {
      on_error_(code);
    }
  }
}

bool DesktopAdSession::OnHostEffect(const umbra::ui::Effect& effect) {
  const auto playback = Playback();
  return playback && !playback->complete && playback->vast_error == 0 &&
         bridge_.OnHostEffect(effect);
}

void DesktopAdSession::Resume() {
  const auto playback = Playback();
  if (playback && playback->paused) {
    static_cast<void>(provider_.ResumeAd());
  }
}

std::optional<media::LinearAdPlayback> DesktopAdSession::Playback() const {
  return owns_playback_ && !player_lifetime_.expired()
             ? media::PollLinearAd(player_)
             : std::nullopt;
}

ads::ProviderResult DesktopAdSession::Prepare(const ads::AdBreak& entry) {
  if (entry.pod.ads.size() != creatives_.size()) {
    return {
        .ok = false, .provider_code = "403", .message = "incomplete VAST pod"};
  }
  return {};
}

ads::ProviderResult DesktopAdSession::Start(const ads::Ad& ad) {
  static_cast<void>(ad);
  return {
      .ok = false, .provider_code = "403", .message = "missing schedule entry"};
}

ads::ProviderResult DesktopAdSession::StartScheduledAd(
    const ads::AdBreak& entry, std::size_t index) {
  active_ = creatives_.at(index);
  skipped_ = false;
  start_tracked_ = false;
  resumed_ = false;
  provider_paused_ = false;
  last_position_ = penumbra::TimeDelta::Unknown();
  macros_.asset_uri.clear();
  macros_.ad_playhead = penumbra::TimeDelta::Zero();
  tracking_.emplace([this](std::string url) {
    if (beacons_ && ads::IsOpenableClickThrough(url)) {
      beacons_->Dispatch(std::move(url));
    }
  });
  selection_.estimated_bandwidth_bps =
      media::LinearAdBandwidthEstimate(player_);
  const auto selected =
      ads::SelectMediaFile(*active_->creative, selection_, port_);
  if (!selected.index) {
    return {.ok = false,
            .provider_code = "403",
            .message = "no supported VAST media file"};
  }
  const auto& file = active_->creative->media_files[*selected.index];
  macros_.asset_uri = file.url;
  if (!media::StartLinearAd(player_, file.url, entry.id)) {
    return {.ok = false,
            .provider_code = "405",
            .message = "cannot hand the decoder to the ad"};
  }
  owns_playback_ = true;
  return provider_.StartScheduledAd(entry, index);
}

ads::ProviderProgress DesktopAdSession::Advance(penumbra::MediaTime now) {
  return PollMedia(now).progress;
}

std::optional<ads::ProviderMediaProgress> DesktopAdSession::AdvanceMedia(
    penumbra::MediaTime now) {
  return PollMedia(now);
}

ads::ProviderMediaProgress DesktopAdSession::PollMedia(
    penumbra::MediaTime now) {
  static_cast<void>(now);
  ads::ProviderMediaProgress media;
  auto& progress = media.progress;
  const auto sample = Playback();
  if (!sample || sample->vast_error != 0) {
    progress.ok = false;
    progress.provider_code =
        sample ? std::to_string(sample->vast_error) : "405";
    progress.message = "ad media playback failed";
    return media;
  }
  media.media_time = sample->position;
  if (skipped_) {
    progress.complete = true;
    return media;
  }
  if (!sample->complete && sample->paused != provider_paused_) {
    static_cast<void>(sample->paused ? provider_.PauseAd()
                                     : provider_.ResumeAd());
  }
  media.paused = sample->paused;
  media.resumed = std::exchange(resumed_, false);
  if (sample->position.is_finite() && sample->position != last_position_) {
    last_position_ = sample->position;
    macros_.ad_playhead = sample->position;
    provider_.ReportProgress(sample->position);
  }
  if (sample->complete) {
    provider_.CompleteAd();
    progress.complete = true;
  }
  return media;
}

void DesktopAdSession::Track(const ads::AdProviderEvent& event) {
  if (!tracking_ || !active_ || event.type == Event::kAdStart) {
    return;
  }
  const auto snapshot = media::SettingsAccess::Snapshot(player_.settings());
  macros_.gdpr_consent = snapshot.Get(settings::kAdsConsentTcfString);
  macros_.limit_ad_tracking =
      snapshot.Get(settings::kAdsTrackingLimitAdTracking) ? "1" : "0";
  macros_.app_bundle = snapshot.Get(settings::kAdsTrackingAppBundle);
  if (event.type == Event::kAdProgress && !start_tracked_) {
    if (event.current_time <= penumbra::TimeDelta::Zero()) {
      return;
    }
    auto start = event;
    start.type = Event::kAdStart;
    tracking_->HandleEvent(start, *active_->ad, *active_->creative, macros_);
    start_tracked_ = true;
  }
  tracking_->HandleEvent(event, *active_->ad, *active_->creative, macros_);
}

void DesktopAdSession::OnProviderEvent(const ads::AdProviderEvent& event) {
  Track(event);
  if (event.type == Event::kAdClick) {
    bridge_.SetPauseOnClick(media::SettingsAccess::Snapshot(player_.settings())
                                .Get(settings::kAdsClickThroughPauseOnClick));
  } else if (event.type == Event::kAdSkip) {
    skipped_ = true;
  } else if (event.type == Event::kAdPause || event.type == Event::kAdResume) {
    resumed_ = event.type == Event::kAdResume;
    provider_paused_ = !resumed_;
    media::SetLinearAdPaused(player_, provider_paused_);
  }
  bridge_.OnProviderEvent(event);
  if (event.type == Event::kAdProgress) {
    driver_.RefreshPicture();
  }
}

ads::ContentSnapshot DesktopAdSession::Snapshot() const {
  return {.position = penumbra::MediaTime::FromMicroseconds(
              umbra::player_ui::SecondsToMicros(player_.current_time())),
          .selected_tracks = {}};
}

void DesktopAdSession::PauseContent() {
  macros_.media_playhead = Snapshot().position - penumbra::MediaTime::Zero();
}

void DesktopAdSession::ResumeContent(const ads::ContentSnapshot& snapshot) {
  static_cast<void>(snapshot);
  provider_.EndBreak();
  bridge_.LeaveAdMode();
  if (owns_playback_) {
    owns_playback_ = false;
    media::EndLinearAd(player_);
  }
}

void DesktopAdSession::BeginContent() {}
void DesktopAdSession::SeekContent(penumbra::MediaTime position) {
  static_cast<void>(position);
}
void DesktopAdSession::DispatchEnded() {}

}
