#include "umbra/pipeline/live_latency_controller.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/setting_value.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::pipeline {
namespace {

constexpr double kRateEpsilon = 1e-9;
constexpr double kMinimumPlayableRate = 0.25;
constexpr double kMaximumPlayableRate = 4.0;
constexpr std::int64_t kTargetDurationsAhead = 3;

std::optional<std::int64_t> PositiveMs(
    const std::optional<penumbra::TimeDelta>& delta) {
  if (!delta.has_value() || !delta->is_finite()) {
    return std::nullopt;
  }
  const std::int64_t millis = delta->InMicroseconds() / 1000;
  if (millis <= 0) {
    return std::nullopt;
  }
  return millis;
}

bool IsConfigured(const settings::Registry& registry,
                  const settings::Snapshot& load_settings,
                  settings::Key<absl::Duration> key) {
  const settings::Value defaults =
      settings::DefaultValue(registry.settings[key.Index()]);
  return load_settings.Get(key) !=
         settings::ValueTraits<absl::Duration>::FromValue(defaults);
}

}

LiveManifestSignals ReadLiveManifestSignals(const manifest::LiveInfo& live,
                                            bool low_latency,
                                            bool use_service_description) {
  LiveManifestSignals signals;
  if (use_service_description && live.service_description.has_value()) {
    const manifest::LiveServiceDescription& service = *live.service_description;
    signals.target_latency_ms = PositiveMs(service.latency_target);
    signals.min_latency_ms = PositiveMs(service.latency_min);
    signals.max_latency_ms = PositiveMs(service.latency_max);
    signals.min_rate = service.playback_rate_min;
    signals.max_rate = service.playback_rate_max;
  }
  if (!signals.target_latency_ms.has_value() && low_latency) {
    signals.target_latency_ms = PositiveMs(live.part_hold_back);
  }
  if (!signals.target_latency_ms.has_value()) {
    signals.target_latency_ms = PositiveMs(live.hold_back);
  }
  if (!signals.target_latency_ms.has_value()) {
    signals.target_latency_ms = PositiveMs(live.suggested_presentation_delay);
  }
  signals.target_segment_duration_ms = PositiveMs(live.target_segment_duration);
  return signals;
}

LiveManifestSignals ReadLiveManifestSignals(
    const manifest::LiveInfo& live, bool low_latency,
    const settings::Snapshot& load_settings) {
  return ReadLiveManifestSignals(
      live, low_latency,
      load_settings.Get(settings::kDashLlUseServiceDescription));
}

bool ValidateLiveLatencyConfig(const LiveLatencyConfig& config) {
  return config.min_latency_ms >= 0 &&
         config.min_latency_ms <= config.target_latency_ms &&
         config.target_latency_ms <= config.max_latency_ms &&
         config.min_rate >= kMinimumPlayableRate && config.min_rate <= 1.0 &&
         config.max_rate >= 1.0 && config.max_rate <= kMaximumPlayableRate &&
         std::isfinite(config.rate_step) && config.rate_step >= 0.0 &&
         config.exit_tolerance_ms >= 0 &&
         config.exit_tolerance_ms <= config.enter_tolerance_ms &&
         std::isfinite(config.rate_per_second_of_error) &&
         config.rate_per_second_of_error > 0.0 && config.low_buffer_ms >= 0 &&
         config.low_buffer_resume_ms >= config.low_buffer_ms &&
         config.rebuffer_growth_ms >= 0 && config.seek_cooldown_ms >= 0;
}

absl::StatusOr<LiveLatencyConfig> ResolveLiveLatencyConfig(
    const settings::Snapshot& load_settings,
    const LiveManifestSignals& manifest) {
  LiveLatencyConfig config;

  const settings::Registry registry = settings::GetRegistry();
  const bool target_explicit =
      IsConfigured(registry, load_settings, settings::kLiveTargetLatencyMs);
  const bool min_explicit =
      IsConfigured(registry, load_settings, settings::kLiveMinLatencyMs);
  const bool max_explicit =
      IsConfigured(registry, load_settings, settings::kLiveMaxLatencyMs);

  config.target_latency_ms = absl::ToInt64Milliseconds(
      load_settings.Get(settings::kLiveTargetLatencyMs));
  config.min_latency_ms =
      absl::ToInt64Milliseconds(load_settings.Get(settings::kLiveMinLatencyMs));
  config.max_latency_ms =
      absl::ToInt64Milliseconds(load_settings.Get(settings::kLiveMaxLatencyMs));

  if (!target_explicit) {
    if (manifest.target_latency_ms.has_value()) {
      config.target_latency_ms = *manifest.target_latency_ms;
    } else if (manifest.target_segment_duration_ms.has_value()) {
      config.target_latency_ms =
          *manifest.target_segment_duration_ms * kTargetDurationsAhead;
    }
  }
  if (!min_explicit && manifest.min_latency_ms.has_value()) {
    config.min_latency_ms = *manifest.min_latency_ms;
  }
  if (!max_explicit && manifest.max_latency_ms.has_value()) {
    config.max_latency_ms = *manifest.max_latency_ms;
  }

  if (!target_explicit) {
    if (min_explicit) {
      config.target_latency_ms =
          std::max(config.target_latency_ms, config.min_latency_ms);
    }
    if (max_explicit) {
      config.target_latency_ms =
          std::min(config.target_latency_ms, config.max_latency_ms);
    }
  }
  if (!min_explicit) {
    config.min_latency_ms =
        std::min(config.min_latency_ms, config.target_latency_ms);
  }
  if (!max_explicit) {
    config.max_latency_ms =
        std::max(config.max_latency_ms, config.target_latency_ms);
  }

  config.min_rate = static_cast<double>(load_settings.Get(
                        settings::kLiveCatchupMinRatePercent)) /
                    100.0;
  config.max_rate = static_cast<double>(load_settings.Get(
                        settings::kLiveCatchupMaxRatePercent)) /
                    100.0;
  if (manifest.min_rate.has_value()) {
    config.min_rate = std::max(config.min_rate, *manifest.min_rate);
  }
  if (manifest.max_rate.has_value()) {
    config.max_rate = std::min(config.max_rate, *manifest.max_rate);
  }
  config.min_rate = std::min(config.min_rate, 1.0);
  config.max_rate = std::max(config.max_rate, 1.0);

  if (!ValidateLiveLatencyConfig(config)) {
    return absl::InvalidArgumentError(
        "live latency settings must satisfy min <= target <= max");
  }
  return config;
}

LiveLatencyController::LiveLatencyController(LiveLatencyConfig config)
    : config_(config), target_ms_(config.target_latency_ms) {}

double LiveLatencyController::Quantise(double rate) const {
  const double clamped = std::clamp(rate, config_.min_rate, config_.max_rate);
  if (std::fabs(clamped - 1.0) < kRateEpsilon || config_.rate_step <= 0.0) {
    return clamped;
  }
  const double step = config_.rate_step;
  const double lowest = std::ceil((config_.min_rate - kRateEpsilon) / step);
  const double highest = std::floor((config_.max_rate + kRateEpsilon) / step);
  if (lowest > highest) {
    return 1.0;
  }
  const double multiple =
      std::clamp(std::round(clamped / step), lowest, highest) * step;
  const double stepped =
      std::clamp(multiple, config_.min_rate, config_.max_rate);
  return (stepped - 1.0) * (clamped - 1.0) > 0.0 ? stepped : 1.0;
}

LiveLatencyDecision LiveLatencyController::Settle(double desired,
                                                  LiveLatencyReason reason) {
  const double next = Quantise(desired);
  LiveLatencyDecision decision;
  decision.reason = reason;
  if (std::fabs(next - rate_) < kRateEpsilon) {
    decision.action = LiveLatencyAction::kHold;
    decision.rate = rate_;
    return decision;
  }
  rate_ = next;
  decision.action = LiveLatencyAction::kSetRate;
  decision.rate = next;
  return decision;
}

LiveLatencyDecision LiveLatencyController::Update(
    const LiveLatencySample& sample) {
  const bool can_seek =
      !last_seek_ms_.has_value() ||
      sample.now_ms - *last_seek_ms_ >= config_.seek_cooldown_ms;
  if (sample.latency_ms > config_.max_latency_ms && can_seek) {
    last_seek_ms_ = sample.now_ms;
    correcting_ = false;
    low_buffer_ = false;
    rate_ = 1.0;
    LiveLatencyDecision decision;
    decision.action = LiveLatencyAction::kSeekToLive;
    decision.reason = LiveLatencyReason::kExceededMaximum;
    decision.rate = 1.0;
    decision.seek_latency_ms = target_ms_;
    return decision;
  }

  if (!config_.rate_supported) {
    return Settle(1.0, LiveLatencyReason::kRateUnsupported);
  }
  if (!config_.catchup_enabled) {
    return Settle(1.0, LiveLatencyReason::kCatchupDisabled);
  }

  if (sample.buffer_ms < config_.low_buffer_ms) {
    low_buffer_ = true;
  } else if (sample.buffer_ms >= config_.low_buffer_resume_ms) {
    low_buffer_ = false;
  }
  if (low_buffer_) {
    return Settle(config_.min_rate, LiveLatencyReason::kLowBuffer);
  }
  if (sample.latency_ms < config_.min_latency_ms) {
    return Settle(config_.min_rate, LiveLatencyReason::kBelowMinimum);
  }

  const std::int64_t error_ms = sample.latency_ms - target_ms_;
  const std::int64_t magnitude = error_ms < 0 ? -error_ms : error_ms;
  if (!correcting_ && magnitude > config_.enter_tolerance_ms) {
    correcting_ = true;
  } else if (correcting_ && magnitude < config_.exit_tolerance_ms) {
    correcting_ = false;
  }
  if (!correcting_) {
    return Settle(1.0, LiveLatencyReason::kWithinTolerance);
  }
  const double error_seconds = static_cast<double>(error_ms) / 1000.0;
  const double desired =
      1.0 + (config_.rate_per_second_of_error * error_seconds);
  return Settle(desired, error_ms > 0 ? LiveLatencyReason::kCatchUp
                                      : LiveLatencyReason::kDrifting);
}

void LiveLatencyController::OnRebuffer() {
  target_ms_ =
      std::min(target_ms_ + config_.rebuffer_growth_ms, config_.max_latency_ms);
}

void LiveLatencyController::OnSeek() {
  correcting_ = false;
  low_buffer_ = false;
}

std::string_view ToString(LiveLatencyAction action) {
  switch (action) {
    case LiveLatencyAction::kHold:
      return "hold";
    case LiveLatencyAction::kSetRate:
      return "set_rate";
    case LiveLatencyAction::kSeekToLive:
      return "seek_to_live";
  }
  return "unknown";
}

std::string_view ToString(LiveLatencyReason reason) {
  switch (reason) {
    case LiveLatencyReason::kWithinTolerance:
      return "within_tolerance";
    case LiveLatencyReason::kCatchUp:
      return "catch_up";
    case LiveLatencyReason::kDrifting:
      return "drifting";
    case LiveLatencyReason::kLowBuffer:
      return "low_buffer";
    case LiveLatencyReason::kBelowMinimum:
      return "below_minimum";
    case LiveLatencyReason::kExceededMaximum:
      return "exceeded_maximum";
    case LiveLatencyReason::kRateUnsupported:
      return "rate_unsupported";
    case LiveLatencyReason::kCatchupDisabled:
      return "catchup_disabled";
  }
  return "unknown";
}

}
