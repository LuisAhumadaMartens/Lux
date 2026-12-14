#include "penumbra/protocol/rtp_track_receiver.h"

#include <cstdint>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtp_depacketiser.h"

namespace penumbra::protocol {
namespace {

void PutU32(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 24));
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

std::vector<uint8_t> Rtp(uint8_t payload_type, bool marker, uint16_t sequence,
                         uint32_t timestamp,
                         const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> packet = {
      0x80, static_cast<uint8_t>(payload_type | (marker ? 0x80 : 0)),
      static_cast<uint8_t>(sequence >> 8), static_cast<uint8_t>(sequence)};
  PutU32(packet, timestamp);
  PutU32(packet, 0x1234);
  packet.insert(packet.end(), payload.begin(), payload.end());
  return packet;
}

std::vector<uint8_t> SenderReport(uint32_t ntp_seconds,
                                  uint32_t rtp_timestamp) {
  std::vector<uint8_t> packet = {0x80, 200, 0, 6};
  PutU32(packet, 0x1234);
  PutU32(packet, ntp_seconds);
  PutU32(packet, 0);
  PutU32(packet, rtp_timestamp);
  PutU32(packet, 0);
  PutU32(packet, 0);
  return packet;
}

RtpPayloadFormat H264() {
  RtpPayloadFormat format;
  format.codec = PayloadCodec::kH264;
  format.payload_type = 96;
  format.clock_rate = 90000;
  return format;
}

RtpPayloadFormat Aac() {
  RtpPayloadFormat format;
  format.codec = PayloadCodec::kAac;
  format.payload_type = 97;
  format.clock_rate = 48000;
  return format;
}

JitterBufferConfig Config() {
  JitterBufferConfig config;
  config.reorder_window_us = 100000;
  return config;
}

TEST(RtpTrackReceiverTest, RestoresOrderAndMapsTimestamps) {
  RtpTrackReceiver receiver(H264(), Config());
  receiver.OnRtp(Rtp(96, true, 10, 90000, {0x65, 1}), 0);
  receiver.OnRtp(Rtp(96, true, 12, 180000, {0x41, 3}), 1000);
  receiver.OnRtp(Rtp(96, true, 11, 135000, {0x41, 2}), 2000);
  const auto units = receiver.Poll(3000);
  ASSERT_EQ(units.size(), 3U);
  EXPECT_EQ(units[0].track_time_us, 0);
  EXPECT_TRUE(units[0].unit.key_frame);
  EXPECT_EQ(units[1].track_time_us, 500000);
  EXPECT_EQ(units[2].track_time_us, 1000000);
  EXPECT_FALSE(units[2].wall_clock_us.has_value());
  EXPECT_FALSE(receiver.Synchronised());
  EXPECT_EQ(receiver.Stats().jitter.reordered, 1U);
}

TEST(RtpTrackReceiverTest, ReportsLossAsADiscontinuity) {
  RtpTrackReceiver receiver(H264(), Config());
  receiver.OnRtp(Rtp(96, true, 1, 1000, {0x41, 1}), 0);
  receiver.OnRtp(Rtp(96, true, 3, 3000, {0x41, 3}), 1000);
  EXPECT_EQ(receiver.Poll(2000).size(), 1U);
  ASSERT_TRUE(receiver.NextDeadlineUs().has_value());
  const auto units = receiver.Poll(*receiver.NextDeadlineUs());
  ASSERT_EQ(units.size(), 1U);
  EXPECT_TRUE(units[0].unit.discontinuity);
  EXPECT_EQ(receiver.Stats().jitter.lost, 1U);
}

TEST(RtpTrackReceiverTest, SenderReportsAlignAudioAndVideo) {
  RtpTrackReceiver video(H264(), Config());
  RtpTrackReceiver audio(Aac(), Config());
  video.OnRtcp(SenderReport(4000000000U, 90000), 0);
  audio.OnRtcp(SenderReport(4000000000U, 48000), 0);
  EXPECT_TRUE(video.Synchronised());
  EXPECT_TRUE(audio.Synchronised());
  video.OnRtp(Rtp(96, true, 1, 90000 + 45000, {0x41, 1}), 0);
  audio.OnRtp(Rtp(97, true, 1, 48000 + 24000, {0x00, 0x10, 0x00, 0x08, 7}), 0);
  const auto video_units = video.Poll(1);
  const auto audio_units = audio.Poll(1);
  ASSERT_EQ(video_units.size(), 1U);
  ASSERT_EQ(audio_units.size(), 1U);
  ASSERT_TRUE(video_units[0].wall_clock_us.has_value());
  ASSERT_TRUE(audio_units[0].wall_clock_us.has_value());
  EXPECT_EQ(*video_units[0].wall_clock_us, *audio_units[0].wall_clock_us);
  EXPECT_EQ(video.Stats().sender_reports, 1U);
}

TEST(RtpTrackReceiverTest, ReportsReceptionForTheSendingSource) {
  RtpTrackReceiver receiver(H264(), Config());
  EXPECT_FALSE(receiver.ReceiverReportBlock(0).has_value());
  receiver.OnRtp(Rtp(96, true, 10, 900, {0x41, 1}), 0);
  receiver.OnRtp(Rtp(96, true, 11, 1800, {0x41, 2}), 10000);
  receiver.OnRtp(Rtp(96, true, 13, 3600, {0x41, 3}), 30000);
  receiver.OnRtp(Rtp(100, true, 14, 4500, {0x41, 4}), 40000);
  receiver.OnRtcp(SenderReport(4000000000U, 3600), 30000);
  const auto block = receiver.ReceiverReportBlock(1030000);
  ASSERT_TRUE(block.has_value());
  EXPECT_EQ(block->ssrc, 0x1234U);
  EXPECT_EQ(block->extended_highest_sequence, 13U);
  EXPECT_EQ(block->cumulative_lost, 1);
  EXPECT_EQ(block->fraction_lost, 85);
  EXPECT_EQ(block->last_sender_report, 4000000000U << 16);
  EXPECT_EQ(block->delay_since_last_sender_report, 65536U);
}

TEST(RtpTrackReceiverTest, RejectsForeignPayloadTypesAndGarbage) {
  RtpTrackReceiver receiver(H264(), Config());
  receiver.OnRtp(Rtp(100, true, 1, 1, {0x41, 1}), 0);
  receiver.OnRtp(std::vector<uint8_t>{1, 2, 3}, 0);
  receiver.OnRtcp(std::vector<uint8_t>{1, 2, 3}, 0);
  EXPECT_TRUE(receiver.Poll(1000000).empty());
  EXPECT_EQ(receiver.Stats().rejected_packets, 2U);
  EXPECT_EQ(receiver.Stats().rtp_packets, 0U);
}

TEST(RtpTrackReceiverTest, FlushReleasesWaitingAndPendingUnits) {
  RtpTrackReceiver receiver(H264(), Config());
  receiver.OnRtp(Rtp(96, false, 1, 1000, {0x41, 1}), 0);
  receiver.OnRtp(Rtp(96, false, 3, 2000, {0x41, 3}), 0);
  const auto units = receiver.Flush();
  EXPECT_EQ(units.size(), 2U);
}

TEST(RtpTrackReceiverTest, TrackTimeSurvivesTimestampWrap) {
  RtpTrackReceiver receiver(H264(), Config());
  receiver.OnRtp(Rtp(96, true, 1, 0xFFFFFFFFU - 89999U, {0x41, 1}), 0);
  receiver.OnRtp(Rtp(96, true, 2, 90000U, {0x41, 2}), 1);
  const auto units = receiver.Poll(2);
  ASSERT_EQ(units.size(), 2U);
  EXPECT_EQ(units[1].track_time_us, 2000000);
}

}
}
