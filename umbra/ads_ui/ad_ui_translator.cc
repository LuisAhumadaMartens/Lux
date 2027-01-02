#include "umbra/ads_ui/ad_ui_translator.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"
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

std::optional<ui::Micros> DurationOf(penumbra::TimeDelta duration) {
  if (!duration.is_finite() || duration <= penumbra::TimeDelta::Zero()) {
    return std::nullopt;
  }
  return duration.InMicroseconds();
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

AdUiTranslator::AdUiTranslator(DispatchUi dispatch_ui)
    : dispatch_ui_(std::move(dispatch_ui)) {}

void AdUiTranslator::Translate(const ads::AdProviderEvent& event,
                               const ads::ProviderCapabilities& capabilities,
                               bool offers_click_through) {
  using Type = ads::AdProviderEvent::Type;
  switch (event.type) {
    case Type::kAdBreakStart:
      EnterAd(event, capabilities, false, offers_click_through);
      break;
    case Type::kAdStart:
      EnterAd(event, capabilities, true, offers_click_through);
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
    case Type::kAdBreakEnd:
    case Type::kAllAdsCompleted:
      LeaveAdMode();
      break;
    case Type::kAdsLoaded:
    case Type::kAdQuartile:
    case Type::kAdClick:
    case Type::kAdSkip:
    case Type::kAdComplete:
    case Type::kAdError:
    case Type::kAdMute:
    case Type::kAdUnmute:
      break;
  }
}

void AdUiTranslator::LeaveAdMode() {
  if (!in_ad_mode_) {
    return;
  }
  in_ad_mode_ = false;
  awaiting_first_progress_ = false;
  skip_available_ = false;
  countdown_seconds_ = 0;
  skip_offset_ = penumbra::TimeDelta::Unknown();
  duration_us_.reset();
  dispatch_ui_(ui::AdBreakEnded{});
}

void AdUiTranslator::EnterAd(const ads::AdProviderEvent& event,
                             const ads::ProviderCapabilities& capabilities,
                             bool started, bool offers_click_through) {
  in_ad_mode_ = true;
  awaiting_first_progress_ = true;
  skip_available_ = false;
  skip_offset_ = started ? event.skip_offset : penumbra::TimeDelta::Unknown();
  countdown_seconds_ = SecondsUntil(skip_offset_, penumbra::TimeDelta::Zero());
  dispatch_ui_(ui::AdBreakStarted{
      .owner = capabilities.renders_own_ui ? ui::AdInputOwner::kProvider
                                           : ui::AdInputOwner::kUi,
      .skippable = HasSkipOffset(skip_offset_),
      .provider_owns_skip = capabilities.owns_skip_control,
      .countdown_seconds = countdown_seconds_,
      .pod_index = PodIndex(event),
      .pod_size = Saturate(event.pod_size),
      .click_through =
          started && !capabilities.renders_own_ui && offers_click_through});
  duration_us_ = started ? DurationOf(event.duration) : std::nullopt;
  if (duration_us_) {
    dispatch_ui_(
        ui::AdProgressChanged{.position_us = 0, .duration_us = duration_us_});
  }
}

void AdUiTranslator::OnProgress(const ads::AdProviderEvent& event) {
  if (!in_ad_mode_) {
    return;
  }
  if (awaiting_first_progress_) {
    awaiting_first_progress_ = false;
    dispatch_ui_(ui::AdPlaybackStarted{});
  }
  if (const std::optional<ui::Micros> duration = DurationOf(event.duration)) {
    duration_us_ = duration;
  }
  if (event.current_time.is_finite() &&
      event.current_time >= penumbra::TimeDelta::Zero()) {
    dispatch_ui_(ui::AdProgressChanged{
        .position_us = event.current_time.InMicroseconds(),
        .duration_us = duration_us_});
  }
  const std::int64_t remaining = SecondsUntil(skip_offset_, event.current_time);
  if (remaining != countdown_seconds_) {
    countdown_seconds_ = remaining;
    dispatch_ui_(ui::AdCountdownChanged{.remaining_seconds = remaining});
  }
}

}
