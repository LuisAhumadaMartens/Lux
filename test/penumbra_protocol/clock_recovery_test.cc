#include "penumbra/protocol/clock_recovery.h"

#include <cstdint>
#include <optional>

#include "gtest/gtest.h"
#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {
namespace {

constexpr uint64_t kPcrPerSecond = 27000000;
constexpr uint64_t kPcrRange = (uint64_t{1} << 33) * 300;
constexpr int64_t kSecondUs = 1000000;

TEST(ChooseClockSourceTest, AutoPrefersRtcpThenPcr) {
  EXPECT_EQ(ChooseClockSource(ClockRecoveryMode::kAuto, true, true).source,
            ClockSource::kRtcp);
  EXPECT_EQ(ChooseClockSource(ClockRecoveryMode::kAuto, true, false).source,
            ClockSource::kPcr);
  const ClockSourceChoice none =
      ChooseClockSource(ClockRecoveryMode::kAuto, false, false);
  EXPECT_EQ(none.source, ClockSource::kNone);
  EXPECT_FALSE(none.fell_back);
}

TEST(ChooseClockSourceTest, ExplicitModesFallBackWhenTheSourceIsMissing) {
  EXPECT_EQ(ChooseClockSource(ClockRecoveryMode::kPcr, true, true).source,
            ClockSource::kPcr);
  EXPECT_EQ(ChooseClockSource(ClockRecoveryMode::kRtcp, true, true).source,
            ClockSource::kRtcp);
  const ClockSourceChoice missing_pcr =
      ChooseClockSource(ClockRecoveryMode::kPcr, false, true);
  EXPECT_EQ(missing_pcr.source, ClockSource::kNone);
  EXPECT_TRUE(missing_pcr.fell_back);
  const ClockSourceChoice missing_rtcp =
      ChooseClockSource(ClockRecoveryMode::kRtcp, true, false);
  EXPECT_EQ(missing_rtcp.source, ClockSource::kNone);
  EXPECT_TRUE(missing_rtcp.fell_back);
}

TEST(ChooseClockSourceTest, NoneDisablesRecovery) {
  const ClockSourceChoice choice =
      ChooseClockSource(ClockRecoveryMode::kNone, true, true);
  EXPECT_EQ(choice.source, ClockSource::kNone);
  EXPECT_FALSE(choice.fell_back);
}

TEST(PcrClockRecoveryTest, LocksOnTheSecondSample) {
  PcrClockRecovery clock;
  EXPECT_FALSE(clock.MediaTimeUs(0).has_value());
  EXPECT_EQ(clock.Observe(kPcrPerSecond, 5 * kSecondUs),
            ClockObservation::kAccepted);
  EXPECT_FALSE(clock.Locked());
  EXPECT_EQ(clock.Observe(2 * kPcrPerSecond, 6 * kSecondUs),
            ClockObservation::kAccepted);
  EXPECT_TRUE(clock.Locked());
  EXPECT_EQ(clock.MediaTimeUs(6 * kSecondUs), 2 * kSecondUs);
  EXPECT_EQ(clock.MediaTimeUs((6 * kSecondUs) + 500000),
            (2 * kSecondUs) + 500000);
}

TEST(PcrClockRecoveryTest, TracksTheLowestDelayPathThroughJitter) {
  PcrClockRecovery clock;
  constexpr int64_t kFrameUs = 40000;
  for (int64_t index = 0; index < 400; ++index) {
    const int64_t jitter = (index % 7) * 3000;
    clock.Observe(static_cast<uint64_t>(index * kFrameUs) * 27,
                  (index * kFrameUs) + jitter);
  }
  const int64_t last_us = 399 * kFrameUs;
  const std::optional<int64_t> estimate = clock.MediaTimeUs(last_us);
  ASSERT_TRUE(estimate.has_value());
  EXPECT_NEAR(static_cast<double>(*estimate), static_cast<double>(last_us),
              6000.0);
}

TEST(PcrClockRecoveryTest, MeasuresClockDrift) {
  PcrClockRecovery clock;
  for (int64_t index = 0; index <= 600; ++index) {
    const int64_t media_us = index * 100000;
    const int64_t arrival_us = media_us + (media_us / 10000);
    clock.Observe(static_cast<uint64_t>(media_us) * 27, arrival_us);
  }
  const auto drift = clock.DriftPpm();
  ASSERT_TRUE(drift.has_value());
  EXPECT_NEAR(*drift, 100.0, 15.0);
}

TEST(PcrClockRecoveryTest, DriftNeedsAWindowOfSamples) {
  PcrClockRecovery clock;
  EXPECT_FALSE(clock.DriftPpm().has_value());
  clock.Observe(0, 0);
  clock.Observe(kPcrPerSecond / 10, kSecondUs / 10);
  EXPECT_FALSE(clock.DriftPpm().has_value());
}

TEST(PcrClockRecoveryTest, UnwrapsTheThirtyThreeBitCounter) {
  PcrClockRecovery clock;
  const uint64_t start = kPcrRange - kPcrPerSecond;
  clock.Observe(start, 0);
  clock.Observe(start + (kPcrPerSecond / 2), kSecondUs / 2);
  EXPECT_EQ(clock.Observe(0, kSecondUs), ClockObservation::kAccepted);
  EXPECT_EQ(clock.Observe(kPcrPerSecond, 2 * kSecondUs),
            ClockObservation::kAccepted);
  EXPECT_EQ(clock.Discontinuities(), 0U);
  const auto base = static_cast<int64_t>(start / 27);
  EXPECT_EQ(clock.MediaTimeUs(2 * kSecondUs), base + (2 * kSecondUs));
}

TEST(PcrClockRecoveryTest, ReportsAJumpAndRelocks) {
  PcrClockRecovery clock;
  clock.Observe(0, 0);
  clock.Observe(kPcrPerSecond, kSecondUs);
  EXPECT_EQ(clock.Observe(100 * kPcrPerSecond, 2 * kSecondUs),
            ClockObservation::kDiscontinuity);
  EXPECT_EQ(clock.Discontinuities(), 1U);
  EXPECT_FALSE(clock.Locked());
  EXPECT_EQ(clock.Observe(101 * kPcrPerSecond, 3 * kSecondUs),
            ClockObservation::kAccepted);
  EXPECT_TRUE(clock.Locked());
  EXPECT_EQ(clock.MediaTimeUs(3 * kSecondUs), 101 * kSecondUs);
  EXPECT_EQ(clock.Discontinuities(), 1U);
}

TEST(PcrClockRecoveryTest, TreatsABackwardStepAsADiscontinuity) {
  PcrClockRecovery clock;
  clock.Observe(10 * kPcrPerSecond, 0);
  clock.Observe(11 * kPcrPerSecond, kSecondUs);
  EXPECT_EQ(clock.Observe(5 * kPcrPerSecond, 2 * kSecondUs),
            ClockObservation::kDiscontinuity);
}

TEST(PcrClockRecoveryTest, RejectsOutOfRangeValuesAndResets) {
  PcrClockRecovery clock;
  EXPECT_EQ(clock.Observe(kPcrRange, 0), ClockObservation::kRejected);
  clock.Observe(0, 0);
  clock.Observe(kPcrPerSecond, kSecondUs);
  clock.Reset();
  EXPECT_FALSE(clock.Locked());
  EXPECT_FALSE(clock.MediaTimeUs(0).has_value());
}

RtcpSenderReport Report(uint32_t ntp_seconds, uint32_t ntp_fraction,
                        uint32_t rtp_timestamp) {
  RtcpSenderReport report;
  report.ssrc = 1;
  report.ntp_seconds = ntp_seconds;
  report.ntp_fraction = ntp_fraction;
  report.rtp_timestamp = rtp_timestamp;
  return report;
}

TEST(RtcpClockRecoveryTest, MapsRtpTimestampsToWallClockAndMediaTime) {
  RtcpClockRecovery clock(90000);
  EXPECT_FALSE(clock.WallClockUs(0).has_value());
  EXPECT_EQ(clock.ObserveSenderReport(Report(1000, 0x80000000U, 90000)),
            ClockObservation::kAccepted);
  EXPECT_TRUE(clock.Locked());
  EXPECT_EQ(clock.WallClockUs(90000), (1000 * kSecondUs) + 500000);
  EXPECT_EQ(clock.WallClockUs(90000 + 45000), (1000 * kSecondUs) + 1000000);
  EXPECT_EQ(clock.WallClockUs(90000 - 9000), (1000 * kSecondUs) + 400000);
  EXPECT_EQ(clock.MediaTimeUs(90000), 0);
  EXPECT_EQ(clock.MediaTimeUs(90000 * 3), 2 * kSecondUs);
}

TEST(RtcpClockRecoveryTest, FollowsTheRtpTimestampAcrossAWrap) {
  RtcpClockRecovery clock(90000);
  clock.ObserveSenderReport(Report(2000, 0, 0xFFFFFFFFU - 89999U));
  EXPECT_EQ(clock.MediaTimeUs(90000), 2 * kSecondUs);
}

TEST(RtcpClockRecoveryTest, AlignsTwoStreamsOnTheSenderWallClock) {
  RtcpClockRecovery video(90000);
  RtcpClockRecovery audio(48000);
  video.ObserveSenderReport(Report(500, 0, 1000000));
  audio.ObserveSenderReport(Report(500, 0x40000000U, 7));
  EXPECT_EQ(video.WallClockUs(1000000), 500 * kSecondUs);
  EXPECT_EQ(audio.WallClockUs(7), (500 * kSecondUs) + 250000);
  EXPECT_EQ(audio.WallClockUs(7 + 12000), video.WallClockUs(1000000 + 45000));
}

TEST(RtcpClockRecoveryTest, UsesTheLatestReportAndRejectsEmptyOnes) {
  RtcpClockRecovery clock(1000);
  EXPECT_EQ(clock.ObserveSenderReport(Report(0, 0, 5)),
            ClockObservation::kRejected);
  EXPECT_FALSE(clock.Locked());
  clock.ObserveSenderReport(Report(10, 0, 0));
  clock.ObserveSenderReport(Report(20, 0, 10000));
  EXPECT_EQ(clock.WallClockUs(11000), 21 * kSecondUs);
  EXPECT_EQ(clock.Discontinuities(), 0U);
}

TEST(RtcpClockRecoveryTest, KeepsMediaTimeContinuousAcrossAWallClockJump) {
  RtcpClockRecovery clock(1000);
  clock.ObserveSenderReport(Report(10, 0, 0));
  clock.ObserveSenderReport(Report(11, 0, 1000));
  EXPECT_EQ(clock.ObserveSenderReport(Report(100000, 0, 2000)),
            ClockObservation::kDiscontinuity);
  EXPECT_EQ(clock.Discontinuities(), 1U);
  EXPECT_EQ(clock.MediaTimeUs(2000), 2 * kSecondUs);
  EXPECT_EQ(clock.MediaTimeUs(3000), 3 * kSecondUs);
}

TEST(RtcpClockRecoveryTest, ResetForgetsTheReference) {
  RtcpClockRecovery clock(0);
  clock.ObserveSenderReport(Report(10, 0, 0));
  EXPECT_TRUE(clock.WallClockUs(1).has_value());
  clock.Reset();
  EXPECT_FALSE(clock.Locked());
  EXPECT_FALSE(clock.MediaTimeUs(1).has_value());
}

}
}
