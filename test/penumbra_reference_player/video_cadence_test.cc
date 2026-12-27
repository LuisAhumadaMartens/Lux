#include "penumbra/reference_player/video_cadence.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/reference_player/video_frame_selector.h"

namespace penumbra {
namespace {

struct CadenceCase {
  Rational content;
  Rational display;
  std::vector<uint32_t> pattern;
};

int64_t VsyncTime(Rational refresh, int64_t tick, int64_t offset_us = 0) {
  constexpr std::array<int64_t, 5> kJitterUs = {0, 12, -7, 4, -11};
  const int64_t nominal_us =
      tick * 1'000'000 * refresh.denominator() / refresh.numerator();
  return nominal_us + offset_us +
         kJitterUs.at(static_cast<size_t>(tick) % kJitterUs.size());
}

TEST(VideoCadenceEstimatorTest, DesktopRefreshMatrixRetainsCadenceUnderJitter) {
  const std::array kCases = {
      CadenceCase{.content = Rational::Of(25, 1),
                  .display = Rational::Of(50, 1),
                  .pattern = {2}},
      CadenceCase{.content = Rational::Of(50, 1),
                  .display = Rational::Of(50, 1),
                  .pattern = {1}},
      CadenceCase{.content = Rational::Of(30'000, 1001),
                  .display = Rational::Of(60'000, 1001),
                  .pattern = {2}},
      CadenceCase{.content = Rational::Of(60'000, 1001),
                  .display = Rational::Of(60'000, 1001),
                  .pattern = {1}},
      CadenceCase{.content = Rational::Of(24, 1),
                  .display = Rational::Of(60, 1),
                  .pattern = {2, 3}},
      CadenceCase{.content = Rational::Of(120, 1),
                  .display = Rational::Of(60, 1),
                  .pattern = {}},
      CadenceCase{.content = Rational::Of(24'000, 1001),
                  .display = Rational::Of(120, 1),
                  .pattern = {5}},
      CadenceCase{.content = Rational::Of(30, 1),
                  .display = Rational::Of(120, 1),
                  .pattern = {4}},
      CadenceCase{.content = Rational::Of(60, 1),
                  .display = Rational::Of(144, 1),
                  .pattern = {2, 3, 2, 3, 2}},
      CadenceCase{.content = Rational::Of(24, 1),
                  .display = Rational::Of(165, 1),
                  .pattern = {}},
      CadenceCase{.content = Rational::Of(30, 1),
                  .display = Rational::Of(165, 1),
                  .pattern = {5, 6}},
      CadenceCase{.content = Rational::Of(120, 1),
                  .display = Rational::Of(240, 1),
                  .pattern = {2}},
  };
  for (const CadenceCase& test : kCases) {
    SCOPED_TRACE(::testing::Message()
                 << test.content.numerator() << "/"
                 << test.content.denominator() << " fps at "
                 << test.display.numerator() << "/"
                 << test.display.denominator() << " Hz");
    VideoCadenceEstimator estimator;
    int64_t previous = 0;
    for (int64_t tick = 1;; ++tick) {
      const int64_t now = VsyncTime(test.display, tick);
      if (now > 4'000'000) {
        break;
      }
      const std::optional<Rational> measured =
          Rational::Create(1'000'000, now - previous);
      ASSERT_TRUE(measured.has_value());
      estimator.Observe(test.content, *measured, now);
      if (now >= 2'100'000) {
        ASSERT_EQ(estimator.Cadence(), test.pattern) << "vsync " << tick;
        ASSERT_EQ(estimator.Stable(), !test.pattern.empty())
            << "vsync " << tick;
      }
      previous = now;
    }
    EXPECT_EQ(estimator.CadenceBreaks(), 0U);
  }
}

TEST(VideoFrameSelectorTest, PreservesThreeTwoCadenceWithJitteredVsync) {
  constexpr int64_t kFrameCount = 96;
  constexpr int64_t kPhaseUs = 12'500;
  constexpr Rational kRefresh = Rational::Of(60, 1);
  VideoFrameSelector selector;
  int64_t next_frame = 0;
  std::array<DecodedVideoFrame, 1> frames;
  DecodedVideoFrame& frame = frames.front();
  for (int64_t tick = 0; tick < kFrameCount * 5 / 2; ++tick) {
    const int64_t frame_start_us = next_frame * 1'000'000 / 24;
    const int64_t next_start_us = (next_frame + 1) * 1'000'000 / 24;
    frame.presentation_time = MediaTime::FromMicroseconds(frame_start_us);
    frame.duration =
        TimeDelta::FromMicroseconds(next_start_us - frame_start_us);
    const VideoFrameSelection selection = selector.Select(
        frames,
        MediaTime::FromMicroseconds(VsyncTime(kRefresh, tick, kPhaseUs)));
    const int64_t cadence_phase = tick % 5;
    ASSERT_EQ(selection.frame_index.has_value(),
              cadence_phase == 0 || cadence_phase == 2)
        << "vsync " << tick;
    if (selection.frame_index.has_value()) {
      EXPECT_EQ(*selection.frame_index, 0U);
      ++next_frame;
    }
  }
  EXPECT_EQ(next_frame, kFrameCount);
  EXPECT_EQ(selector.DroppedFrames(), 0U);
}

TEST(VideoCadenceEstimatorTest, FindsCommonExactCadences) {
  VideoCadenceEstimator estimator;
  estimator.Observe(Rational::Of(24, 1), Rational::Of(60, 1), 0);
  estimator.Observe(Rational::Of(24, 1), Rational::Of(60, 1), 2'000'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{2, 3}));
  estimator.Reset();
  estimator.Observe(Rational::Of(60, 1), Rational::Of(144, 1), 0);
  estimator.Observe(Rational::Of(60, 1), Rational::Of(144, 1), 2'000'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{2, 3, 2, 3, 2}));
  estimator.Reset();
  estimator.Observe(Rational::Of(24'000, 1001), Rational::Of(120, 1), 0);
  estimator.Observe(Rational::Of(24'000, 1001), Rational::Of(120, 1),
                    2'000'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{5}));
}

TEST(VideoCadenceEstimatorTest, RequiresStableCandidateBeforeSwitching) {
  VideoCadenceEstimator estimator;
  estimator.Observe(Rational::Of(24, 1), Rational::Of(60, 1), 0);
  EXPECT_TRUE(estimator.Cadence().empty());
  estimator.Observe(Rational::Of(24, 1), Rational::Of(60, 1), 1'999'999);
  EXPECT_TRUE(estimator.Cadence().empty());
  estimator.Observe(Rational::Of(24, 1), Rational::Of(60, 1), 2'000'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{2, 3}));
  EXPECT_TRUE(estimator.Stable());
  estimator.Observe(Rational::Of(30, 1), Rational::Of(60, 1), 2'100'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{2, 3}));
  estimator.Observe(Rational::Of(30, 1), Rational::Of(60, 1), 4'100'000);
  EXPECT_EQ(estimator.Cadence(), (std::vector<uint32_t>{2}));
  EXPECT_EQ(estimator.CadenceBreaks(), 1U);
}

TEST(VideoCadenceEstimatorTest, FasterContentHasNoOneFramePerRefreshCadence) {
  VideoCadenceEstimator estimator;
  estimator.Observe(Rational::Of(120, 1), Rational::Of(60, 1), 0);
  estimator.Observe(Rational::Of(120, 1), Rational::Of(60, 1), 2'000'000);
  EXPECT_TRUE(estimator.Cadence().empty());
  EXPECT_EQ(estimator.CadenceBreaks(), 0U);
}

}
}
