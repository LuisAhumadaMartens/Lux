#include "umbra/pipeline/producer_clock.h"

#include <cstdint>
#include <limits>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"

namespace umbra::pipeline {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

constexpr std::uint64_t kUnixEpochNtpSeconds = 2208988800U;

std::uint64_t Ntp(std::uint64_t seconds, std::uint64_t fraction) {
  return (seconds << 32) | fraction;
}

TEST(NtpToUnixMicrosecondsTest, MapsTheUnixEpochToZero) {
  EXPECT_EQ(NtpToUnixMicroseconds(Ntp(kUnixEpochNtpSeconds, 1)), 0);
}

TEST(NtpToUnixMicrosecondsTest, ConvertsWholeSecondsAndFractions) {
  EXPECT_EQ(NtpToUnixMicroseconds(Ntp(kUnixEpochNtpSeconds + 1700000000U, 0)),
            1700000000LL * 1000000);
  EXPECT_EQ(NtpToUnixMicroseconds(
                Ntp(kUnixEpochNtpSeconds + 10U, std::uint64_t{1} << 31)),
            10500000);
  EXPECT_EQ(NtpToUnixMicroseconds(
                Ntp(kUnixEpochNtpSeconds + 10U, std::uint64_t{1} << 30)),
            10250000);
}

TEST(NtpToUnixMicrosecondsTest, RoundsTheFractionToTheNearestMicrosecond) {
  const std::uint64_t one_microsecond_in_ticks = 4295;
  EXPECT_EQ(NtpToUnixMicroseconds(
                Ntp(kUnixEpochNtpSeconds + 5U, one_microsecond_in_ticks)),
            5000001);
  EXPECT_EQ(NtpToUnixMicroseconds(Ntp(kUnixEpochNtpSeconds + 5U, 2147)),
            5000000);
  EXPECT_EQ(NtpToUnixMicroseconds(Ntp(kUnixEpochNtpSeconds + 5U, 2148)),
            5000001);
}

TEST(NtpToUnixMicrosecondsTest, TreatsAClearTopBitAsTheSecondEra) {
  const std::uint64_t seconds_after_2036 = 100;
  const std::int64_t expected =
      static_cast<std::int64_t>((std::uint64_t{1} << 32) + seconds_after_2036 -
                                kUnixEpochNtpSeconds) *
      1000000;
  EXPECT_EQ(NtpToUnixMicroseconds(Ntp(seconds_after_2036, 0)), expected);
}

TEST(NtpToUnixMicrosecondsTest, RejectsAnAbsentTimestamp) {
  EXPECT_FALSE(NtpToUnixMicroseconds(0).has_value());
}

TEST(NtpToUnixMicrosecondsTest, RejectsTimesBeforeTheUnixEpoch) {
  EXPECT_FALSE(
      NtpToUnixMicroseconds(Ntp(kUnixEpochNtpSeconds - 1U, 0)).has_value());
}

TEST(ProducerClockTest, HasNoReferenceUntilOneIsObserved) {
  const ProducerClock clock;
  EXPECT_FALSE(clock.HasReference());
  EXPECT_FALSE(
      clock.WallClockAtMicroseconds(MediaTime::FromSeconds(1)).has_value());
  EXPECT_FALSE(clock.LatencyAt(MediaTime::FromSeconds(1), 5000000).has_value());
}

TEST(ProducerClockTest, ExtrapolatesTheWallClockFromTheReference) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(100),
                 .wall_clock_unix_us = 2000000000});
  EXPECT_EQ(clock.WallClockAtMicroseconds(MediaTime::FromSeconds(100)),
            2000000000);
  EXPECT_EQ(clock.WallClockAtMicroseconds(MediaTime::FromSeconds(103)),
            2003000000);
  EXPECT_EQ(clock.WallClockAtMicroseconds(MediaTime::FromSeconds(99)),
            1999000000);
}

TEST(ProducerClockTest, MeasuresLatencyAsNowMinusTheWallClockOfThePosition) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(100),
                 .wall_clock_unix_us = 2000000000});
  const auto latency = clock.LatencyAt(MediaTime::FromSeconds(110), 2012500000);
  ASSERT_TRUE(latency.has_value());
  EXPECT_EQ(*latency, TimeDelta::FromMilliseconds(2500));
}

TEST(ProducerClockTest, ReportsANegativeLatencyWhenTheClocksDisagree) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(0),
                 .wall_clock_unix_us = 10000000});
  const auto latency = clock.LatencyAt(MediaTime::FromSeconds(5), 14000000);
  ASSERT_TRUE(latency.has_value());
  EXPECT_EQ(*latency, TimeDelta::FromSeconds(-1));
}

TEST(ProducerClockTest, TheLatestReferenceReplacesTheEarlierOne) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(10),
                 .wall_clock_unix_us = 100000000});
  clock.Observe({.presentation_time = MediaTime::FromSeconds(20),
                 .wall_clock_unix_us = 112000000});
  EXPECT_EQ(clock.WallClockAtMicroseconds(MediaTime::FromSeconds(22)),
            114000000);
}

TEST(ProducerClockTest, IgnoresAReferenceWithoutAFiniteTime) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::Unknown(),
                 .wall_clock_unix_us = 100000000});
  clock.Observe({.presentation_time = MediaTime::Infinite(),
                 .wall_clock_unix_us = 100000000});
  EXPECT_FALSE(clock.HasReference());
}

TEST(ProducerClockTest, RejectsAPositionThatIsNotFinite) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(1),
                 .wall_clock_unix_us = 100000000});
  EXPECT_FALSE(clock.WallClockAtMicroseconds(MediaTime::Unknown()).has_value());
  EXPECT_FALSE(clock.LatencyAt(MediaTime::Infinite(), 0).has_value());
}

TEST(ProducerClockTest, DoesNotOverflowOnExtremeValues) {
  ProducerClock clock;
  clock.Observe(
      {.presentation_time = MediaTime::FromMicroseconds(
           std::numeric_limits<std::int64_t>::min() + 1),
       .wall_clock_unix_us = std::numeric_limits<std::int64_t>::max()});
  EXPECT_FALSE(
      clock.WallClockAtMicroseconds(MediaTime::FromSeconds(1)).has_value());
  clock.Observe(
      {.presentation_time = MediaTime::FromSeconds(0),
       .wall_clock_unix_us = std::numeric_limits<std::int64_t>::min()});
  EXPECT_FALSE(clock.LatencyAt(MediaTime::FromSeconds(0), 1).has_value());
}

TEST(ProducerClockTest, ResetForgetsTheReference) {
  ProducerClock clock;
  clock.Observe({.presentation_time = MediaTime::FromSeconds(1),
                 .wall_clock_unix_us = 100000000});
  clock.Reset();
  EXPECT_FALSE(clock.HasReference());
  EXPECT_FALSE(clock.Reference().has_value());
}

}
}
