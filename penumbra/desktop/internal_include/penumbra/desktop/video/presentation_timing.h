#ifndef PENUMBRA_DESKTOP_VIDEO_PRESENTATION_TIMING_H_
#define PENUMBRA_DESKTOP_VIDEO_PRESENTATION_TIMING_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"

namespace penumbra::desktop {

enum class DisplayRateMatchStatus : uint8_t {
  kOff,
  kUnknownContentRate,
  kAlreadyMatched,
  kRequestPending,
  kUnsupported,
  kNoExactMultiple,
};

struct DisplayRateMatchPlan {
  DisplayRateMatchStatus status = DisplayRateMatchStatus::kUnknownContentRate;
  std::optional<Rational> requested_rate;
  std::string reason;
};

struct PlatformTimingState {
  bool available = false;
  std::string fallback_reason;
};

class RefreshIntervalEstimator {
 public:
  static constexpr size_t kWindow = 120;
  static constexpr size_t kMinimumSamples = 60;
  static constexpr int64_t kPauseNs = 100'000'000;

  RefreshIntervalEstimator() = default;
  ~RefreshIntervalEstimator() = default;
  RefreshIntervalEstimator(const RefreshIntervalEstimator&) = delete;
  RefreshIntervalEstimator& operator=(const RefreshIntervalEstimator&) = delete;

  void AddRefresh(int64_t target_present_ns);
  void Reset();
  [[nodiscard]] DisplayTiming Timing() const;

 private:
  mutable std::mutex mutex_;
  std::deque<int64_t> intervals_;
  std::optional<int64_t> last_ns_;
};

[[nodiscard]] Rational RefreshRateFromInterval(double interval_ns);

[[nodiscard]] DisplayRateMatchPlan PlanDisplayRateMatch(
    DisplayRateMatch mode, Rational content_rate, Rational current_rate,
    const std::vector<Rational>& available_rates, bool seamless_supported,
    bool mode_switch_supported);

[[nodiscard]] PlatformTimingState DescribePlatformTiming(
    bool offscreen, const std::string& platform, const std::string& driver);

}

#endif
