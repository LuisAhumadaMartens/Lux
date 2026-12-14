#include "penumbra/protocol/rtsp_message.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

std::vector<uint8_t> Bytes(const std::string& text) {
  return {text.begin(), text.end()};
}

TEST(RtspMessageTest, ParsesAResponseWithABody) {
  RtspStreamParser parser;
  parser.Feed(
      Bytes("RTSP/1.0 200 OK\r\nCSeq: 2\r\nContent-Type: application/sdp\r\n"
            "Content-Length: 5\r\n\r\nv=0\r\n"));
  const auto event = parser.Next();
  ASSERT_TRUE(event.has_value());
  const auto* response = std::get_if<RtspResponse>(&*event);
  ASSERT_NE(response, nullptr);
  EXPECT_EQ(response->status, 200);
  EXPECT_EQ(response->reason, "OK");
  EXPECT_EQ(response->Header("cseq"), "2");
  EXPECT_EQ(response->body, "v=0\r\n");
  EXPECT_FALSE(parser.Next().has_value());
}

TEST(RtspMessageTest, WaitsForTheCompleteMessage) {
  RtspStreamParser parser;
  const std::vector<uint8_t> all =
      Bytes("RTSP/1.0 200 OK\r\nCSeq: 3\r\nContent-Length: 4\r\n\r\nabcd");
  for (std::size_t i = 0; i + 1 < all.size(); ++i) {
    parser.Feed({&all[i], 1});
    EXPECT_FALSE(parser.Next().has_value()) << i;
  }
  parser.Feed({&all.back(), 1});
  const auto event = parser.Next();
  ASSERT_TRUE(event.has_value());
  EXPECT_EQ(std::get<RtspResponse>(*event).body, "abcd");
}

TEST(RtspMessageTest, SplitsInterleavedFramesFromResponses) {
  RtspStreamParser parser;
  std::vector<uint8_t> input = {'$', 1, 0, 3, 0xAA, 0xBB, 0xCC};
  const std::vector<uint8_t> response =
      Bytes("RTSP/1.0 200 OK\r\nCSeq: 4\r\n\r\n");
  input.insert(input.end(), response.begin(), response.end());
  input.insert(input.end(), {'$', 0, 0, 0});
  parser.Feed(input);
  auto first = parser.Next();
  ASSERT_TRUE(first.has_value());
  const auto& frame = std::get<RtspInterleavedFrame>(*first);
  EXPECT_EQ(frame.channel, 1);
  EXPECT_EQ(frame.payload, (std::vector<uint8_t>{0xAA, 0xBB, 0xCC}));
  auto second = parser.Next();
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(std::get<RtspResponse>(*second).status, 200);
  auto third = parser.Next();
  ASSERT_TRUE(third.has_value());
  EXPECT_TRUE(std::get<RtspInterleavedFrame>(*third).payload.empty());
}

TEST(RtspMessageTest, ParsesServerRequests) {
  RtspStreamParser parser;
  parser.Feed(Bytes("GET_PARAMETER rtsp://cam/s RTSP/1.0\r\nCSeq: 9\r\n\r\n"));
  const auto event = parser.Next();
  ASSERT_TRUE(event.has_value());
  const auto* request = std::get_if<RtspServerRequest>(&*event);
  ASSERT_NE(request, nullptr);
  EXPECT_EQ(request->method, "GET_PARAMETER");
  EXPECT_EQ(request->uri, "rtsp://cam/s");
  EXPECT_EQ(request->Header("CSeq"), "9");
}

TEST(RtspMessageTest, KeepsRepeatedAndFoldedHeaders) {
  RtspStreamParser parser;
  parser.Feed(Bytes(
      "RTSP/1.0 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"a\"\r\n"
      "WWW-Authenticate: Digest realm=\"a\",\r\n nonce=\"n\"\r\n\r\n"));
  const auto event = parser.Next();
  ASSERT_TRUE(event.has_value());
  const auto& response = std::get<RtspResponse>(*event);
  const auto values = response.HeaderValues("www-authenticate");
  ASSERT_EQ(values.size(), 2U);
  EXPECT_EQ(values[1], "Digest realm=\"a\", nonce=\"n\"");
}

TEST(RtspMessageTest, SkipsStrayLineBreaksBetweenMessages) {
  RtspStreamParser parser;
  parser.Feed(Bytes("\r\n\r\nRTSP/1.0 200 OK\r\nCSeq: 1\r\n\r\n"));
  ASSERT_TRUE(parser.Next().has_value());
}

TEST(RtspMessageTest, FailsOnMalformedInput) {
  const std::vector<std::string> inputs = {
      "RTSP/1.0 2x0 OK\r\n\r\n",
      "RTSP/1.0 200 OK\r\nbad header\r\n\r\n",
      "RTSP/1.0 200 OK\r\nContent-Length: abc\r\n\r\n",
      "RTSP/1.0 200 OK\r\nContent-Length: 99999999\r\n\r\n",
      "NOTRTSP\r\n\r\n",
      "PLAY rtsp://x HTTP/1.1\r\n\r\n",
      "RTSP/1.0 200 OK\r\n folded first\r\n\r\n",
  };
  for (const std::string& input : inputs) {
    RtspStreamParser parser;
    parser.Feed(Bytes(input));
    EXPECT_FALSE(parser.Next().has_value()) << input;
    EXPECT_TRUE(parser.Failed()) << input;
    parser.Feed(Bytes("RTSP/1.0 200 OK\r\n\r\n"));
    EXPECT_FALSE(parser.Next().has_value());
  }
}

TEST(RtspMessageTest, FailsOnAnOversizedHeaderBlock) {
  RtspStreamParser parser;
  parser.Feed(
      Bytes("RTSP/1.0 200 OK\r\nX: " + std::string(kMaxRtspHeaderBytes, 'a')));
  EXPECT_FALSE(parser.Next().has_value());
  EXPECT_TRUE(parser.Failed());
}

TEST(RtspMessageTest, FailsOnTooManyHeaders) {
  std::string text = "RTSP/1.0 200 OK\r\n";
  for (std::size_t i = 0; i <= kMaxRtspHeaders; ++i) {
    text += "H" + std::to_string(i) + ": v\r\n";
  }
  text += "\r\n";
  RtspStreamParser parser;
  parser.Feed(Bytes(text));
  EXPECT_FALSE(parser.Next().has_value());
  EXPECT_TRUE(parser.Failed());
}

TEST(RtspMessageTest, FormatsRequestsAndResponses) {
  RtspRequest request;
  request.method = "SETUP";
  request.uri = "rtsp://cam/t0";
  request.cseq = 7;
  request.headers = {{"Transport", "RTP/AVP/TCP;unicast;interleaved=0-1"}};
  EXPECT_EQ(FormatRtspRequest(request),
            "SETUP rtsp://cam/t0 RTSP/1.0\r\nCSeq: 7\r\nTransport: "
            "RTP/AVP/TCP;unicast;interleaved=0-1\r\n\r\n");
  request.body = "abc";
  EXPECT_NE(FormatRtspRequest(request).find("Content-Length: 3\r\n\r\nabc"),
            std::string::npos);
  EXPECT_EQ(FormatRtspResponse(200, "OK", 5),
            "RTSP/1.0 200 OK\r\nCSeq: 5\r\n\r\n");
}

TEST(RtspMessageTest, FramesInterleavedPayloads) {
  const std::vector<uint8_t> payload = {1, 2, 3};
  EXPECT_EQ(FrameInterleaved(5, payload),
            (std::vector<uint8_t>{'$', 5, 0, 3, 1, 2, 3}));
  EXPECT_TRUE(FrameInterleaved(5, std::vector<uint8_t>(70000)).empty());
}

}
}
