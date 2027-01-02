#include "penumbra/desktop/video/presentation_timing.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"

namespace penumbra::desktop {
namespace {

constexpr double kNanosecondsPerSecond = 1e9;
constexpr double kConsistentFraction = 0.02;
constexpr double kSnapTolerance = 1e-4;
constexpr int64_t kMicrohertzPerHertz = 1'000'000;
constexpr int64_t kNtscNumerator = 1000;
constexpr int64_t kNtscDenominator = 1001;

bool IsExactMultiple(Rational display_rate, Rational content_rate) {
  if (!display_rate.is_positive() || !content_rate.is_positive()) {
    return false;
  }
  const int64_t display_numerator = display_rate.numerator();
  const int64_t content_denominator = content_rate.denominator();
  int64_t display_denominator = display_rate.denominator();
  int64_t content_numerator = content_rate.numerator();
  const int64_t first = std::gcd(display_numerator, content_numerator);
  content_numerator /= first;
  const int64_t second = std::gcd(content_denominator, display_denominator);
  display_denominator /= second;
  return content_numerator == 1 && display_denominator == 1;
}

}

Rational RefreshRateFromInterval(double interval_ns) {
  if (!std::isfinite(interval_ns) || interval_ns <= 0.0) {
    return Rational{};
  }
  const double hertz = kNanosecondsPerSecond / interval_ns;
  const double whole = std::round(hertz);
  if (whole >= 1.0 && std::abs(hertz - whole) <= whole * kSnapTolerance) {
    return Rational::Create(static_cast<int64_t>(whole), 1)
        .value_or(Rational{});
  }
  const double ntsc = std::round(hertz * kNtscDenominator / kNtscNumerator);
  const double ntsc_hertz = ntsc * kNtscNumerator / kNtscDenominator;
  if (ntsc >= 1.0 && std::abs(hertz - ntsc_hertz) <= hertz * kSnapTolerance) {
    return Rational::Create(static_cast<int64_t>(ntsc) * kNtscNumerator,
                            kNtscDenominator)
        .value_or(Rational{});
  }
  return Rational::Create(std::llround(hertz * kMicrohertzPerHertz),
                          kMicrohertzPerHertz)
      .value_or(Rational{});
}

void RefreshIntervalEstimator::AddRefresh(int64_t target_present_ns) {
  const std::scoped_lock lock(mutex_);
  if (last_ns_.has_value()) {
    const int64_t gap = target_present_ns - *last_ns_;
    if (gap <= 0) {
      return;
    }
    if (gap <= kPauseNs) {
      intervals_.push_back(gap);
      if (intervals_.size() > kWindow) {
        intervals_.pop_front();
      }
    }
  }
  last_ns_ = target_present_ns;
}

void RefreshIntervalEstimator::Reset() {
  const std::scoped_lock lock(mutex_);
  intervals_.clear();
  last_ns_.reset();
}

DisplayTiming RefreshIntervalEstimator::Timing() const {
  std::vector<int64_t> intervals;
  {
    const std::scoped_lock lock(mutex_);
    intervals.assign(intervals_.begin(), intervals_.end());
  }
  if (intervals.empty()) {
    return DisplayTiming{};
  }
  const size_t total = intervals.size();
  std::vector<int64_t> sorted = intervals;
  const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(total / 2);
  std::ranges::nth_element(sorted, middle);
  const auto median = static_cast<double>(*middle);
  double sum = 0.0;
  size_t consistent = 0;
  for (const int64_t interval : intervals) {
    const auto value = static_cast<double>(interval);
    if (std::abs(value - median) <= median * kConsistentFraction) {
      sum += value;
      ++consistent;
    }
  }
  const double period = sum / static_cast<double>(consistent);
  const bool stable =
      consistent >= kMinimumSamples && consistent * 10 >= total * 9;
  return DisplayTiming{.refresh_rate = RefreshRateFromInterval(period),
                       .stable = stable};
}

DisplayRateMatchPlan PlanDisplayRateMatch(
    DisplayRateMatch mode, Rational content_rate, Rational current_rate,
    const std::vector<Rational>& available_rates, bool seamless_supported,
    bool mode_switch_supported) {
  if (mode == DisplayRateMatch::kOff) {
    return {.status = DisplayRateMatchStatus::kOff,
            .requested_rate = std::nullopt,
            .reason = "Display rate matching is disabled"};
  }
  if (!content_rate.is_positive()) {
    return {.status = DisplayRateMatchStatus::kUnknownContentRate,
            .requested_rate = std::nullopt,
            .reason = "The content frame rate is unknown"};
  }
  if (IsExactMultiple(current_rate, content_rate)) {
    return {.status = DisplayRateMatchStatus::kAlreadyMatched,
            .requested_rate = current_rate,
            .reason = {}};
  }
  const bool can_change_rate =
      seamless_supported ||
      (mode == DisplayRateMatch::kAlways && mode_switch_supported);
  if (!can_change_rate) {
    return {.status = DisplayRateMatchStatus::kUnsupported,
            .requested_rate = std::nullopt,
            .reason =
                "The platform cannot make the configured display-rate change"};
  }
  for (const Rational candidate : available_rates) {
    if (IsExactMultiple(candidate, content_rate)) {
      return {.status = DisplayRateMatchStatus::kRequestPending,
              .requested_rate = candidate,
              .reason = {}};
    }
  }
  return {.status = DisplayRateMatchStatus::kNoExactMultiple,
          .requested_rate = std::nullopt,
          .reason = "No available display rate is an exact content multiple"};
}

PlatformTimingState DescribePlatformTiming(bool offscreen,
                                           const std::string& platform,
                                           const std::string& driver) {
  if (offscreen) {
    return {.available = false,
            .fallback_reason =
                "Offscreen presentation has no display timing source"};
  }
  if (platform == "macOS") {
    return {.available = false,
            .fallback_reason =
                "SDL_GPU does not expose its CAMetalLayer or MTLDrawable for "
                "CAMetalDisplayLink deadlines and presented handlers"};
  }
  if (driver == "wayland") {
    return {.available = false,
            .fallback_reason =
                "SDL_GPU does not bind the Wayland presentation-time protocol "
                "for its swapchain surface"};
  }
  if (driver == "x11") {
    return {.available = false,
            .fallback_reason =
                "SDL_GPU does not expose X11 Present completion events for its "
                "swapchain window"};
  }
  return {.available = false,
          .fallback_reason =
              "No platform presentation-time source is available for this "
              "SDL video driver"};
}

}
