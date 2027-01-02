#include "penumbra/reference_player/media_clock.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"

namespace penumbra {
namespace {

TEST(MediaClockTest, AdvancesWithRateAndFreezesWhenPaused) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(3), 0);
  clock.SetRate(1.5, 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(2'000'000), MediaTime::FromSeconds(6));
  clock.SetPaused(true, 2'000'000);
  EXPECT_EQ(clock.Now(8'000'000), MediaTime::FromSeconds(6));
  clock.SetPaused(false, 8'000'000);
  EXPECT_EQ(clock.Now(10'000'000), MediaTime::FromSeconds(9));
}

TEST(MediaClockTest, PresentationEstimateLeavesThePublishedPositionAlone) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(0.5, 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.EstimateAt(80'000), MediaTime::FromMilliseconds(40));
  EXPECT_EQ(clock.Now(60'000), MediaTime::FromMilliseconds(30));
  EXPECT_EQ(clock.EstimateAt(40'000), MediaTime::FromMilliseconds(30));
}

TEST(MediaClockTest, AdvancesAtHalfAndDoublePlaybackRates) {
  for (const double rate : {0.5, 2.0}) {
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(rate, 0);
    clock.SetPaused(false, 0);
    EXPECT_EQ(clock.Now(4'000'000), MediaTime::FromSeconds(4.0 * rate));
  }
}

TEST(MediaClockTest, SaturatesAtFiniteMaximumWhenPositionAndElapsedOverflow) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kMax - 100), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(200), MediaTime::FromMicroseconds(kMax));
  EXPECT_EQ(clock.Now(201), MediaTime::FromMicroseconds(kMax));
}

TEST(MediaClockTest, LargeAdvanceFromNegativePositionDoesNotSaturateEarly) {
  constexpr int64_t kQuarterRange = int64_t{1} << 62;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(-kQuarterRange), 0);
  clock.SetRate(2.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(kQuarterRange),
            MediaTime::FromMicroseconds(kQuarterRange));
  EXPECT_EQ(clock.Now(kQuarterRange + (int64_t{1} << 50)),
            MediaTime::FromMicroseconds(kQuarterRange + (int64_t{1} << 51)));
  EXPECT_EQ(
      clock.Now(std::numeric_limits<int64_t>::max() - 1),
      MediaTime::FromMicroseconds(std::numeric_limits<int64_t>::max() - 1));
}

TEST(MediaClockTest, ElapsedTimeAcrossSignedRangePreservesHalfRate) {
  constexpr int64_t kStart = std::numeric_limits<int64_t>::min();
  constexpr int64_t kHalfRange = int64_t{1} << 62;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), kStart);
  clock.SetRate(0.5, kStart);
  clock.SetPaused(false, kStart);
  EXPECT_EQ(clock.Now(0), MediaTime::FromMicroseconds(kHalfRange));
  EXPECT_EQ(
      clock.Now(std::numeric_limits<int64_t>::max()),
      MediaTime::FromMicroseconds(std::numeric_limits<int64_t>::max() - 1));
}

TEST(MediaClockTest, ReanchoringAudioAcrossSignedRangePreservesElapsedTime) {
  constexpr int64_t kStart = std::numeric_limits<int64_t>::min();
  constexpr int64_t kHalfRange = int64_t{1} << 62;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), kStart);
  clock.SetRate(0.5, kStart);
  clock.SetPaused(false, kStart);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = kStart},
                    0);
  EXPECT_EQ(clock.Now(0), MediaTime::FromMicroseconds(kHalfRange));
  clock.SetRate(1.0, 0);
  EXPECT_EQ(clock.Now(1024), MediaTime::FromMicroseconds(kHalfRange + 1024));
}

TEST(MediaClockTest, OverflowingRateProductKeepsAnchorAndSaturates) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(std::numeric_limits<double>::max(), 0);
  clock.SetResampleRatio(2.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(0), MediaTime::FromSeconds(1));
  EXPECT_EQ(clock.Now(1), MediaTime::FromMicroseconds(
                              std::numeric_limits<int64_t>::max() - 1));
}

TEST(MediaClockTest, ExtremeForwardAudioDifferenceResynchronises) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kMin), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMax),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  EXPECT_EQ(clock.Now(0), MediaTime::FromMicroseconds(kMax));
}

TEST(MediaClockTest, ExtremeBackwardAudioDifferenceHoldsTheClock) {
  constexpr int64_t kPosition = int64_t{1} << 62;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kPosition), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMin),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  EXPECT_EQ(clock.Now(1000), MediaTime::FromMicroseconds(kPosition));
}

TEST(MediaClockTest, ExtremeInterpolatedAudioDifferenceDoesNotWrapCorrection) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kMax - 1000), 0);
  clock.SetRate(1.0, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMin),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(1000), MediaTime::FromMicroseconds(kMax - 2));
}

TEST(MediaClockTest, ExtremeRateKeepsAudioCorrectionFinite) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SetRate(std::numeric_limits<double>::max(), 0);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(0), MediaTime::Zero());
  EXPECT_EQ(clock.Now(1), MediaTime::FromMicroseconds(kMax));
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMax),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 1},
                    1);
  EXPECT_EQ(clock.Now(1), MediaTime::FromMicroseconds(kMax));
}

TEST(MediaClockTest, ExtremeAudioCompensationDoesNotWrap) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                     .output_latency = TimeDelta::FromMicroseconds(kMax),
                     .audio_offset = TimeDelta::FromMicroseconds(kMax),
                     .observed_at_us = 0},
                    0);
  EXPECT_EQ(clock.Now(0), MediaTime::Zero());
  EXPECT_EQ(clock.Now(1000), MediaTime::Zero());
}

TEST(MediaClockTest, ExtremeNegativeAudioCompensationSaturatesForward) {
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                     .output_latency = TimeDelta::FromMicroseconds(kMin),
                     .audio_offset = TimeDelta::FromMicroseconds(kMin),
                     .observed_at_us = 0},
                    0);
  EXPECT_EQ(clock.Now(0), MediaTime::FromMicroseconds(kMax));
}

TEST(MediaClockTest, ExtremeCompensationPreservesRepresentableAudiblePosition) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  for (const int64_t sample : {kMax, kMin}) {
    MediaClock clock;
    clock.Reset(MediaTime::FromMicroseconds(kMin), 0);
    clock.SetRate(1.0, 0);
    clock.SetPaused(false, 0);
    clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(sample),
                       .output_latency = TimeDelta::FromMicroseconds(sample),
                       .audio_offset = TimeDelta::FromMicroseconds(sample),
                       .observed_at_us = 0},
                      0);
    EXPECT_EQ(clock.Now(0), MediaTime::FromMicroseconds(-sample));
  }
}

TEST(MediaClockTest, SampleAgeCancelsAnOutOfRangeCompensatedPosition) {
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kMin), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMin),
                     .output_latency = TimeDelta::FromSeconds(1),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    1'000'000);
  EXPECT_EQ(clock.Now(1'001'000),
            MediaTime::FromMicroseconds(kMin + 1'000'000));
}

TEST(MediaClockTest, ExtremeLatencySlewCrossesZeroWithoutOverflow) {
  constexpr int64_t kCompensation = (int64_t{1} << 62) + 1024;
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio(
      {.media_time = MediaTime::FromMicroseconds(kCompensation),
       .output_latency = TimeDelta::FromMicroseconds(kCompensation),
       .audio_offset = TimeDelta::Zero(),
       .observed_at_us = 0},
      0);
  clock.SlewAudioLatency(TimeDelta::FromMicroseconds(-kCompensation),
                         TimeDelta::Zero(), 0, TimeDelta::FromMicroseconds(4));
  EXPECT_EQ(clock.Now(2), MediaTime::FromMicroseconds(kCompensation + 2));
  EXPECT_EQ(clock.Now(4), MediaTime::FromMicroseconds(
                              std::numeric_limits<int64_t>::max() - 1));
}

TEST(MediaClockTest, RetargetsExtremeSlewAfterAnUpdateWithoutWrapping) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  constexpr int64_t kElapsed = (int64_t{1} << 62) + 2;
  const auto target = TimeDelta::FromMicroseconds(kMax);
  const auto update =
      AudioClockUpdate{.media_time = MediaTime::Zero(),
                       .output_latency = TimeDelta::FromMicroseconds(kMin),
                       .audio_offset = TimeDelta::FromMicroseconds(kMin),
                       .observed_at_us = 0};
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.UpdateAudio(update, 0);
  clock.SlewAudioLatency(target, target, 0, target);
  clock.UpdateAudio(update, 0);
  clock.SlewAudioLatency(target, target, 0, target);
  clock.SetPaused(false, 0);
  EXPECT_EQ(clock.Now(kElapsed), MediaTime::Zero());
}

TEST(MediaClockTest, RetargetsSlewFromACompensationBelowTheSignedRange) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min() + 2;
  constexpr int64_t kHalfRange = kMax / 2;
  constexpr int64_t kQuarterRange = kMax / 4;
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(kMin), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(kMin),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  const auto latency = TimeDelta::FromMicroseconds(kMin);
  const auto duration = TimeDelta::FromMicroseconds(4);
  clock.SlewAudioLatency(latency, latency, 0, duration);
  EXPECT_EQ(clock.Now(3), MediaTime::FromMicroseconds(kHalfRange + 3));
  clock.SlewAudioLatency(latency, latency, 3, duration);
  EXPECT_EQ(clock.Now(3), MediaTime::FromMicroseconds(kHalfRange + 3));
  EXPECT_EQ(clock.Now(5),
            MediaTime::FromMicroseconds(kHalfRange + kQuarterRange + 5));
  EXPECT_EQ(clock.Now(7), MediaTime::FromMicroseconds(kMax));
}

TEST(MediaClockTest, LatencySlewCancelsAnOutOfRangeClockAdvance) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max() - 1;
  const auto start = MediaTime::FromMicroseconds(kMax - 100);
  MediaClock clock;
  clock.Reset(start, 0);
  clock.SetRate(2.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = start,
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SlewAudioLatency(TimeDelta::FromMicroseconds(120), TimeDelta::Zero(), 0,
                         TimeDelta::FromMicroseconds(150));
  EXPECT_EQ(clock.Now(75), MediaTime::FromMicroseconds(kMax - 70));
}

TEST(MediaClockTest, AppliesLatencyAndAudioOffsetToTheAudiblePosition) {
  MediaClock clock;
  clock.Reset(MediaTime::FromMicroseconds(1'850'000), 2'000'000);
  clock.SetRate(1.0, 2'000'000);
  clock.SetPaused(false, 2'000'000);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(2),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::FromMilliseconds(50),
                     .observed_at_us = 2'000'000},
                    2'000'000);
  EXPECT_EQ(clock.Now(2'000'000), MediaTime::FromMicroseconds(1'850'000));
  EXPECT_EQ(clock.Now(3'000'000), MediaTime::FromMicroseconds(2'850'000));
}

TEST(MediaClockTest, ConvertsAudioDelayToMediaTimeAtHalfAndDoubleSpeed) {
  struct Case {
    double rate;
    int64_t offset_ms;
    int64_t after_update_us;
    int64_t after_interpolation_us;
  };
  constexpr auto kCases =
      std::to_array<Case>({{.rate = 0.5,
                            .offset_ms = 40,
                            .after_update_us = 930'000,
                            .after_interpolation_us = 940'000},
                           {.rate = 2.0,
                            .offset_ms = 40,
                            .after_update_us = 720'000,
                            .after_interpolation_us = 760'000},
                           {.rate = 2.0,
                            .offset_ms = -160,
                            .after_update_us = 1'120'000,
                            .after_interpolation_us = 1'160'000}});
  for (const auto& entry : kCases) {
    SCOPED_TRACE(entry.rate);
    SCOPED_TRACE(entry.offset_ms);
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(entry.rate, 0);
    clock.SetPaused(false, 0);
    EXPECT_TRUE(clock.UpdateAudio(
        {.media_time = MediaTime::FromSeconds(1),
         .output_latency = TimeDelta::FromMilliseconds(120),
         .audio_offset = TimeDelta::FromMilliseconds(entry.offset_ms),
         .observed_at_us = 0},
        20'000));
    EXPECT_EQ(clock.Now(20'000),
              MediaTime::FromMicroseconds(entry.after_update_us));
    EXPECT_EQ(clock.Now(40'000),
              MediaTime::FromMicroseconds(entry.after_interpolation_us));
  }
}

TEST(MediaClockTest, KeepsQueuedAudioAtItsOwnRateAcrossAPlaybackRateChange) {
  struct Case {
    double queued_rate;
    double new_rate;
  };
  constexpr auto kCases =
      std::to_array<Case>({{.queued_rate = 2.0, .new_rate = 0.5},
                           {.queued_rate = 0.5, .new_rate = 2.0}});
  constexpr int64_t kLatencyUs = 120'000;
  for (const auto& entry : kCases) {
    SCOPED_TRACE(entry.queued_rate);
    const auto media = [&](double position_ms) {
      return MediaTime::FromMicroseconds(
          static_cast<int64_t>(std::llround(position_ms * 1000.0)));
    };
    const auto update = [&](double position_ms, int64_t observed_us) {
      return AudioClockUpdate{
          .media_time = media(position_ms),
          .output_latency = TimeDelta::FromMicroseconds(kLatencyUs),
          .audio_offset = TimeDelta::Zero(),
          .observed_at_us = observed_us};
    };
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(entry.queued_rate, 0);
    clock.SetPaused(false, 0);
    EXPECT_TRUE(clock.UpdateAudio(update(1000, 0), 0, entry.queued_rate));
    EXPECT_EQ(clock.Now(0), media(1000 - (120 * entry.queued_rate)));

    clock.SetRate(entry.new_rate, 5'000);
    const double queued_at_10 = 1000 + (10 * entry.queued_rate);
    EXPECT_FALSE(clock.UpdateAudio(update(queued_at_10, 10'000), 10'000,
                                   entry.queued_rate));
    EXPECT_EQ(clock.Now(10'000),
              media(queued_at_10 - (120 * entry.queued_rate)));

    const double queued_at_100 = 1000 + (100 * entry.queued_rate);
    EXPECT_FALSE(clock.UpdateAudio(update(queued_at_100, 100'000), 100'000,
                                   entry.new_rate));
    EXPECT_EQ(clock.Now(100'000),
              media(queued_at_100 - (120 * entry.queued_rate)));
    EXPECT_EQ(clock.Now(220'000), media(queued_at_100));
    EXPECT_EQ(clock.Now(320'000),
              media(queued_at_100 + (100 * entry.new_rate)));
  }
}

TEST(MediaClockTest, AudioWithoutAnObservedRateFollowsTheClockRate) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(2.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_TRUE(
      clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                         .output_latency = TimeDelta::FromMilliseconds(120),
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = 0},
                        0));
  clock.SetRate(0.5, 5'000);
  EXPECT_FALSE(
      clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(830),
                         .output_latency = TimeDelta::FromMilliseconds(120),
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = 5'000},
                        5'000));
  EXPECT_EQ(clock.Now(5'000), MediaTime::FromMilliseconds(770));
}

TEST(MediaClockTest, ForgetsTheObservedRateWhenAudioStopsDrivingTheClock) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(2.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_TRUE(clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                                 .output_latency = TimeDelta::Zero(),
                                 .audio_offset = TimeDelta::Zero(),
                                 .observed_at_us = 0},
                                0, 2.0));
  clock.SetAudioActive(false, 0);
  clock.SetRate(0.5, 0);
  EXPECT_EQ(clock.Now(100'000), MediaTime::FromMilliseconds(1050));
}

TEST(MediaClockTest, ScalesLatencySlewByPlaybackRateAndResampleRatio) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(2.0, 0);
  clock.SetResampleRatio(0.75, 0);
  clock.SetPaused(false, 0);
  EXPECT_FALSE(
      clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1300),
                         .output_latency = TimeDelta::FromMilliseconds(200),
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = 0},
                        0));
  const auto new_latency = TimeDelta::FromMilliseconds(100);
  clock.SlewAudioLatency(new_latency, TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(300));

  EXPECT_EQ(clock.Now(150'000), MediaTime::FromMilliseconds(1300));
  EXPECT_FALSE(
      clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1525),
                         .output_latency = new_latency,
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = 150'000},
                        150'000));
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(1600));
}

TEST(MediaClockTest, RateAndSeekChangesKeepTimeMonotonicUntilReset) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  int64_t previous = 0;
  for (int64_t step = 1; step <= 2000; ++step) {
    const int64_t now = step * 5'000;
    if (step == 200) {
      clock.SetRate(2.0, now);
    }
    if (step == 500) {
      clock.SetPaused(true, now);
    }
    if (step == 700) {
      clock.SetPaused(false, now);
    }
    if (step == 1200) {
      clock.SetResampleRatio(1.005, now);
    }
    const int64_t current = clock.Now(now).InMicroseconds();
    EXPECT_GE(current, previous);
    previous = current;
  }
  clock.Reset(MediaTime::FromSeconds(1), 10'000'000);
  EXPECT_EQ(clock.Now(10'000'000), MediaTime::FromSeconds(1));
}

TEST(MediaClockTest, AudioPositionInterpolationDoesNotRewind) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  int64_t previous = 0;
  for (int64_t step = 1; step <= 1000; ++step) {
    const int64_t now = step * 10'000;
    const int64_t reported = (step / 2) * 20'000;
    clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(reported),
                       .output_latency = TimeDelta::FromMilliseconds(30),
                       .audio_offset = TimeDelta::Zero(),
                       .observed_at_us = now},
                      now);
    const int64_t current = clock.Now(now).InMicroseconds();
    EXPECT_GE(current, previous);
    previous = current;
  }
}

TEST(MediaClockTest, OlderAudioObservationDoesNotReplaceNewerPosition) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(200),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(5),
                     .output_latency = TimeDelta::FromMilliseconds(50),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 100'000},
                    210'000);
  EXPECT_EQ(clock.Now(210'000), MediaTime::FromMilliseconds(210));
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(300));
}

TEST(MediaClockTest, ResetRejectsObservationsFromBeforeSeek) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(5),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 5'000'000},
                    5'000'000);
  clock.Reset(MediaTime::Zero(), 6'000'000);
  clock.SetPaused(false, 6'000'000);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(200),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 5'900'000},
                    6'000'000);
  EXPECT_EQ(clock.Now(6'000'000), MediaTime::Zero());
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(200),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 6'100'000},
                    6'100'000);
  EXPECT_EQ(clock.Now(6'100'000), MediaTime::FromMilliseconds(200));
}

TEST(MediaClockTest, ResyncBoundsAreWallTimeAtTheAudibleRate) {
  for (const double rate : {0.5, 1.0, 2.0}) {
    for (const int lag_ms : {-41, -40, 60, 61}) {
      SCOPED_TRACE(::testing::Message()
                   << "rate " << rate << " lag " << lag_ms);
      MediaClock clock;
      clock.Reset(MediaTime::FromSeconds(1), 0);
      clock.SetRate(1.0, 0);
      clock.SetPaused(false, 0);
      const MediaTime audio = MediaTime::FromMicroseconds(
          1'000'000 - static_cast<int64_t>(lag_ms * 1000 * rate));
      EXPECT_EQ(clock.UpdateAudio({.media_time = audio,
                                   .output_latency = TimeDelta::Zero(),
                                   .audio_offset = TimeDelta::Zero(),
                                   .observed_at_us = 0},
                                  0, rate),
                lag_ms < -40 || lag_ms > 60);
    }
  }
}

TEST(MediaClockTest, ResyncUsesTheQueuedRateAcrossAnAudioRateChange) {
  for (const int latency_ms : {50, 70}) {
    SCOPED_TRACE(latency_ms);
    MediaClock clock;
    clock.Reset(MediaTime::FromSeconds(1), 0);
    clock.SetRate(0.5, 0);
    clock.SetPaused(false, 0);
    EXPECT_FALSE(clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                                    .output_latency = TimeDelta::Zero(),
                                    .audio_offset = TimeDelta::Zero(),
                                    .observed_at_us = 0},
                                   0, 0.5));
    clock.SetRate(2.0, 10'000);
    EXPECT_EQ(clock.UpdateAudio(
                  {.media_time = MediaTime::FromSeconds(1),
                   .output_latency = TimeDelta::FromMilliseconds(latency_ms),
                   .audio_offset = TimeDelta::Zero(),
                   .observed_at_us = 10'000},
                  10'000, 2.0),
              latency_ms == 70);
  }
}

TEST(MediaClockTest, BackwardAudioResyncHoldsUntilAudioCatchesUp) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(100),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 100'000},
                    100'000);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(100),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  EXPECT_EQ(clock.Now(250'000), MediaTime::FromMilliseconds(200));
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(150),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 250'000},
                    250'000);
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(350'000), MediaTime::FromMilliseconds(250));
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(250),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 350'000},
                    350'000);
  EXPECT_EQ(clock.Now(400'000), MediaTime::FromMilliseconds(300));
}

TEST(MediaClockTest, DelayedBackwardResyncHoldsAtTheObservationOrLastRead) {
  for (const int64_t last_read : {180'000, 195'000}) {
    SCOPED_TRACE(last_read);
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(1.0, 0);
    clock.SetPaused(false, 0);
    EXPECT_FALSE(
        clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(100),
                           .output_latency = TimeDelta::Zero(),
                           .audio_offset = TimeDelta::Zero(),
                           .observed_at_us = 100'000},
                          100'000));
    EXPECT_EQ(clock.Now(last_read), MediaTime::FromMicroseconds(last_read));
    EXPECT_EQ(clock.EstimateAt(200'000), MediaTime::FromMilliseconds(200));
    EXPECT_TRUE(
        clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(100),
                           .output_latency = TimeDelta::Zero(),
                           .audio_offset = TimeDelta::Zero(),
                           .observed_at_us = 185'000},
                          200'000));
    const auto held =
        MediaTime::FromMicroseconds(std::max<int64_t>(185'000, last_read));
    EXPECT_EQ(clock.EstimateAt(200'000), held);
    EXPECT_EQ(clock.Now(200'000), held);
    EXPECT_EQ(clock.Now(260'000), held);
    EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(215));
  }
}

TEST(MediaClockTest, DisablingAudioReleasesBackwardResyncHold) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  EXPECT_EQ(clock.Now(250'000), MediaTime::FromMilliseconds(200));
  clock.SetAudioActive(false, 250'000);
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(250));
}

TEST(MediaClockTest, BackwardResyncHoldExcludesPausedTime) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  clock.SetPaused(true, 250'000);
  clock.SetPaused(false, 2'250'000);
  EXPECT_EQ(clock.Now(2'350'000), MediaTime::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(2'450'000), MediaTime::FromMilliseconds(250));
}

TEST(MediaClockTest, BackwardResyncHoldUsesUpdatedPlaybackRate) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  clock.SetRate(0.0, 250'000);
  clock.SetRate(2.0, 1'250'000);
  EXPECT_EQ(clock.Now(1'300'000), MediaTime::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(1'350'000), MediaTime::FromMilliseconds(250));
}

TEST(MediaClockTest, SeekClearsBackwardResyncHold) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  clock.Reset(MediaTime::FromSeconds(1), 250'000);
  clock.SetPaused(false, 250'000);
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(1050));
}

TEST(MediaClockTest, FutureAudioObservationDoesNotReleaseResyncHold) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 300'000},
                    200'000);
  EXPECT_EQ(clock.Now(250'000), MediaTime::FromMilliseconds(200));
}

TEST(MediaClockTest, SteeringUsesOneCorrectionBudgetBetweenReads) {
  for (const int64_t sign : {-1, 1}) {
    SCOPED_TRACE(sign);
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(1.0, 0);
    clock.SetPaused(false, 0);
    AudioClockUpdate read{.media_time = MediaTime::Zero(),
                          .output_latency = TimeDelta::Zero(),
                          .audio_offset = TimeDelta::Zero(),
                          .observed_at_us = 0};
    clock.UpdateAudio(read, 0);
    for (int64_t now = 100'000; now <= 1'100'000; now += 100'000) {
      read.media_time = MediaTime::FromMicroseconds(now + (sign * 20'000));
      read.observed_at_us = now;
      EXPECT_FALSE(clock.UpdateAudio(read, now));
      const int64_t correction = ((now - 100'000) / 400) * sign;
      EXPECT_EQ(clock.Now(now).InMicroseconds(), now + correction);
      EXPECT_EQ(clock.Now(now + 40'000).InMicroseconds(),
                now + 40'000 + correction + (sign * 100));
    }
  }
}

TEST(MediaClockTest, FrequentAudioUpdatesPreserveElapsedMediaTime) {
  for (const double drift : {0.9999, 1.0, 1.0001}) {
    MediaClock clock;
    clock.Reset(MediaTime::Zero(), 0);
    clock.SetRate(1.0, 0);
    clock.SetPaused(false, 0);
    int64_t previous = 0;
    for (int64_t now = 10'000; now <= 600'000'000; now += 10'000) {
      const auto audible = static_cast<int64_t>(
          static_cast<long double>(now) * static_cast<long double>(drift));
      clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(audible),
                         .output_latency = TimeDelta::Zero(),
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = now},
                        now);
      const int64_t actual = clock.Now(now).InMicroseconds();
      EXPECT_GE(actual, previous);
      EXPECT_NEAR(actual, audible, 1'000);
      previous = actual;
    }
  }
}

TEST(MediaClockTest, TracksOneHundredPartsPerMillionAudioDrift) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 20'000);
  clock.SetRate(1.0, 20'000);
  clock.SetPaused(false, 20'000);
  for (int64_t now = 20'000; now <= 600'020'000; now += 10'000) {
    const auto media_us = static_cast<int64_t>(
        (static_cast<long double>(now - 20'000) * 1.0001L) + 20'000);
    clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(media_us),
                       .output_latency = TimeDelta::FromMilliseconds(20),
                       .audio_offset = TimeDelta::Zero(),
                       .observed_at_us = now},
                      now);
  }
  EXPECT_NEAR(clock.Now(600'020'000).InMicroseconds(), 600'060'000, 1'000);
}

TEST(MediaClockTest, TracksAudiblePositionAcrossBurstyReadsAndRouteChanges) {
  struct AudioBurst {
    int64_t callback_us;
    int64_t first_frame_us;
  };
  constexpr std::array<AudioBurst, 4> kBursts{{
      {.callback_us = 0, .first_frame_us = 0},
      {.callback_us = 13'000, .first_frame_us = 10'000},
      {.callback_us = 20'000, .first_frame_us = 20'000},
      {.callback_us = 38'000, .first_frame_us = 40'000},
  }};
  constexpr int64_t kBurstCycleUs = 50'000;
  constexpr int64_t kRouteChangeUs = 30'000'000;
  constexpr int64_t kSettleUs = 1'000'000;
  constexpr int64_t kMediaOriginUs = 1'000'000;
  constexpr int64_t kPartsPerMillion = 1'000'000;
  constexpr int64_t kShallowRouteUs = 40'000;
  constexpr int64_t kDeepRouteUs = 75'000;

  for (const int64_t drift_ppm : {-100, 100}) {
    for (const int64_t initial_route_us : {kShallowRouteUs, kDeepRouteUs}) {
      SCOPED_TRACE(drift_ppm);
      SCOPED_TRACE(initial_route_us);
      const int64_t dac_rate = kPartsPerMillion + drift_ppm;
      const auto audible_us = [dac_rate](int64_t now_us, int64_t route_us) {
        return kMediaOriginUs +
               ((now_us - route_us) * dac_rate / kPartsPerMillion);
      };
      MediaClock clock;
      int64_t previous_us = audible_us(0, initial_route_us);
      clock.Reset(MediaTime::FromMicroseconds(previous_us), 0);
      clock.SetRate(1.0, 0);
      clock.SetPaused(false, 0);
      TimeDelta previous_latency = TimeDelta::Unknown();
      for (int64_t now_us = 0; now_us <= 2 * kRouteChangeUs; now_us += 1'000) {
        const int64_t route_us =
            now_us < kRouteChangeUs
                ? initial_route_us
                : kShallowRouteUs + kDeepRouteUs - initial_route_us;
        const int64_t cycle_position_us = now_us % kBurstCycleUs;
        for (const AudioBurst& burst : kBursts) {
          if (cycle_position_us != burst.callback_us) {
            continue;
          }
          const int64_t frame_us =
              now_us - cycle_position_us + burst.first_frame_us;
          const int64_t presented_at_us =
              route_us + (frame_us * kPartsPerMillion / dac_rate);
          const AudioClockUpdate update{
              .media_time =
                  MediaTime::FromMicroseconds(kMediaOriginUs + frame_us),
              .output_latency =
                  TimeDelta::FromMicroseconds(presented_at_us - now_us),
              .audio_offset = TimeDelta::Zero(),
              .observed_at_us = now_us,
          };
          EXPECT_EQ(clock.SlewForAudioRead(update, now_us, 1.0,
                                           previous_latency, true),
                    now_us == kRouteChangeUs)
              << now_us;
          EXPECT_FALSE(clock.UpdateAudio(update, now_us, 1.0)) << now_us;
          previous_latency = update.output_latency;
          break;
        }

        const int64_t current_us = clock.Now(now_us).InMicroseconds();
        EXPECT_GE(current_us, previous_us) << now_us;
        previous_us = current_us;
        if (now_us >= kSettleUs &&
            (now_us < kRouteChangeUs || now_us >= kRouteChangeUs + kSettleUs)) {
          EXPECT_NEAR(current_us, audible_us(now_us, route_us), 1'000)
              << now_us;
        }
      }
    }
  }
}

TEST(MediaClockTest, HoldsAtTheStartUntilTheFirstSampleIsHeard) {
  for (const double rate : {0.5, 1.0, 2.0}) {
    SCOPED_TRACE(rate);
    MediaClock clock;
    clock.Reset(MediaTime::FromSeconds(1), 0);
    clock.SetRate(rate, 0);
    clock.SetPaused(false, 0);
    const auto lead_us = static_cast<int64_t>(10'000 * rate);
    EXPECT_FALSE(
        clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                           .output_latency = TimeDelta::FromMilliseconds(30),
                           .audio_offset = TimeDelta::Zero(),
                           .observed_at_us = 10'000},
                          10'000, rate));
    EXPECT_EQ(clock.Now(10'000).InMicroseconds(), 1'000'000 + lead_us);
    EXPECT_EQ(clock.Now(30'000).InMicroseconds(), 1'000'000 + lead_us);
    EXPECT_EQ(clock.Now(50'000).InMicroseconds(), 1'000'000 + lead_us);
    EXPECT_EQ(clock.Now(60'000).InMicroseconds(),
              1'000'000 + static_cast<int64_t>(20'000 * rate));
    EXPECT_FALSE(
        clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(
                               1'000'000 + static_cast<int64_t>(50'000 * rate)),
                           .output_latency = TimeDelta::FromMilliseconds(30),
                           .audio_offset = TimeDelta::Zero(),
                           .observed_at_us = 60'000},
                          60'000, rate));
    EXPECT_EQ(clock.Now(160'000).InMicroseconds(),
              1'000'000 + static_cast<int64_t>(120'000 * rate));
  }
}

TEST(MediaClockTest, AudioThatStartsAheadOfTheClockDoesNotHoldIt) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_FALSE(
      clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1050),
                         .output_latency = TimeDelta::FromMilliseconds(30),
                         .audio_offset = TimeDelta::Zero(),
                         .observed_at_us = 10'000},
                        10'000, 1.0));
  EXPECT_NEAR(clock.Now(10'000).InMicroseconds(), 1'010'000, 50);
  EXPECT_GT(clock.Now(20'000).InMicroseconds(), 1'020'000);
}

TEST(MediaClockTest, ALatencyThatGrowsWithTheSinkQueueSlewsOnlyByWhatMoved) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::FromMilliseconds(30),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  ASSERT_EQ(clock.Now(110'000).InMicroseconds(), 80'000);
  const AudioClockUpdate second{
      .media_time = MediaTime::FromMilliseconds(200),
      .output_latency = TimeDelta::FromMilliseconds(140),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 110'000};
  clock.SlewAudioLatency(second, 110'000, 1.0,
                         TimeDelta::FromMilliseconds(300));
  EXPECT_FALSE(clock.UpdateAudio(second, 110'000, 1.0));
  EXPECT_EQ(clock.Now(110'000).InMicroseconds(), 80'000);
  int64_t previous = 80'000;
  for (int64_t now = 120'000; now <= 410'000; now += 10'000) {
    const int64_t position = clock.Now(now).InMicroseconds();
    const int64_t first_read = now - 30'000;
    const int64_t second_read = now - 50'000;
    EXPECT_GE(position, previous) << now;
    EXPECT_LE(position, first_read + 100) << now;
    EXPECT_GE(position, second_read - 100) << now;
    previous = position;
  }
  EXPECT_NEAR(clock.Now(410'000).InMicroseconds(), 360'000, 100);
  EXPECT_NEAR(clock.Now(600'000).InMicroseconds(), 550'000, 100);
}

class AudioReadSlewTest : public testing::TestWithParam<double> {};

TEST_P(AudioReadSlewTest, MatchesALatencySlewWhenTheReadsAreContinuous) {
  const double new_rate = GetParam();
  for (const int64_t target_latency : {100'000, 300'000}) {
    SCOPED_TRACE(target_latency);
    MediaClock by_latency;
    MediaClock by_read;
    for (MediaClock* clock : {&by_latency, &by_read}) {
      clock->Reset(MediaTime::FromSeconds(1), 0);
      clock->SetRate(1.0, 0);
      clock->SetPaused(false, 0);
      clock->UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                          .output_latency = TimeDelta::FromMilliseconds(200),
                          .audio_offset = TimeDelta::Zero(),
                          .observed_at_us = 0},
                         0, 1.0);
    }
    const AudioClockUpdate read{
        .media_time = MediaTime::FromMilliseconds(1300),
        .output_latency = TimeDelta::FromMicroseconds(target_latency),
        .audio_offset = TimeDelta::Zero(),
        .observed_at_us = 100'000};
    by_latency.SlewAudioLatency(read.output_latency, TimeDelta::Zero(), 100'000,
                                TimeDelta::FromMilliseconds(200));
    by_read.SlewAudioLatency(read, 100'000, new_rate,
                             TimeDelta::FromMilliseconds(200));
    by_latency.UpdateAudio(read, 100'000, new_rate);
    by_read.UpdateAudio(read, 100'000, new_rate);
    for (int64_t now = 100'000; now <= 400'000; now += 10'000) {
      EXPECT_EQ(by_read.Now(now), by_latency.Now(now)) << now;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(DeviceRouteAndQueuedRate, AudioReadSlewTest,
                         testing::Values(1.0, 2.0));

TEST(MediaClockTest, AReadSlewRetargetsFromTheCompensationInForce) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1100),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(300), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  const AudioClockUpdate read{
      .media_time = MediaTime::FromMilliseconds(1200),
      .output_latency = TimeDelta::FromMilliseconds(100),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 100'000};
  const int64_t before = clock.Now(100'000).InMicroseconds();
  clock.SlewAudioLatency(read, 100'000, 1.0, TimeDelta::FromMilliseconds(200));
  clock.UpdateAudio(read, 100'000, 1.0);
  EXPECT_EQ(clock.Now(100'000).InMicroseconds(), before);
  EXPECT_NEAR(clock.Now(300'000).InMicroseconds(), 1'300'000, 100);
}

TEST(MediaClockTest, AReadSlewDuringAStartupHoldWaitsForTheSound) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::Zero(),
                     .output_latency = TimeDelta::FromMilliseconds(50),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 50'000},
                    50'000, 1.0);
  const AudioClockUpdate read{
      .media_time = MediaTime::FromMilliseconds(100),
      .output_latency = TimeDelta::FromMilliseconds(120),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 60'000};
  clock.SlewAudioLatency(read, 60'000, 1.0, TimeDelta::FromMilliseconds(300));
  clock.UpdateAudio(read, 60'000, 1.0);
  EXPECT_EQ(clock.Now(80'000), MediaTime::FromMilliseconds(50));
  EXPECT_EQ(clock.Now(360'000), MediaTime::FromMilliseconds(280));
}

TEST(MediaClockTest, AReadSlewWithNothingToCompareStartsAtTheCompensation) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  clock.SlewAudioLatency({.media_time = MediaTime::Unknown(),
                          .output_latency = TimeDelta::FromMilliseconds(100),
                          .audio_offset = TimeDelta::Zero(),
                          .observed_at_us = 100'000},
                         100'000, 1.0, TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(100'000).InMicroseconds(), 1'100'000);
  EXPECT_NEAR(clock.Now(300'000).InMicroseconds(), 1'400'000, 100);
  MediaClock unusable;
  unusable.Reset(MediaTime::FromSeconds(1), 0);
  unusable.SetRate(1.0, 0);
  unusable.SetPaused(false, 0);
  unusable.SlewAudioLatency({.media_time = MediaTime::FromSeconds(1),
                             .output_latency = TimeDelta::Unknown(),
                             .audio_offset = TimeDelta::Zero(),
                             .observed_at_us = 0},
                            0, 1.0, TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(unusable.Now(100'000).InMicroseconds(), 1'100'000);
}

TEST(MediaClockTest, AClippedReadSlewStartsAtTheCompensationInForce) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                     .output_latency = TimeDelta::Zero(),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  clock.SlewAudioLatency({.media_time = MediaTime::FromMicroseconds(
                              std::numeric_limits<int64_t>::max() - 1'000'000),
                          .output_latency = TimeDelta::Zero(),
                          .audio_offset = TimeDelta::FromSeconds(-2),
                          .observed_at_us = 100'000},
                         100'000, 1.0, TimeDelta::FromMilliseconds(200));
  EXPECT_NEAR(clock.Now(200'000).InMicroseconds(), 2'200'000, 250);
}

TEST(MediaClockTest, RouteLatencyChangeSlewsWithoutRewinding) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 20'000);
  clock.SetRate(1.0, 20'000);
  clock.SetPaused(false, 20'000);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(20),
                     .output_latency = TimeDelta::FromMilliseconds(20),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 20'000},
                    20'000);
  const int64_t before = clock.Now(120'000).InMicroseconds();
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(120), TimeDelta::Zero(),
                         120'000, TimeDelta::FromMilliseconds(300));
  int64_t previous = clock.Now(120'000).InMicroseconds();
  EXPECT_GE(previous, before);
  for (int64_t now = 130'000; now <= 420'000; now += 10'000) {
    const int64_t current = clock.Now(now).InMicroseconds();
    EXPECT_GE(current, previous);
    previous = current;
  }
}

TEST(MediaClockTest, LatencySlewExtendsPastLastRepresentableTimestamp) {
  constexpr int64_t kStart = std::numeric_limits<int64_t>::max() - 1;
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), kStart);
  clock.SetRate(1.0, kStart);
  clock.SetPaused(false, kStart);
  clock.UpdateAudio({.media_time = MediaTime::FromMicroseconds(1'000'004),
                     .output_latency = TimeDelta::FromMicroseconds(4),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = kStart},
                    kStart);
  clock.SlewAudioLatency(TimeDelta::Zero(), TimeDelta::Zero(), kStart,
                         TimeDelta::FromMicroseconds(4));
  EXPECT_EQ(clock.Now(kStart), MediaTime::FromSeconds(1));
  EXPECT_EQ(clock.Now(std::numeric_limits<int64_t>::max()),
            MediaTime::FromMicroseconds(1'000'002));
}

TEST(MediaClockTest, CompletedLatencySlewAcrossSignedTimestampRange) {
  constexpr int64_t kStart = std::numeric_limits<int64_t>::min();
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), kStart);
  clock.SetRate(1e-18, kStart);
  clock.SetPaused(false, kStart);
  clock.UpdateAudio({.media_time = MediaTime::FromSeconds(1),
                     .output_latency = TimeDelta::FromMicroseconds(4),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = kStart},
                    kStart);
  clock.SlewAudioLatency(TimeDelta::Zero(), TimeDelta::Zero(), kStart,
                         TimeDelta::FromMicroseconds(100));
  EXPECT_EQ(clock.Now(std::numeric_limits<int64_t>::max()),
            MediaTime::FromMicroseconds(1'000'018));
}

TEST(MediaClockTest, RouteLatencySlewTracksUpdatesAndReachesTarget) {
  for (const int64_t target_latency : {100'000, 300'000}) {
    MediaClock clock;
    clock.Reset(MediaTime::FromSeconds(1), 0);
    clock.SetRate(1.0, 0);
    clock.SetPaused(false, 0);
    clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                       .output_latency = TimeDelta::FromMilliseconds(200),
                       .audio_offset = TimeDelta::Zero(),
                       .observed_at_us = 0},
                      0);
    clock.SlewAudioLatency(TimeDelta::FromMicroseconds(target_latency),
                           TimeDelta::Zero(), 100'000,
                           TimeDelta::FromMilliseconds(200));
    for (int64_t now = 110'000; now <= 400'000; now += 10'000) {
      clock.UpdateAudio(
          {.media_time = MediaTime::FromMicroseconds(1'200'000 + now),
           .output_latency = TimeDelta::FromMicroseconds(target_latency),
           .audio_offset = TimeDelta::Zero(),
           .observed_at_us = now},
          now);
      const int64_t progress = std::min(now - 100'000, int64_t{200'000});
      const int64_t expected =
          1'000'000 + now - ((target_latency - 200'000) * progress / 200'000);
      EXPECT_NEAR(clock.Now(now).InMicroseconds(), expected, 10) << now;
    }
  }
}

TEST(MediaClockTest, RetargetingLatencySlewStartsAtCurrentCompensation) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(300), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(100'000), MediaTime::FromMilliseconds(1050));
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(100), TimeDelta::Zero(),
                         100'000, TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(100'000), MediaTime::FromMilliseconds(1050));
  EXPECT_EQ(clock.Now(200'000), MediaTime::FromMilliseconds(1225));
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(1400));
}

TEST(MediaClockTest, CompletedLatencySlewUsesSubsequentAudioLatency) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(100), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1400),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1500),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 300'000},
                    300'000);
  EXPECT_EQ(clock.Now(350'000), MediaTime::FromMilliseconds(1400));
  EXPECT_EQ(clock.Now(450'000), MediaTime::FromMilliseconds(1450));
}

TEST(MediaClockTest, LatencySlewDoesNotAdvanceAStoppedClock) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SetRate(0.0, 0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(100), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(100'000), MediaTime::FromSeconds(1));
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 200'000},
                    200'000);
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromSeconds(1));
}

TEST(MediaClockTest, RepeatedAudioObservationDoesNotCancelCompletedSlew) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(100), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  const AudioClockUpdate repeated = {
      .media_time = MediaTime::FromMilliseconds(1300),
      .output_latency = TimeDelta::FromMilliseconds(100),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 100'000};
  clock.UpdateAudio(repeated, 100'000);
  clock.UpdateAudio(repeated, 200'000);
  EXPECT_EQ(clock.Now(250'000), MediaTime::FromMilliseconds(1350));
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1500),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 300'000},
                    300'000);
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(1400));
}

TEST(MediaClockTest, AReadDuringASlewKeepsItsOwnLatency) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1040),
                     .output_latency = TimeDelta::FromMilliseconds(40),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  ASSERT_EQ(clock.Now(100'000).InMicroseconds(), 1'100'000);
  const AudioClockUpdate late{
      .media_time = MediaTime::FromMilliseconds(1240),
      .output_latency = TimeDelta::FromMilliseconds(150),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 100'000};
  clock.SlewAudioLatency(late, 100'000, 1.0, TimeDelta::FromMilliseconds(300));
  clock.UpdateAudio(late, 100'000, 1.0);
  EXPECT_EQ(clock.Now(100'000).InMicroseconds(), 1'100'000);
  const AudioClockUpdate shallower{
      .media_time = MediaTime::FromMilliseconds(1340),
      .output_latency = TimeDelta::FromMilliseconds(147),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 203'000};
  ASSERT_TRUE(clock.AudioUpdateAgrees(shallower, 203'000, 1.0,
                                      TimeDelta::FromMilliseconds(5)));
  clock.UpdateAudio(shallower, 203'000, 1.0);
  EXPECT_NEAR(clock.Now(203'000).InMicroseconds(), 1'199'567, 10);
  const AudioClockUpdate deeper{
      .media_time = MediaTime::FromMilliseconds(1440),
      .output_latency = TimeDelta::FromMilliseconds(155),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 295'000};
  ASSERT_TRUE(clock.AudioUpdateAgrees(deeper, 295'000, 1.0,
                                      TimeDelta::FromMilliseconds(5)));
  clock.UpdateAudio(deeper, 295'000, 1.0);
  EXPECT_NEAR(clock.Now(295'000).InMicroseconds(), 1'288'500, 10);
  EXPECT_NEAR(clock.Now(400'000).InMicroseconds(), 1'390'000, 10);
  EXPECT_NEAR(clock.Now(500'000).InMicroseconds(), 1'490'000, 10);
}

TEST(MediaClockTest, ASlewEndsWhileTheQueueDepthKeepsChanging) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(40),
                     .output_latency = TimeDelta::FromMilliseconds(40),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0, 1.0);
  const AudioClockUpdate late{
      .media_time = MediaTime::FromMilliseconds(240),
      .output_latency = TimeDelta::FromMilliseconds(150),
      .audio_offset = TimeDelta::Zero(),
      .observed_at_us = 100'000};
  clock.SlewAudioLatency(late, 100'000, 1.0, TimeDelta::FromMilliseconds(300));
  clock.UpdateAudio(late, 100'000, 1.0);
  int slews = 1;
  TimeDelta previous_latency = late.output_latency;
  for (int64_t read = 2; read <= 100; ++read) {
    const int64_t depth_us = 135'000 + ((read * 2'667) % 8'000);
    const int64_t observed_us = (read * 100'000) + 150'000 - depth_us;
    const AudioClockUpdate update{
        .media_time = MediaTime::FromMicroseconds((read * 100'000) + 140'000),
        .output_latency = TimeDelta::FromMicroseconds(depth_us),
        .audio_offset = TimeDelta::Zero(),
        .observed_at_us = observed_us};
    if (std::abs((update.output_latency - previous_latency).InMicroseconds()) >
            1'000 &&
        !clock.AudioUpdateAgrees(update, observed_us, 1.0,
                                 TimeDelta::FromMilliseconds(5))) {
      clock.SlewAudioLatency(update, observed_us, 1.0,
                             TimeDelta::FromMilliseconds(300));
      ++slews;
    }
    previous_latency = update.output_latency;
    clock.UpdateAudio(update, observed_us, 1.0);
    if (read >= 5) {
      EXPECT_NEAR(clock.Now(observed_us).InMicroseconds(), observed_us - 10'000,
                  50)
          << read;
    }
  }
  EXPECT_EQ(slews, 1);
}

TEST(MediaClockTest, RetargetingSlewPreservesMonotonicHold) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(200),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    0);
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(600), TimeDelta::Zero(), 0,
                         TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(100'000), MediaTime::FromSeconds(1));
  clock.SlewAudioLatency(TimeDelta::FromMilliseconds(200), TimeDelta::Zero(),
                         100'000, TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(clock.Now(200'000), MediaTime::FromMilliseconds(1100));
  EXPECT_EQ(clock.Now(300'000), MediaTime::FromMilliseconds(1300));
}

TEST(MediaClockTest, PausedAudioUpdatesDoNotAdvanceMediaTime) {
  MediaClock clock;
  clock.Reset(MediaTime::FromSeconds(1), 0);
  clock.SetRate(1.0, 0);
  clock.UpdateAudio({.media_time = MediaTime::FromMilliseconds(1200),
                     .output_latency = TimeDelta::FromMilliseconds(100),
                     .audio_offset = TimeDelta::Zero(),
                     .observed_at_us = 0},
                    200'000);
  EXPECT_EQ(clock.Now(200'000), MediaTime::FromSeconds(1));
}

class AudioUpdateAgreementTest : public testing::Test {
 protected:
  void SetUp() override {
    clock_.Reset(MediaTime::Zero(), 0);
    clock_.SetRate(1.0, 0);
    clock_.SetPaused(false, 0);
    clock_.UpdateAudio({.media_time = MediaTime::Zero(),
                        .output_latency = TimeDelta::FromMilliseconds(17),
                        .audio_offset = TimeDelta::Zero(),
                        .observed_at_us = 0},
                       0, 1.0);
  }

  [[nodiscard]] static AudioClockUpdate UpdateAt(int64_t media_ms,
                                                 int64_t observed_ms,
                                                 int64_t latency_ms) {
    return {.media_time = MediaTime::FromMilliseconds(media_ms),
            .output_latency = TimeDelta::FromMilliseconds(latency_ms),
            .audio_offset = TimeDelta::Zero(),
            .observed_at_us = observed_ms * 1'000};
  }

  [[nodiscard]] bool Agrees(const AudioClockUpdate& update,
                            int64_t now_ms) const {
    return clock_.AudioUpdateAgrees(update, now_ms * 1'000, 1.0,
                                    TimeDelta::FromMilliseconds(5));
  }

  MediaClock clock_;
};

TEST_F(AudioUpdateAgreementTest,
       ALargerLatencyThatTheReadPositionExplainsAgrees) {
  EXPECT_TRUE(Agrees(UpdateAt(150, 50, 117), 50));
  EXPECT_TRUE(Agrees(UpdateAt(153, 50, 117), 50));
}

TEST_F(AudioUpdateAgreementTest,
       ALatencyChangeThatMovesTheAudiblePositionDisagrees) {
  EXPECT_FALSE(Agrees(UpdateAt(100, 50, 117), 50));
  EXPECT_FALSE(Agrees(UpdateAt(200, 50, 117), 50));
  EXPECT_FALSE(Agrees(UpdateAt(60, 50, 17), 50));
}

TEST_F(AudioUpdateAgreementTest, TheCheckLeavesTheClockUntouched) {
  const MediaTime before = clock_.EstimateAt(50'000);
  EXPECT_FALSE(Agrees(UpdateAt(100, 50, 117), 50));
  EXPECT_EQ(clock_.EstimateAt(50'000), before);
}

TEST_F(AudioUpdateAgreementTest,
       AClockThatStillTrailsItsTargetAgreesWithAConsistentRead) {
  clock_.UpdateAudio(UpdateAt(45, 20, 17), 20'000, 1.0);
  EXPECT_LT(clock_.EstimateAt(50'000), MediaTime::FromMilliseconds(50));
  EXPECT_TRUE(Agrees(UpdateAt(175, 50, 117), 50));
}

TEST_F(AudioUpdateAgreementTest, UnusableUpdatesNeverAgree) {
  AudioClockUpdate unknown_time = UpdateAt(150, 50, 117);
  unknown_time.media_time = MediaTime::Unknown();
  EXPECT_FALSE(Agrees(unknown_time, 50));
  AudioClockUpdate unknown_latency = UpdateAt(150, 50, 117);
  unknown_latency.output_latency = TimeDelta::Unknown();
  EXPECT_FALSE(Agrees(unknown_latency, 50));
  EXPECT_FALSE(Agrees(UpdateAt(150, -10, 117), 50));
  EXPECT_FALSE(clock_.SlewForAudioRead(UpdateAt(150, -10, 117), 50'000, 1.0,
                                       TimeDelta::FromMilliseconds(17), true));
  EXPECT_FALSE(clock_.AudioUpdateAgrees(UpdateAt(150, 50, 117), 50'000, 1.0,
                                        TimeDelta::Unknown()));
}

TEST_F(AudioUpdateAgreementTest, ASlewInProgressComparesReadsAsItWouldAtRest) {
  clock_.SlewAudioLatency(TimeDelta::FromMilliseconds(27), TimeDelta::Zero(),
                          50'000, TimeDelta::FromMilliseconds(300));
  clock_.UpdateAudio(UpdateAt(50, 50, 27), 50'000, 1.0);
  EXPECT_TRUE(Agrees(UpdateAt(150, 150, 27), 150));
  EXPECT_TRUE(Agrees(UpdateAt(250, 150, 127), 150));
  EXPECT_TRUE(Agrees(UpdateAt(253, 150, 127), 150));
  EXPECT_FALSE(Agrees(UpdateAt(150, 150, 127), 150));
  EXPECT_FALSE(Agrees(UpdateAt(250, 150, 27), 150));
}

TEST_F(AudioUpdateAgreementTest, APausedClockNeverAgrees) {
  MediaClock paused;
  paused.Reset(MediaTime::Zero(), 0);
  paused.SetRate(1.0, 0);
  paused.SetPaused(false, 0);
  paused.UpdateAudio(UpdateAt(0, 0, 17), 0, 1.0);
  paused.SetPaused(true, 10'000);
  EXPECT_FALSE(paused.AudioUpdateAgrees(UpdateAt(150, 50, 117), 50'000, 1.0,
                                        TimeDelta::FromMilliseconds(5)));
}

TEST(MediaClockAgreementTest, AClockWithoutAudioNeverAgrees) {
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(1.0, 0);
  clock.SetPaused(false, 0);
  EXPECT_FALSE(
      clock.AudioUpdateAgrees({.media_time = MediaTime::FromMilliseconds(33),
                               .output_latency = TimeDelta::Zero(),
                               .audio_offset = TimeDelta::Zero(),
                               .observed_at_us = 50'000},
                              50'000, 1.0, TimeDelta::FromMilliseconds(5)));
}

}
}
