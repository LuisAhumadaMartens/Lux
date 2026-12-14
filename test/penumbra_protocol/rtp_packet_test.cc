#include "penumbra/protocol/rtp_packet.h"

#include <cstdint>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

std::vector<uint8_t> RtpHeader(uint8_t first, uint8_t second, uint16_t sequence,
                               uint32_t timestamp, uint32_t ssrc) {
  return {first,
          second,
          static_cast<uint8_t>(sequence >> 8),
          static_cast<uint8_t>(sequence),
          static_cast<uint8_t>(timestamp >> 24),
          static_cast<uint8_t>(timestamp >> 16),
          static_cast<uint8_t>(timestamp >> 8),
          static_cast<uint8_t>(timestamp),
          static_cast<uint8_t>(ssrc >> 24),
          static_cast<uint8_t>(ssrc >> 16),
          static_cast<uint8_t>(ssrc >> 8),
          static_cast<uint8_t>(ssrc)};
}

void Append(std::vector<uint8_t>& bytes, std::vector<uint8_t> more) {
  bytes.insert(bytes.end(), more.begin(), more.end());
}

std::vector<uint8_t> SenderReport(uint32_t ssrc, uint32_t ntp_seconds,
                                  uint32_t ntp_fraction,
                                  uint32_t rtp_timestamp) {
  std::vector<uint8_t> bytes = {0x80, 200, 0, 6};
  for (const uint32_t value : {ssrc, ntp_seconds, ntp_fraction, rtp_timestamp,
                               uint32_t{10}, uint32_t{1000}}) {
    bytes.push_back(static_cast<uint8_t>(value >> 24));
    bytes.push_back(static_cast<uint8_t>(value >> 16));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
    bytes.push_back(static_cast<uint8_t>(value));
  }
  return bytes;
}

TEST(RtpPacketTest, ParsesTheFixedHeaderAndPayload) {
  std::vector<uint8_t> bytes =
      RtpHeader(0x80, 0xE1, 0xABCD, 0x01020304, 0x0A0B0C0D);
  Append(bytes, {1, 2, 3});
  const auto packet = ParseRtpPacket(bytes);
  ASSERT_TRUE(packet.has_value());
  EXPECT_EQ(packet->payload_type, 97);
  EXPECT_TRUE(packet->marker);
  EXPECT_EQ(packet->sequence, 0xABCD);
  EXPECT_EQ(packet->timestamp, 0x01020304U);
  EXPECT_EQ(packet->ssrc, 0x0A0B0C0DU);
  ASSERT_EQ(packet->payload.size(), 3U);
  EXPECT_EQ(packet->payload[2], 3);
}

TEST(RtpPacketTest, SkipsContributingSourcesAndHeaderExtensions) {
  std::vector<uint8_t> bytes = RtpHeader(0x92, 33, 1, 2, 3);
  Append(bytes, {0, 0, 0, 1, 0, 0, 0, 2});
  Append(bytes, {0xBE, 0xDE, 0, 1, 9, 9, 9, 9});
  Append(bytes, {7, 8});
  const auto packet = ParseRtpPacket(bytes);
  ASSERT_TRUE(packet.has_value());
  EXPECT_FALSE(packet->marker);
  EXPECT_EQ(packet->payload_type, 33);
  ASSERT_EQ(packet->payload.size(), 2U);
  EXPECT_EQ(packet->payload[0], 7);
}

TEST(RtpPacketTest, RemovesPadding) {
  std::vector<uint8_t> bytes = RtpHeader(0xA0, 96, 1, 2, 3);
  Append(bytes, {5, 6, 0, 0, 3});
  const auto packet = ParseRtpPacket(bytes);
  ASSERT_TRUE(packet.has_value());
  ASSERT_EQ(packet->payload.size(), 2U);
  EXPECT_EQ(packet->payload[1], 6);
}

TEST(RtpPacketTest, AcceptsAnEmptyPayload) {
  const auto packet = ParseRtpPacket(RtpHeader(0x80, 96, 1, 2, 3));
  ASSERT_TRUE(packet.has_value());
  EXPECT_TRUE(packet->payload.empty());
}

TEST(RtpPacketTest, RejectsMalformedPackets) {
  EXPECT_FALSE(ParseRtpPacket({}).has_value());
  EXPECT_FALSE(ParseRtpPacket(std::vector<uint8_t>(11, 0x80)).has_value());
  EXPECT_FALSE(ParseRtpPacket(RtpHeader(0x40, 96, 1, 2, 3)).has_value());
  EXPECT_FALSE(ParseRtpPacket(RtpHeader(0x83, 96, 1, 2, 3)).has_value());
  EXPECT_FALSE(ParseRtpPacket(RtpHeader(0x90, 96, 1, 2, 3)).has_value());
  std::vector<uint8_t> extension = RtpHeader(0x90, 96, 1, 2, 3);
  Append(extension, {0, 0, 0, 4, 1, 2});
  EXPECT_FALSE(ParseRtpPacket(extension).has_value());
  std::vector<uint8_t> zero_padding = RtpHeader(0xA0, 96, 1, 2, 3);
  Append(zero_padding, {1, 0});
  EXPECT_FALSE(ParseRtpPacket(zero_padding).has_value());
  std::vector<uint8_t> long_padding = RtpHeader(0xA0, 96, 1, 2, 3);
  Append(long_padding, {1, 9});
  EXPECT_FALSE(ParseRtpPacket(long_padding).has_value());
}

TEST(RtcpPacketTest, ParsesASenderReport) {
  const auto summary = ParseRtcpCompound(
      SenderReport(0x11223344, 3900000000U, 0x80000000U, 9000));
  ASSERT_TRUE(summary.has_value());
  ASSERT_EQ(summary->sender_reports.size(), 1U);
  const RtcpSenderReport& report = summary->sender_reports[0];
  EXPECT_EQ(report.ssrc, 0x11223344U);
  EXPECT_EQ(report.ntp_seconds, 3900000000U);
  EXPECT_EQ(report.ntp_fraction, 0x80000000U);
  EXPECT_EQ(report.rtp_timestamp, 9000U);
  EXPECT_EQ(report.packet_count, 10U);
  EXPECT_EQ(report.octet_count, 1000U);
  EXPECT_FALSE(summary->truncated);
  EXPECT_FALSE(summary->goodbye);
}

TEST(RtcpPacketTest, WalksACompoundPacket) {
  std::vector<uint8_t> bytes = SenderReport(1, 5, 6, 7);
  Append(bytes, {0x81, 202, 0, 2, 0, 0, 0, 1, 1, 0, 0, 0});
  Append(bytes, {0x81, 203, 0, 1, 0, 0, 0, 1});
  const auto summary = ParseRtcpCompound(bytes);
  ASSERT_TRUE(summary.has_value());
  EXPECT_EQ(summary->packet_count, 3U);
  EXPECT_EQ(summary->sender_reports.size(), 1U);
  EXPECT_TRUE(summary->goodbye);
  EXPECT_FALSE(summary->truncated);
}

TEST(RtcpPacketTest, ReportsTruncationAfterTheFirstValidPacket) {
  std::vector<uint8_t> bytes = SenderReport(1, 5, 6, 7);
  Append(bytes, {0x81, 202, 0, 9, 0, 0});
  const auto summary = ParseRtcpCompound(bytes);
  ASSERT_TRUE(summary.has_value());
  EXPECT_EQ(summary->packet_count, 1U);
  EXPECT_TRUE(summary->truncated);
}

TEST(RtcpPacketTest, RejectsPacketsThatAreNotRtcp) {
  EXPECT_FALSE(ParseRtcpCompound({}).has_value());
  EXPECT_FALSE(
      ParseRtcpCompound(std::vector<uint8_t>{0x80, 96, 0, 0}).has_value());
  EXPECT_FALSE(
      ParseRtcpCompound(std::vector<uint8_t>{0x40, 200, 0, 0}).has_value());
  EXPECT_FALSE(ParseRtcpCompound(std::vector<uint8_t>{0x80, 200, 0xFF, 0xFF})
                   .has_value());
}

TEST(RtcpPacketTest, IgnoresAShortSenderReportBody) {
  const std::vector<uint8_t> bytes = {0x80, 200, 0, 1, 0, 0, 0, 1};
  const auto summary = ParseRtcpCompound(bytes);
  ASSERT_TRUE(summary.has_value());
  EXPECT_TRUE(summary->sender_reports.empty());
  EXPECT_EQ(summary->packet_count, 1U);
}

}
}
