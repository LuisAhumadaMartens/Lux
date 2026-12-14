#include "penumbra/protocol/rtp_depacketiser.h"

#include <cstdint>
#include <memory>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/protocol/rtp_packet.h"
#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {
namespace {

RtpPacketView Packet(const std::vector<uint8_t>& payload, uint32_t timestamp,
                     bool marker, uint16_t sequence = 0) {
  RtpPacketView packet;
  packet.payload_type = 96;
  packet.marker = marker;
  packet.sequence = sequence;
  packet.timestamp = timestamp;
  packet.payload = payload;
  return packet;
}

std::unique_ptr<RtpDepacketiser> Make(PayloadCodec codec) {
  RtpPayloadFormat format;
  format.codec = codec;
  return CreateDepacketiser(format);
}

TEST(H264DepacketiserTest, EmitsSingleNalUnitsPerAccessUnit) {
  auto depacketiser = Make(PayloadCodec::kH264);
  const std::vector<uint8_t> sps = {0x67, 1, 2};
  const std::vector<uint8_t> idr = {0x65, 9, 9, 9};
  depacketiser->Push(Packet(sps, 9000, false), 0);
  depacketiser->Push(Packet(idr, 9000, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].parts, (std::vector<std::vector<uint8_t>>{sps, idr}));
  EXPECT_TRUE(units[0].key_frame);
  EXPECT_EQ(units[0].rtp_timestamp, 9000U);
  EXPECT_FALSE(units[0].damaged);
  EXPECT_FALSE(units[0].discontinuity);
}

TEST(H264DepacketiserTest, TimestampChangeClosesAnAccessUnitWithoutMarker) {
  auto depacketiser = Make(PayloadCodec::kH264);
  depacketiser->Push(Packet({0x41, 1}, 100, false), 0);
  EXPECT_TRUE(depacketiser->TakeUnits().empty());
  depacketiser->Push(Packet({0x41, 2}, 200, false), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].rtp_timestamp, 100U);
  EXPECT_FALSE(units[0].key_frame);
  depacketiser->Flush();
  EXPECT_EQ(depacketiser->TakeUnits().size(), 1U);
}

TEST(H264DepacketiserTest, UnpacksAggregationPackets) {
  auto depacketiser = Make(PayloadCodec::kH264);
  const std::vector<uint8_t> payload = {24, 0, 2, 0x67, 7, 0, 3, 0x68, 8, 8};
  depacketiser->Push(Packet(payload, 1, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  ASSERT_EQ(units[0].parts.size(), 2U);
  EXPECT_EQ(units[0].parts[0], (std::vector<uint8_t>{0x67, 7}));
  EXPECT_EQ(units[0].parts[1], (std::vector<uint8_t>{0x68, 8, 8}));
}

TEST(H264DepacketiserTest, ReassemblesFragmentationUnits) {
  auto depacketiser = Make(PayloadCodec::kH264);
  depacketiser->Push(Packet({0x7C, 0x85, 1, 2}, 5, false), 0);
  depacketiser->Push(Packet({0x7C, 0x05, 3, 4}, 5, false), 0);
  depacketiser->Push(Packet({0x7C, 0x45, 5}, 5, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  ASSERT_EQ(units[0].parts.size(), 1U);
  EXPECT_EQ(units[0].parts[0], (std::vector<uint8_t>{0x65, 1, 2, 3, 4, 5}));
  EXPECT_TRUE(units[0].key_frame);
}

TEST(H264DepacketiserTest, LossInsideAFragmentMarksTheUnitDamaged) {
  auto depacketiser = Make(PayloadCodec::kH264);
  depacketiser->Push(Packet({0x7C, 0x85, 1}, 5, false), 0);
  depacketiser->Push(Packet({0x7C, 0x45, 5}, 5, true), 2);
  const auto units = depacketiser->TakeUnits();
  EXPECT_TRUE(units.empty());
  depacketiser->Push(Packet({0x41, 1}, 6, true), 0);
  const auto next = depacketiser->TakeUnits();
  ASSERT_EQ(next.size(), 1U);
  EXPECT_TRUE(next[0].discontinuity);
  EXPECT_FALSE(next[0].damaged);
  EXPECT_EQ(depacketiser->Stats().dropped_packets, 1U);
}

TEST(H264DepacketiserTest, LossWithinAnAccessUnitFlagsDamage) {
  auto depacketiser = Make(PayloadCodec::kH264);
  depacketiser->Push(Packet({0x41, 1}, 5, false), 0);
  depacketiser->Push(Packet({0x41, 2}, 5, true), 1);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_TRUE(units[0].damaged);
  EXPECT_TRUE(units[0].discontinuity);
  EXPECT_EQ(depacketiser->Stats().damaged_units, 1U);
}

TEST(H264DepacketiserTest, CountsUnsupportedPackets) {
  auto depacketiser = Make(PayloadCodec::kH264);
  depacketiser->Push(Packet({25, 0, 0}, 1, true), 0);
  depacketiser->Push(Packet({}, 2, true), 0);
  depacketiser->Push(Packet({0x7C, 0x05, 1}, 3, true), 0);
  EXPECT_TRUE(depacketiser->TakeUnits().empty());
  EXPECT_EQ(depacketiser->Stats().unsupported_packets, 2U);
  EXPECT_EQ(depacketiser->Stats().dropped_packets, 1U);
}

TEST(H265DepacketiserTest, KeyFrameDetectionAndSingleNal) {
  auto depacketiser = Make(PayloadCodec::kH265);
  depacketiser->Push(Packet({0x40, 0x01, 5}, 7, false), 0);
  depacketiser->Push(Packet({0x26, 0x01, 6, 6}, 7, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].parts.size(), 2U);
  EXPECT_TRUE(units[0].key_frame);
}

TEST(H265DepacketiserTest, UnpacksAggregationPackets) {
  auto depacketiser = Make(PayloadCodec::kH265);
  const std::vector<uint8_t> payload = {0x60, 0x01, 0, 3,    0x40, 0x01,
                                        1,    0,    3, 0x42, 0x01, 2};
  depacketiser->Push(Packet(payload, 1, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  ASSERT_EQ(units[0].parts.size(), 2U);
  EXPECT_EQ(units[0].parts[1], (std::vector<uint8_t>{0x42, 0x01, 2}));
}

TEST(H265DepacketiserTest, ReassemblesFragmentationUnits) {
  auto depacketiser = Make(PayloadCodec::kH265);
  depacketiser->Push(Packet({0x62, 0x01, 0x93, 1, 2}, 1, false), 0);
  depacketiser->Push(Packet({0x62, 0x01, 0x13, 3}, 1, false), 0);
  depacketiser->Push(Packet({0x62, 0x01, 0x53, 4}, 1, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].parts[0], (std::vector<uint8_t>{0x26, 0x01, 1, 2, 3, 4}));
  EXPECT_TRUE(units[0].key_frame);
}

TEST(H265DepacketiserTest, FragmentWithoutStartIsDropped) {
  auto depacketiser = Make(PayloadCodec::kH265);
  depacketiser->Push(Packet({0x62, 0x01, 0x53, 4}, 1, true), 0);
  EXPECT_TRUE(depacketiser->TakeUnits().empty());
  EXPECT_EQ(depacketiser->Stats().dropped_packets, 1U);
}

std::unique_ptr<RtpDepacketiser> MakeAac() {
  RtpPayloadFormat format;
  format.codec = PayloadCodec::kAac;
  return CreateDepacketiser(format);
}

TEST(AacDepacketiserTest, SplitsAccessUnitsAndAdvancesTheTimestamp) {
  auto depacketiser = MakeAac();
  std::vector<uint8_t> payload = {0x00, 0x20, 0x00, 0x18, 0x00, 0x10};
  payload.insert(payload.end(), {1, 2, 3, 4, 5, 6, 7, 8});
  depacketiser->Push(Packet(payload, 48000, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 2U);
  EXPECT_EQ(units[0].parts[0], (std::vector<uint8_t>{1, 2, 3}));
  EXPECT_EQ(units[0].rtp_timestamp, 48000U);
  EXPECT_EQ(units[1].parts[0], (std::vector<uint8_t>{4, 5}));
  EXPECT_EQ(units[1].rtp_timestamp, 48000U + 1024U);
}

TEST(AacDepacketiserTest, ReassemblesAFragmentedAccessUnit) {
  auto depacketiser = MakeAac();
  const std::vector<uint8_t> first = {0x00, 0x10, 0x00, 0x30, 1, 2, 3};
  const std::vector<uint8_t> second = {0x00, 0x10, 0x00, 0x30, 4, 5, 6};
  depacketiser->Push(Packet(first, 100, false), 0);
  EXPECT_TRUE(depacketiser->TakeUnits().empty());
  depacketiser->Push(Packet(second, 100, true), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].parts[0], (std::vector<uint8_t>{1, 2, 3, 4, 5, 6}));
}

TEST(AacDepacketiserTest, DropsAnIncompleteFragment) {
  auto depacketiser = MakeAac();
  depacketiser->Push(Packet({0x00, 0x10, 0x00, 0x30, 1, 2, 3}, 100, false), 0);
  depacketiser->Push(Packet({0x00, 0x10, 0x00, 0x30, 4, 5, 6}, 100, true), 1);
  const auto units = depacketiser->TakeUnits();
  EXPECT_TRUE(units.empty());
  EXPECT_GE(depacketiser->Stats().dropped_packets, 1U);
}

TEST(AacDepacketiserTest, RejectsTruncatedHeaders) {
  auto depacketiser = MakeAac();
  depacketiser->Push(Packet({0x00}, 1, true), 0);
  depacketiser->Push(Packet({0x01, 0x00, 0x00}, 1, true), 0);
  depacketiser->Push(Packet({0x00, 0x10, 0x00, 0x50, 1}, 1, true), 0);
  EXPECT_TRUE(depacketiser->TakeUnits().empty());
  EXPECT_GE(depacketiser->Stats().unsupported_packets, 2U);
}

TEST(AacDepacketiserTest, MarksTheFirstUnitAfterLossAsADiscontinuity) {
  auto depacketiser = MakeAac();
  depacketiser->Push(Packet({0x00, 0x10, 0x00, 0x08, 1}, 1, true), 3);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_TRUE(units[0].discontinuity);
}

TEST(MpegTsDepacketiserTest, PassesWholeTransportPackets) {
  auto depacketiser = Make(PayloadCodec::kMpegTs);
  depacketiser->Push(Packet(std::vector<uint8_t>(376, 0x47), 1, false), 0);
  depacketiser->Push(Packet(std::vector<uint8_t>(100, 0x47), 2, false), 0);
  const auto units = depacketiser->TakeUnits();
  ASSERT_EQ(units.size(), 1U);
  EXPECT_EQ(units[0].parts[0].size(), 376U);
  EXPECT_EQ(depacketiser->Stats().unsupported_packets, 1U);
}

SdpMedia MediaFrom(const char* text) { return ParseSdp(text)->media[0]; }

TEST(DescribeRtpPayloadTest, ReadsH264ParameterSets) {
  const SdpMedia media = MediaFrom(
      "v=0\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n"
      "a=fmtp:96 "
      "packetization-mode=1;sprop-parameter-sets=Z0IAH5WoFAFuQA==,aM48gA=="
      "\r\n");
  const auto format = DescribeRtpPayload(media, 96);
  ASSERT_TRUE(format.has_value());
  EXPECT_EQ(format->codec, PayloadCodec::kH264);
  EXPECT_EQ(format->clock_rate, 90000U);
  EXPECT_EQ(format->h264_packetisation_mode, 1U);
  ASSERT_EQ(format->parameter_sets.size(), 2U);
  EXPECT_EQ(format->parameter_sets[0][0], 0x67);
  EXPECT_EQ(format->parameter_sets[1][0], 0x68);
}

TEST(DescribeRtpPayloadTest, ReadsHevcParameterSets) {
  const SdpMedia media = MediaFrom(
      "v=0\r\nm=video 0 RTP/AVP 98\r\na=rtpmap:98 H265/90000\r\n"
      "a=fmtp:98 sprop-vps=QAEM;sprop-sps=QgEB;sprop-pps=RAHA\r\n");
  const auto format = DescribeRtpPayload(media, 98);
  ASSERT_TRUE(format.has_value());
  EXPECT_EQ(format->codec, PayloadCodec::kH265);
  EXPECT_EQ(format->parameter_sets.size(), 3U);
}

TEST(DescribeRtpPayloadTest, ReadsAacParameters) {
  const SdpMedia media = MediaFrom(
      "v=0\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 MPEG4-GENERIC/44100/2\r\n"
      "a=fmtp:97 "
      "mode=AAC-hbr;sizelength=13;indexlength=3;indexdeltalength=3;config="
      "1210\r\n");
  const auto format = DescribeRtpPayload(media, 97);
  ASSERT_TRUE(format.has_value());
  EXPECT_EQ(format->codec, PayloadCodec::kAac);
  EXPECT_EQ(format->clock_rate, 44100U);
  EXPECT_EQ(format->channels, 2U);
  EXPECT_EQ(format->audio_config, (std::vector<uint8_t>{0x12, 0x10}));
  EXPECT_EQ(format->aac.size_length, 13U);
}

TEST(DescribeRtpPayloadTest, RejectsUnsupportedPayloads) {
  EXPECT_FALSE(
      DescribeRtpPayload(
          MediaFrom(
              "v=0\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 opus/48000/2\r\n"),
          97)
          .has_value());
  EXPECT_FALSE(
      DescribeRtpPayload(MediaFrom("v=0\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 "
                                   "MPEG4-GENERIC/44100/2\r\n"
                                   "a=fmtp:97 mode=generic\r\n"),
                         97)
          .has_value());
  EXPECT_FALSE(
      DescribeRtpPayload(MediaFrom("v=0\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 "
                                   "MPEG4-GENERIC/44100/2\r\n"
                                   "a=fmtp:97 mode=AAC-hbr;sizelength=40\r\n"),
                         97)
          .has_value());
  EXPECT_FALSE(
      DescribeRtpPayload(MediaFrom("v=0\r\nm=video 0 RTP/AVP 99\r\n"), 99)
          .has_value());
}

TEST(DescribeRtpPayloadTest, StaticTransportStreamPayload) {
  const auto format =
      DescribeRtpPayload(MediaFrom("v=0\r\nm=video 0 RTP/AVP 33\r\n"), 33);
  ASSERT_TRUE(format.has_value());
  EXPECT_EQ(format->codec, PayloadCodec::kMpegTs);
}

}
}
