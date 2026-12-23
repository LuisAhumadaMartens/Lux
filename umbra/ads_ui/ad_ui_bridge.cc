#include "umbra/ads_ui/ad_ui_bridge.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/click_through.h"
#include "umbra/ads/provider.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace umbra::ads_ui {
namespace {

constexpr std::int64_t kMicrosPerSecond = 1'000'000;

bool HasSkipOffset(penumbra::TimeDelta skip_offset) {
  return skip_offset.is_finite() && skip_offset >= penumbra::TimeDelta::Zero();
}

std::int64_t SecondsUntil(penumbra::TimeDelta skip_offset,
                          penumbra::TimeDelta elapsed) {
  if (!HasSkipOffset(skip_offset)) {
    return 0;
  }
  const std::int64_t elapsed_us =
      elapsed.is_finite() && elapsed > penumbra::TimeDelta::Zero()
          ? elapsed.InMicroseconds()
          : 0;
  const std::int64_t offset_us = skip_offset.InMicroseconds();
  if (elapsed_us >= offset_us) {
    return 0;
  }
  const std::int64_t remaining_us = offset_us - elapsed_us;
  return (remaining_us / kMicrosPerSecond) +
         (remaining_us % kMicrosPerSecond == 0 ? 0 : 1);
}

std::uint32_t Saturate(std::size_t value) {
  return value > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(value);
}

std::uint32_t PodIndex(const ads::AdProviderEvent& event) {
  if (event.pod_size == 0) {
    return 0;
  }
  const std::uint32_t position = Saturate(event.pod_position);
  return position == UINT32_MAX ? position : position + 1;
}

}

AdUiBridge::AdUiBridge(ads::ProviderLifecycle& provider, DispatchUi dispatch_ui,
                       Options options)
    : provider_(provider),
      dispatch_ui_(std::move(dispatch_ui)),
      options_(std::move(options)),
      capabilities_(provider.Capabilities()) {}

void AdUiBridge::OnProviderEvent(const ads::AdProviderEvent& event) {
  using Type = ads::AdProviderEvent::Type;
  switch (event.type) {
    case Type::kAdBreakStart:
      EnterAd(event, false);
      break;
    case Type::kAdStart:
      EnterAd(event, true);
      break;
    case Type::kAdProgress:
      OnProgress(event);
      break;
    case Type::kAdSkippableStateChange:
      if (in_ad_mode_ && event.skippable && !skip_available_) {
        skip_available_ = true;
        dispatch_ui_(ui::AdSkipAvailable{});
      }
      break;
    case Type::kAdPause:
      if (in_ad_mode_) {
        awaiting_first_progress_ = false;
        dispatch_ui_(ui::AdPlaybackPaused{});
      }
      break;
    case Type::kAdResume:
      if (in_ad_mode_) {
        awaiting_first_progress_ = false;
        dispatch_ui_(ui::AdPlaybackResumed{});
      }
      break;
    case Type::kAdClick:
      OnClick(event);
      break;
    case Type::kAdBreakEnd:
    case Type::kAllAdsCompleted:
      LeaveAdMode();
      break;
    case Type::kAdsLoaded:
    case Type::kAdQuartile:
    case Type::kAdSkip:
    case Type::kAdComplete:
    case Type::kAdError:
    case Type::kAdMute:
    case Type::kAdUnmute:
      break;
  }
}

bool AdUiBridge::OnHostEffect(const ui::Effect& effect) {
  if (std::holds_alternative<ui::SkipAdRequested>(effect)) {
    ReportRefusal("skip", provider_.SkipAd());
    return true;
  }
  if (std::holds_alternative<ui::AdClickThroughRequested>(effect)) {
    ReportRefusal("click", provider_.ClickAd());
    return true;
  }
  if (std::holds_alternative<ui::AdPauseRequested>(effect)) {
    ReportRefusal("pause", provider_.PauseAd());
    return true;
  }
  if (std::holds_alternative<ui::AdResumeRequested>(effect)) {
    ReportRefusal("resume", provider_.ResumeAd());
    return true;
  }
  return false;
}

void AdUiBridge::LeaveAdMode() {
  if (!in_ad_mode_) {
    return;
  }
  in_ad_mode_ = false;
  awaiting_first_progress_ = false;
  skip_available_ = false;
  countdown_seconds_ = 0;
  skip_offset_ = penumbra::TimeDelta::Unknown();
  dispatch_ui_(ui::AdBreakEnded{});
}

void AdUiBridge::EnterAd(const ads::AdProviderEvent& event, bool started) {
  in_ad_mode_ = true;
  awaiting_first_progress_ = true;
  skip_available_ = false;
  skip_offset_ = started ? event.skip_offset : penumbra::TimeDelta::Unknown();
  countdown_seconds_ = SecondsUntil(skip_offset_, penumbra::TimeDelta::Zero());
  dispatch_ui_(ui::AdBreakStarted{
      .owner = capabilities_.renders_own_ui ? ui::AdInputOwner::kProvider
                                            : ui::AdInputOwner::kUi,
      .skippable = HasSkipOffset(skip_offset_),
      .provider_owns_skip = capabilities_.owns_skip_control,
      .countdown_seconds = countdown_seconds_,
      .pod_index = PodIndex(event),
      .pod_size = Saturate(event.pod_size),
      .click_through = started && OffersClickThrough(event.click_through_url)});
}

void AdUiBridge::OnProgress(const ads::AdProviderEvent& event) {
  if (!in_ad_mode_) {
    return;
  }
  if (awaiting_first_progress_) {
    awaiting_first_progress_ = false;
    dispatch_ui_(ui::AdPlaybackStarted{});
  }
  const std::int64_t remaining = SecondsUntil(skip_offset_, event.current_time);
  if (remaining != countdown_seconds_) {
    countdown_seconds_ = remaining;
    dispatch_ui_(ui::AdCountdownChanged{.remaining_seconds = remaining});
  }
}

void AdUiBridge::OnClick(const ads::AdProviderEvent& event) {
  if (!in_ad_mode_ || !OffersClickThrough(event.click_through_url)) {
    return;
  }
  options_.open_click_through(event.click_through_url);
  if (options_.pause_on_click) {
    ReportRefusal("pause", provider_.PauseAd());
  }
}

void AdUiBridge::ReportRefusal(std::string_view operation,
                               const ads::ProviderResult& result) const {
  if (!result.ok && options_.on_refused) {
    options_.on_refused(operation, result);
  }
}

bool AdUiBridge::OffersClickThrough(std::string_view url) const {
  return !capabilities_.renders_own_ui && options_.open_click_through &&
         ads::IsOpenableClickThrough(url);
}

}
