#include "penumbra/protocol/rtcp_receiver_report.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {
namespace {

using ::testing::ElementsAreArray;

constexpr uint32_t kSource = 0xA1B2C3D4;
constexpr uint32_t kVideoClock = 90000;

void Feed(RtpReceptionStatistics& stats, uint16_t first, int count,
          int64_t start_us = 0) {
  for (int i = 0; i < count; ++i) {
    const auto sequence = static_cast<uint16_t>(first + i);
    EXPECT_EQ(stats.OnPacket(kSource, sequence, static_cast<uint32_t>(3000 * i),
                             start_us + (int64_t{33333} * i)),
              i != 0);
  }
}

TEST(RtpReceptionStatisticsTest, NoBlockUntilTheSourceLeavesProbation) {
  RtpReceptionStatistics stats(kVideoClock);
  EXPECT_FALSE(stats.MakeReportBlock(0).has_value());
  EXPECT_FALSE(stats.OnPacket(kSource, 100, 0, 0));
  EXPECT_FALSE(stats.MakeReportBlock(0).has_value());
  EXPECT_TRUE(stats.OnPacket(kSource, 101, 3000, 33333));
  const auto block = stats.MakeReportBlock(33333);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->ssrc, kSource);
  EXPECT_EQ(block->extended_highest_sequence, 101U);
  EXPECT_EQ(block->cumulative_lost, 0);
  EXPECT_EQ(block->fraction_lost, 0);
  EXPECT_EQ(block->last_sender_report, 0U);
  EXPECT_EQ(block->delay_since_last_sender_report, 0U);
}

TEST(RtpReceptionStatisticsTest, AnOutOfOrderStartRestartsProbation) {
  RtpReceptionStatistics stats(kVideoClock);
  EXPECT_FALSE(stats.OnPacket(kSource, 100, 0, 0));
  EXPECT_FALSE(stats.OnPacket(kSource, 105, 0, 0));
  EXPECT_FALSE(stats.MakeReportBlock(0).has_value());
  EXPECT_TRUE(stats.OnPacket(kSource, 106, 0, 0));
  ASSERT_TRUE(stats.MakeReportBlock(0).has_value());
}

TEST(RtpReceptionStatisticsTest, FractionLostCoversOnlyTheLastInterval) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 11);
  for (uint16_t sequence = 11; sequence <= 20; sequence += 2) {
    EXPECT_TRUE(stats.OnPacket(kSource, sequence, 0, 0));
  }
  auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->extended_highest_sequence, 19U);
  EXPECT_EQ(block->cumulative_lost, 4);
  EXPECT_EQ(block->fraction_lost, (4 * 256) / 19);
  for (uint16_t sequence = 20; sequence < 30; ++sequence) {
    EXPECT_TRUE(stats.OnPacket(kSource, sequence, 0, 0));
  }
  block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->cumulative_lost, 4);
  EXPECT_EQ(block->fraction_lost, 0);
}

TEST(RtpReceptionStatisticsTest, DuplicatesCanMakeLossNegative) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 4);
  EXPECT_TRUE(stats.OnPacket(kSource, 2, 0, 0));
  EXPECT_TRUE(stats.OnPacket(kSource, 3, 0, 0));
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->cumulative_lost, -2);
  EXPECT_EQ(block->fraction_lost, 0);
}

TEST(RtpReceptionStatisticsTest, TheSequenceWrapCountsACycle) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 65533, 6);
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->extended_highest_sequence, (1U << 16) + 2);
  EXPECT_EQ(block->cumulative_lost, 0);
}

TEST(RtpReceptionStatisticsTest, ALargeJumpNeedsTwoPacketsToResync) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 3);
  EXPECT_FALSE(stats.OnPacket(kSource, 40000, 0, 0));
  EXPECT_TRUE(stats.OnPacket(kSource, 40001, 0, 0));
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->extended_highest_sequence, 40001U);
  EXPECT_EQ(block->cumulative_lost, 0);
}

TEST(RtpReceptionStatisticsTest, ANewSourceStartsAgain) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 5);
  EXPECT_FALSE(stats.OnPacket(0x55, 900, 0, 0));
  EXPECT_FALSE(stats.MakeReportBlock(0).has_value());
  EXPECT_TRUE(stats.OnPacket(0x55, 901, 0, 0));
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->ssrc, 0x55U);
  EXPECT_EQ(block->extended_highest_sequence, 901U);
}

TEST(RtpReceptionStatisticsTest, EvenPacingHasNoJitter) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 50);
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_LE(block->jitter, 1U);
}

TEST(RtpReceptionStatisticsTest, JitterFollowsTheRfcEstimator) {
  RtpReceptionStatistics stats(kVideoClock);
  const std::vector<int64_t> late_us = {0, 0, 10000, 0, 20000, 0, 5000, 0};
  double expected = 0;
  int64_t previous_transit = 0;
  for (std::size_t i = 0; i < late_us.size(); ++i) {
    const int64_t arrival_us = (static_cast<int64_t>(i) * 100000) + late_us[i];
    const auto timestamp = static_cast<uint32_t>(i * 9000);
    static_cast<void>(stats.OnPacket(kSource, static_cast<uint16_t>(i),
                                     timestamp, arrival_us));
    const int64_t transit = (arrival_us * 9 / 100) - timestamp;
    if (i >= 2) {
      expected += (static_cast<double>(std::abs(transit - previous_transit)) -
                   expected) /
                  16.0;
    }
    previous_transit = transit;
  }
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->jitter, static_cast<uint32_t>(expected));
  EXPECT_GT(block->jitter, 0U);
}

TEST(RtpReceptionStatisticsTest, SenderReportTimingFillsLsrAndDlsr) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 3);
  RtcpSenderReport report;
  report.ssrc = kSource;
  report.ntp_seconds = 0x12345678;
  report.ntp_fraction = 0x9ABCDEF0;
  stats.OnSenderReport(report, 1000000);
  RtcpSenderReport other = report;
  other.ssrc = 0x99;
  other.ntp_seconds = 1;
  stats.OnSenderReport(other, 1200000);
  const auto block = stats.MakeReportBlock(3500000);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->last_sender_report, 0x56789ABCU);
  EXPECT_EQ(block->delay_since_last_sender_report, 5U * 32768U);
}

TEST(RtpReceptionStatisticsTest, CumulativeLossIsClampedTo24Bits) {
  RtpReceptionStatistics stats(kVideoClock);
  Feed(stats, 0, 2);
  uint16_t sequence = 1;
  for (int i = 0; i < 3000; ++i) {
    sequence = static_cast<uint16_t>(sequence + 2999);
    static_cast<void>(stats.OnPacket(kSource, sequence, 0, 0));
  }
  const auto block = stats.MakeReportBlock(0);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->cumulative_lost, 0x7FFFFF);
}

TEST(SerialiseReceiverReportTest, WritesTheRfcLayout) {
  RtcpReportBlock block;
  block.ssrc = 0x01020304;
  block.fraction_lost = 0x40;
  block.cumulative_lost = -2;
  block.extended_highest_sequence = 0x00010005;
  block.jitter = 0x11;
  block.last_sender_report = 0xAABBCCDD;
  block.delay_since_last_sender_report = 0x00020000;
  const std::vector<RtcpReportBlock> blocks = {block};
  const std::vector<uint8_t> bytes =
      SerialiseReceiverReport(0xCAFEBABE, blocks, "lux");
  const std::vector<uint8_t> expected = {
      0x81, 201,  0x00, 0x07, 0xCA, 0xFE, 0xBA, 0xBE, 0x01, 0x02, 0x03, 0x04,
      0x40, 0xFF, 0xFF, 0xFE, 0x00, 0x01, 0x00, 0x05, 0x00, 0x00, 0x00, 0x11,
      0xAA, 0xBB, 0xCC, 0xDD, 0x00, 0x02, 0x00, 0x00, 0x81, 202,  0x00, 0x03,
      0xCA, 0xFE, 0xBA, 0xBE, 0x01, 0x03, 'l',  'u',  'x',  0x00, 0x00, 0x00};
  EXPECT_THAT(bytes, ElementsAreArray(expected));
  const std::optional<RtcpSummary> summary = ParseRtcpCompound(bytes);
  ASSERT_TRUE(summary.has_value());
  EXPECT_EQ(summary->packet_count, 2U);
  EXPECT_FALSE(summary->truncated);
}

TEST(SerialiseReceiverReportTest, AnEmptyReportStillCarriesTheCname) {
  const std::vector<uint8_t> bytes = SerialiseReceiverReport(7, {}, "ab");
  const std::vector<uint8_t> expected = {0x80, 201, 0x00, 0x01, 0, 0, 0, 7,
                                         0x81, 202, 0x00, 0x03, 0, 0, 0, 7,
                                         1,    2,   'a',  'b',  0, 0, 0, 0};
  EXPECT_THAT(bytes, ElementsAreArray(expected));
}

TEST(SerialiseReceiverReportTest, BlocksAndCnameAreBounded) {
  const std::vector<RtcpReportBlock> blocks(40);
  const std::string cname(300, 'c');
  const std::vector<uint8_t> bytes = SerialiseReceiverReport(1, blocks, cname);
  EXPECT_EQ(bytes[0], 0x80 | 31);
  const std::size_t receiver_report = 8 + (24 * 31);
  ASSERT_GT(bytes.size(), receiver_report + 9);
  EXPECT_EQ(bytes[receiver_report + 9], 255);
  EXPECT_EQ(bytes.size() % 4, 0U);
  const std::optional<RtcpSummary> summary = ParseRtcpCompound(bytes);
  ASSERT_TRUE(summary.has_value());
  EXPECT_EQ(summary->packet_count, 2U);
  EXPECT_FALSE(summary->truncated);
}

TEST(RtcpReceiverIntervalTest, UsesTheMinimumWithoutABandwidth) {
  RtcpIntervalInputs inputs;
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.5), 4104147);
  inputs.initial = true;
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.5), 2052073);
  inputs.initial = false;
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.0), 2052073);
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 1.0), 6156220);
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 7.0), 6156220);
}

TEST(RtcpReceiverIntervalTest, ManyReceiversOnALowBandwidthStretchIt) {
  RtcpIntervalInputs inputs;
  inputs.session_bandwidth_bps = 64000;
  inputs.members = 101;
  inputs.senders = 1;
  inputs.average_packet_size_bytes = 100;
  const double seconds = 100.0 * 100.0 / (64000.0 / 8.0 * 0.05 * 0.75);
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.5),
            static_cast<int64_t>(std::llround(seconds / 1.21828 * 1000000)));
  inputs.session_bandwidth_bps = 10000000;
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.5), 4104147);
}

TEST(RtcpReceiverIntervalTest, ManySendersShareTheWholeBandwidth) {
  RtcpIntervalInputs inputs;
  inputs.session_bandwidth_bps = 8000;
  inputs.members = 4;
  inputs.senders = 2;
  inputs.average_packet_size_bytes = 100;
  const double seconds = 100.0 * 4 / (8000.0 / 8.0 * 0.05);
  EXPECT_EQ(RtcpReceiverIntervalUs(inputs, 0.5),
            static_cast<int64_t>(std::llround(seconds / 1.21828 * 1000000)));
}

}
}
