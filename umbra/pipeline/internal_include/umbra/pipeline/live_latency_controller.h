#ifndef UMBRA_PIPELINE_LIVE_LATENCY_CONTROLLER_H_
#define UMBRA_PIPELINE_LIVE_LATENCY_CONTROLLER_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "absl/status/statusor.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/store.h"

namespace umbra::pipeline {

struct LiveLatencyConfig {
  std::int64_t target_latency_ms = 3500;
  std::int64_t min_latency_ms = 2000;
  std::int64_t max_latency_ms = 10000;
  double min_rate = 0.97;
  double max_rate = 1.03;
  bool catchup_enabled = true;
  bool rate_supported = true;
  double rate_step = 0.0;
  std::int64_t enter_tolerance_ms = 300;
  std::int64_t exit_tolerance_ms = 100;
  double rate_per_second_of_error = 0.05;
  std::int64_t low_buffer_ms = 500;
  std::int64_t low_buffer_resume_ms = 1000;
  std::int64_t rebuffer_growth_ms = 500;
  std::int64_t seek_cooldown_ms = 5000;
};

struct LiveManifestSignals {
  std::optional<std::int64_t> target_latency_ms;
  std::optional<std::int64_t> min_latency_ms;
  std::optional<std::int64_t> max_latency_ms;
  std::optional<double> min_rate;
  std::optional<double> max_rate;
  std::optional<std::int64_t> target_segment_duration_ms;
};

LiveManifestSignals ReadLiveManifestSignals(
    const manifest::LiveInfo& live, bool low_latency,
    bool use_service_description = true);

LiveManifestSignals ReadLiveManifestSignals(
    const manifest::LiveInfo& live, bool low_latency,
    const settings::Snapshot& load_settings);

absl::StatusOr<LiveLatencyConfig> ResolveLiveLatencyConfig(
    const settings::Snapshot& load_settings,
    const LiveManifestSignals& manifest);

bool ValidateLiveLatencyConfig(const LiveLatencyConfig& config);

struct LiveLatencySample {
  std::int64_t now_ms = 0;
  std::int64_t latency_ms = 0;
  std::int64_t buffer_ms = 0;
};

enum class LiveLatencyAction { kHold, kSetRate, kSeekToLive };

enum class LiveLatencyReason {
  kWithinTolerance,
  kCatchUp,
  kDrifting,
  kLowBuffer,
  kBelowMinimum,
  kExceededMaximum,
  kRateUnsupported,
  kCatchupDisabled,
};

struct LiveLatencyDecision {
  LiveLatencyAction action = LiveLatencyAction::kHold;
  LiveLatencyReason reason = LiveLatencyReason::kWithinTolerance;
  double rate = 1.0;
  std::int64_t seek_latency_ms = 0;
};

class LiveLatencyController {
 public:
  explicit LiveLatencyController(LiveLatencyConfig config);

  [[nodiscard]] LiveLatencyDecision Update(const LiveLatencySample& sample);
  void OnRebuffer();
  void OnSeek();

  [[nodiscard]] std::int64_t TargetLatencyMs() const { return target_ms_; }
  [[nodiscard]] double CurrentRate() const { return rate_; }
  [[nodiscard]] const LiveLatencyConfig& Config() const { return config_; }

 private:
  [[nodiscard]] double Quantise(double rate) const;
  [[nodiscard]] LiveLatencyDecision Settle(double desired,
                                           LiveLatencyReason reason);

  LiveLatencyConfig config_;
  std::int64_t target_ms_ = 0;
  double rate_ = 1.0;
  bool correcting_ = false;
  bool low_buffer_ = false;
  std::optional<std::int64_t> last_seek_ms_;
};

std::string_view ToString(LiveLatencyAction action);
std::string_view ToString(LiveLatencyReason reason);

}

#endif
