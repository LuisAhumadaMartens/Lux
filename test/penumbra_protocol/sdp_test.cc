#include "penumbra/protocol/sdp.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

constexpr std::string_view kCameraSdp =
    "v=0\r\n"
    "o=- 1 1 IN IP4 192.168.1.10\r\n"
    "s=Camera\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "t=0 0\r\n"
    "a=control:*\r\n"
    "a=range:npt=0-120.5\r\n"
    "m=video 0 RTP/AVP 96\r\n"
    "a=rtpmap:96 H264/90000\r\n"
    "a=fmtp:96 "
    "packetization-mode=1;sprop-parameter-sets=Z0IAH5WoFAFuQA==,aM48gA==\r\n"
    "a=control:trackID=0\r\n"
    "m=audio 0 RTP/AVP 97\r\n"
    "a=rtpmap:97 MPEG4-GENERIC/48000/2\r\n"
    "a=fmtp:97 streamtype=5;mode=AAC-hbr;sizelength=13;indexlength=3;"
    "indexdeltalength=3;config=1190\r\n"
    "a=control:trackID=1\r\n"
    "a=recvonly\r\n";

TEST(SdpTest, ParsesSessionAndMediaSections) {
  const std::optional<SdpSession> session = ParseSdp(kCameraSdp);
  ASSERT_TRUE(session.has_value());
  EXPECT_EQ(session->name, "Camera");
  EXPECT_EQ(session->control, "*");
  EXPECT_EQ(session->connection_address, "0.0.0.0");
  ASSERT_TRUE(session->range_end_seconds.has_value());
  EXPECT_DOUBLE_EQ(*session->range_end_seconds, 120.5);
  ASSERT_EQ(session->media.size(), 2U);
  EXPECT_EQ(session->media[0].type, "video");
  EXPECT_EQ(session->media[0].control, "trackID=0");
  EXPECT_EQ(session->media[0].payload_types, std::vector<uint8_t>{96});
  EXPECT_EQ(session->media[1].type, "audio");
  EXPECT_TRUE(session->media[1].recv_only);
  const auto map = FindRtpMap(session->media[1], 97);
  ASSERT_TRUE(map.has_value());
  EXPECT_EQ(map->encoding, "MPEG4-GENERIC");
  EXPECT_EQ(map->clock_rate, 48000U);
  EXPECT_EQ(map->channels, 2U);
}

TEST(SdpTest, AcceptsBareLineFeeds) {
  const std::optional<SdpSession> session =
      ParseSdp("v=0\ns=x\nm=video 5000 RTP/AVP 33\n");
  ASSERT_TRUE(session.has_value());
  ASSERT_EQ(session->media.size(), 1U);
  EXPECT_EQ(session->media[0].port, 5000);
}

TEST(SdpTest, StaticPayloadTypesHaveDefaultMaps) {
  const std::optional<SdpSession> session =
      ParseSdp("v=0\r\nm=video 0 RTP/AVP 33\r\n");
  ASSERT_TRUE(session.has_value());
  const auto map = FindRtpMap(session->media[0], 33);
  ASSERT_TRUE(map.has_value());
  EXPECT_EQ(map->encoding, "MP2T");
  EXPECT_EQ(map->clock_rate, 90000U);
  EXPECT_FALSE(FindRtpMap(session->media[0], 96).has_value());
}

TEST(SdpTest, MediaLevelConnectionOverridesSession) {
  const std::optional<SdpSession> session = ParseSdp(
      "v=0\r\nc=IN IP4 10.0.0.1\r\nm=audio 0 RTP/AVP 0\r\n"
      "c=IN IP4 239.1.1.1/16\r\n");
  ASSERT_TRUE(session.has_value());
  EXPECT_EQ(session->connection_address, "10.0.0.1");
  EXPECT_EQ(session->media[0].connection_address, "239.1.1.1");
}

TEST(SdpTest, RejectsMalformedDescriptions) {
  EXPECT_FALSE(ParseSdp("").has_value());
  EXPECT_FALSE(ParseSdp("s=nothing\r\n").has_value());
  EXPECT_FALSE(ParseSdp("v=0\r\nbroken\r\n").has_value());
  EXPECT_FALSE(ParseSdp("v=0\r\nm=video 70000 RTP/AVP 96\r\n").has_value());
  EXPECT_FALSE(ParseSdp("v=0\r\nm=video 0 RTP/AVP 200\r\n").has_value());
  EXPECT_FALSE(ParseSdp("v=0\r\nm=video 0\r\n").has_value());
  EXPECT_FALSE(ParseSdp(std::string(kMaxSdpBytes + 1, 'v')).has_value());
}

TEST(SdpTest, LimitsTheNumberOfMediaSections) {
  std::string text = "v=0\r\n";
  for (std::size_t i = 0; i <= kMaxSdpMedia; ++i) {
    text += "m=video 0 RTP/AVP 96\r\n";
  }
  EXPECT_FALSE(ParseSdp(text).has_value());
}

TEST(SdpTest, SkipsBadRtpmapAndFmtpLines) {
  const std::optional<SdpSession> session = ParseSdp(
      "v=0\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264\r\na=rtpmap:x "
      "H264/90000\r\n"
      "a=rtpmap:96 H264/0\r\na=fmtp:999 a=b\r\na=fmtp:96\r\n");
  ASSERT_TRUE(session.has_value());
  EXPECT_TRUE(session->media[0].rtpmaps.empty());
  EXPECT_TRUE(session->media[0].fmtp.empty());
}

TEST(SdpTest, ParsesFmtpParameters) {
  const FmtpParameters parameters = ParseFmtpParameters(
      "Packetization-Mode=1; sprop-parameter-sets=AAA=,BBB= ;flag;;");
  ASSERT_EQ(parameters.size(), 3U);
  EXPECT_EQ(FindFmtpParameter(parameters, "packetization-mode"), "1");
  EXPECT_EQ(FindFmtpParameter(parameters, "sprop-parameter-sets"), "AAA=,BBB=");
  EXPECT_EQ(FindFmtpParameter(parameters, "flag"), "");
  EXPECT_FALSE(FindFmtpParameter(parameters, "missing").has_value());
}

TEST(SdpTest, ResolvesControlUrls) {
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/stream", "*"), "rtsp://cam/stream");
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/stream", ""), "rtsp://cam/stream");
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/stream/", "trackID=0"),
            "rtsp://cam/stream/trackID=0");
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/stream", "trackID=0"),
            "rtsp://cam/stream/trackID=0");
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/a/b?x=1", "/other/t1"),
            "rtsp://cam/other/t1");
  EXPECT_EQ(ResolveControlUrl("rtsp://cam/a", "rtsp://other/t1"),
            "rtsp://other/t1");
}

TEST(SdpTest, DecodesBase64AndHex) {
  EXPECT_EQ(DecodeBase64("Zm9vYg=="),
            (std::vector<uint8_t>{'f', 'o', 'o', 'b'}));
  EXPECT_EQ(DecodeBase64(""), std::vector<uint8_t>{});
  EXPECT_FALSE(DecodeBase64("Zm9v!").has_value());
  EXPECT_FALSE(DecodeBase64("Zm=9").has_value());
  EXPECT_EQ(DecodeHex("1190"), (std::vector<uint8_t>{0x11, 0x90}));
  EXPECT_EQ(DecodeHex("aBff"), (std::vector<uint8_t>{0xAB, 0xFF}));
  EXPECT_FALSE(DecodeHex("119").has_value());
  EXPECT_FALSE(DecodeHex("zz").has_value());
}

TEST(SdpTest, TextHelpers) {
  EXPECT_EQ(LowerAscii("MiXeD-1"), "mixed-1");
  EXPECT_TRUE(EqualsIgnoreAsciiCase("Basic", "bASIC"));
  EXPECT_FALSE(EqualsIgnoreAsciiCase("Basic", "Basics"));
  EXPECT_EQ(TrimAscii(" \t x y \r\n"), "x y");
}

}
}
