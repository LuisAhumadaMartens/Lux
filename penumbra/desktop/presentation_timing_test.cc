#include "penumbra/desktop/video/presentation_timing.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"

namespace penumbra::desktop {
namespace {

constexpr int64_t kSixtyHertzNs = 16'666'667;
constexpr int64_t kStart = 5'000'000'000;

void Feed(RefreshIntervalEstimator& estimator, int64_t start, int64_t interval,
          size_t intervals) {
  for (size_t index = 0; index <= intervals; ++index) {
    estimator.AddRefresh(start + (static_cast<int64_t>(index) * interval));
  }
}

TEST(RefreshIntervalEstimatorTest, ReportsNoTimingBeforeTwoRefreshes) {
  RefreshIntervalEstimator estimator;
  EXPECT_EQ(estimator.Timing(), DisplayTiming{});
  estimator.AddRefresh(kStart);
  EXPECT_EQ(estimator.Timing(), DisplayTiming{});
}

TEST(RefreshIntervalEstimatorTest, AShortRunIsMeasuredButNotStable) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs,
       RefreshIntervalEstimator::kMinimumSamples - 1);
  const DisplayTiming timing = estimator.Timing();
  EXPECT_EQ(timing.refresh_rate, Rational::Of(60, 1));
  EXPECT_FALSE(timing.stable);
}

TEST(RefreshIntervalEstimatorTest, ASteadyRunIsStable) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs,
       RefreshIntervalEstimator::kMinimumSamples);
  EXPECT_EQ(
      estimator.Timing(),
      (DisplayTiming{.refresh_rate = Rational::Of(60, 1), .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, MeasuresTheRealRateNotTheRoundedOne) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, 16'683'333, RefreshIntervalEstimator::kWindow);
  EXPECT_EQ(estimator.Timing(),
            (DisplayTiming{.refresh_rate = Rational::Of(60'000, 1001),
                           .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, AnUnusualRateIsKeptToTheMicrohertz) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, 16'680'000, RefreshIntervalEstimator::kWindow);
  const DisplayTiming timing = estimator.Timing();
  EXPECT_TRUE(timing.stable);
  EXPECT_NEAR(static_cast<double>(timing.refresh_rate.numerator()) /
                  static_cast<double>(timing.refresh_rate.denominator()),
              1e9 / 16'680'000.0, 1e-6);
}

TEST(RefreshIntervalEstimatorTest, SmallJitterAveragesOut) {
  RefreshIntervalEstimator estimator;
  int64_t time = kStart;
  estimator.AddRefresh(time);
  for (size_t index = 0; index < RefreshIntervalEstimator::kWindow; ++index) {
    time += kSixtyHertzNs + ((index % 2 == 0) ? 150'000 : -150'000);
    estimator.AddRefresh(time);
  }
  EXPECT_EQ(
      estimator.Timing(),
      (DisplayTiming{.refresh_rate = Rational::Of(60, 1), .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, ARareMissedRefreshKeepsTheRateStable) {
  RefreshIntervalEstimator estimator;
  int64_t time = kStart;
  estimator.AddRefresh(time);
  for (size_t index = 0; index < RefreshIntervalEstimator::kWindow; ++index) {
    time += (index % 30 == 29) ? 2 * kSixtyHertzNs : kSixtyHertzNs;
    estimator.AddRefresh(time);
  }
  EXPECT_EQ(
      estimator.Timing(),
      (DisplayTiming{.refresh_rate = Rational::Of(60, 1), .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, FrequentMissedRefreshesAreUnstable) {
  RefreshIntervalEstimator estimator;
  int64_t time = kStart;
  estimator.AddRefresh(time);
  for (size_t index = 0; index < RefreshIntervalEstimator::kWindow; ++index) {
    time += (index % 4 == 3) ? 2 * kSixtyHertzNs : kSixtyHertzNs;
    estimator.AddRefresh(time);
  }
  const DisplayTiming timing = estimator.Timing();
  EXPECT_EQ(timing.refresh_rate, Rational::Of(60, 1));
  EXPECT_FALSE(timing.stable);
}

TEST(RefreshIntervalEstimatorTest, APausedLinkResumesWithoutALongInterval) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs,
       RefreshIntervalEstimator::kMinimumSamples);
  const int64_t resumed = kStart + 10'000'000'000;
  Feed(estimator, resumed, kSixtyHertzNs, 10);
  EXPECT_EQ(
      estimator.Timing(),
      (DisplayTiming{.refresh_rate = Rational::Of(60, 1), .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, RepeatedOrEarlierTimesAreIgnored) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs,
       RefreshIntervalEstimator::kMinimumSamples);
  estimator.AddRefresh(kStart);
  estimator.AddRefresh(kStart);
  EXPECT_TRUE(estimator.Timing().stable);
}

TEST(RefreshIntervalEstimatorTest, ARateChangeSettlesOnTheNewRate) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs, RefreshIntervalEstimator::kWindow);
  const int64_t switched =
      kStart +
      (static_cast<int64_t>(RefreshIntervalEstimator::kWindow) * kSixtyHertzNs);
  Feed(estimator, switched, 20'833'333, 30);
  EXPECT_FALSE(estimator.Timing().stable);
  Feed(estimator, switched + (int64_t{30} * 20'833'333), 20'833'333,
       RefreshIntervalEstimator::kWindow);
  EXPECT_EQ(
      estimator.Timing(),
      (DisplayTiming{.refresh_rate = Rational::Of(48, 1), .stable = true}));
}

TEST(RefreshIntervalEstimatorTest, ResetForgetsTheMeasurement) {
  RefreshIntervalEstimator estimator;
  Feed(estimator, kStart, kSixtyHertzNs,
       RefreshIntervalEstimator::kMinimumSamples);
  estimator.Reset();
  EXPECT_EQ(estimator.Timing(), DisplayTiming{});
  estimator.AddRefresh(kStart + 20'000'000'000);
  EXPECT_EQ(estimator.Timing(), DisplayTiming{});
}

TEST(RefreshRateFromIntervalTest, RejectsAnIntervalThatIsNotPositive) {
  EXPECT_EQ(RefreshRateFromInterval(0.0), Rational{});
  EXPECT_EQ(RefreshRateFromInterval(-1.0), Rational{});
}

TEST(RefreshRateFromIntervalTest, RoundsOnlyWithinOneHundredPartsPerMillion) {
  EXPECT_EQ(RefreshRateFromInterval(1e9 / 120.0), Rational::Of(120, 1));
  EXPECT_EQ(RefreshRateFromInterval(1e9 / 119.995), Rational::Of(120, 1));
  EXPECT_EQ(RefreshRateFromInterval(1e9 * 1001 / 120'000.0),
            Rational::Of(120'000, 1001));
  EXPECT_EQ(RefreshRateFromInterval(1e9 * 1001 / 24'000.0),
            Rational::Of(24'000, 1001));
  EXPECT_EQ(RefreshRateFromInterval(1e9 / 59.95), Rational::Of(5995, 100));
}

TEST(PresentationTimingTest, DisablesRateMatchingExplicitly) {
  const DisplayRateMatchPlan plan =
      PlanDisplayRateMatch(DisplayRateMatch::kOff, Rational::Of(24, 1),
                           Rational::Of(60, 1), {}, false, false);

  EXPECT_EQ(plan.status, DisplayRateMatchStatus::kOff);
  EXPECT_FALSE(plan.requested_rate.has_value());
  EXPECT_FALSE(plan.reason.empty());
}

TEST(PresentationTimingTest, RecognisesAnExistingExactCadence) {
  const DisplayRateMatchPlan plan =
      PlanDisplayRateMatch(DisplayRateMatch::kSeamless, Rational::Of(24, 1),
                           Rational::Of(120, 1), {}, false, false);

  EXPECT_EQ(plan.status, DisplayRateMatchStatus::kAlreadyMatched);
  EXPECT_EQ(plan.requested_rate, Rational::Of(120, 1));
}

TEST(PresentationTimingTest, RequestsTheFirstSeamlessExactMultiple) {
  const DisplayRateMatchPlan plan = PlanDisplayRateMatch(
      DisplayRateMatch::kSeamless, Rational::Of(24, 1), Rational::Of(60, 1),
      {Rational::Of(48, 1), Rational::Of(72, 1), Rational::Of(120, 1)}, true,
      false);

  EXPECT_EQ(plan.status, DisplayRateMatchStatus::kRequestPending);
  EXPECT_EQ(plan.requested_rate, Rational::Of(48, 1));
}

TEST(PresentationTimingTest, AllowsModeSwitchingOnlyForAlways) {
  const std::vector<Rational> rates = {Rational::Of(50, 1)};
  const DisplayRateMatchPlan seamless =
      PlanDisplayRateMatch(DisplayRateMatch::kSeamless, Rational::Of(25, 1),
                           Rational::Of(60, 1), rates, false, true);
  const DisplayRateMatchPlan always =
      PlanDisplayRateMatch(DisplayRateMatch::kAlways, Rational::Of(25, 1),
                           Rational::Of(60, 1), rates, false, true);

  EXPECT_EQ(seamless.status, DisplayRateMatchStatus::kUnsupported);
  EXPECT_EQ(always.status, DisplayRateMatchStatus::kRequestPending);
  EXPECT_EQ(always.requested_rate, Rational::Of(50, 1));
}

TEST(PresentationTimingTest, PreservesFractionalFrameRateCadence) {
  const DisplayRateMatchPlan plan = PlanDisplayRateMatch(
      DisplayRateMatch::kSeamless, Rational::Of(24000, 1001),
      Rational::Of(60, 1), {Rational::Of(120000, 1001)}, true, false);

  EXPECT_EQ(plan.status, DisplayRateMatchStatus::kRequestPending);
  EXPECT_EQ(plan.requested_rate, Rational::Of(120000, 1001));
}

TEST(PresentationTimingTest, ReportsPlatformSpecificFallbacks) {
  const PlatformTimingState mac =
      DescribePlatformTiming(false, "macOS", "cocoa");
  const PlatformTimingState wayland =
      DescribePlatformTiming(false, "Linux", "wayland");
  const PlatformTimingState x11 = DescribePlatformTiming(false, "Linux", "x11");
  const PlatformTimingState offscreen =
      DescribePlatformTiming(true, "macOS", "cocoa");

  EXPECT_FALSE(mac.available);
  EXPECT_NE(mac.fallback_reason.find("CAMetalDisplayLink"), std::string::npos);
  EXPECT_NE(wayland.fallback_reason.find("presentation-time"),
            std::string::npos);
  EXPECT_NE(x11.fallback_reason.find("Present"), std::string::npos);
  EXPECT_NE(offscreen.fallback_reason.find("Offscreen"), std::string::npos);
}

}
}
