#include "penumbra/protocol/rtsp_client.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fake_digest_hasher.h"
#include "gtest/gtest.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_message.h"

namespace penumbra::protocol {
namespace {

constexpr std::string_view kUrl = "rtsp://camera.example/stream1";

constexpr std::string_view kSdp =
    "v=0\r\ns=Camera\r\nt=0 0\r\na=control:*\r\n"
    "m=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n"
    "a=fmtp:96 packetization-mode=1\r\na=control:trackID=0\r\n"
    "m=audio 0 RTP/AVP 97\r\na=rtpmap:97 MPEG4-GENERIC/48000/2\r\n"
    "a=fmtp:97 mode=AAC-hbr;sizelength=13;indexlength=3;indexdeltalength=3\r\n"
    "a=control:trackID=1\r\n";

std::vector<uint8_t> Bytes(const std::string& text) {
  return {text.begin(), text.end()};
}

std::string Response(int status, uint32_t cseq, const std::string& headers = "",
                     const std::string& body = "") {
  std::string text = "RTSP/1.0 " + std::to_string(status) +
                     " X\r\nCSeq: " + std::to_string(cseq) + "\r\n" + headers;
  if (!body.empty()) {
    text += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  }
  return text + "\r\n" + body;
}

class RtspClientTest : public testing::Test {
 protected:
  [[nodiscard]] RtspClientConfig Config(RtspTransportMode mode) const {
    RtspClientConfig config;
    config.digest_hasher = hasher_;
    config.url = std::string(kUrl);
    config.transport = mode;
    config.client_port_base = 40000;
    config.client_nonce = "cnonce";
    config.udp_fallback_timeout_us = 3000000;
    return config;
  }

  std::shared_ptr<FakeDigestHasher> hasher_ =
      std::make_shared<FakeDigestHasher>();

  void Run(RtspClient& client) {
    for (RtspAction& action : client.TakeActions()) {
      if (action.kind == RtspAction::Kind::kSendControl) {
        sent_.push_back(std::move(action.control_bytes));
      } else {
        actions_.push_back(std::move(action));
      }
    }
  }

  void Feed(RtspClient& client, const std::string& text, int64_t now_us = 0) {
    client.OnControlBytes(Bytes(text), now_us);
    Run(client);
  }

  [[nodiscard]] uint32_t LastCseq() const {
    const std::string& text = sent_.back();
    const std::size_t at = text.find("CSeq: ");
    return static_cast<uint32_t>(std::stoul(text.substr(at + 6)));
  }

  [[nodiscard]] std::string Method() const {
    return sent_.back().substr(0, sent_.back().find(' '));
  }

  [[nodiscard]] bool HasAction(RtspAction::Kind kind) const {
    return std::ranges::any_of(actions_, [kind](const RtspAction& action) {
      return action.kind == kind;
    });
  }

  void Reply(RtspClient& client, int status, const std::string& headers = "",
             std::string_view body = "", int64_t now_us = 0) {
    Feed(client, Response(status, LastCseq(), headers, std::string(body)),
         now_us);
  }

  void Handshake(RtspClient& client, bool tcp) {
    client.Start(0);
    Run(client);
    ASSERT_EQ(Method(), "OPTIONS");
    Reply(client, 200,
          "Public: OPTIONS, DESCRIBE, SETUP, PLAY, GET_PARAMETER\r\n");
    ASSERT_EQ(Method(), "DESCRIBE");
    Reply(client, 200,
          "Content-Base: rtsp://camera.example/stream1/\r\n"
          "Content-Type: application/sdp\r\n",
          kSdp);
    ASSERT_EQ(Method(), "SETUP");
    Reply(client, 200,
          tcp ? "Session: ABC123;timeout=30\r\nTransport: "
                "RTP/AVP/TCP;unicast;interleaved=0-1\r\n"
              : "Session: ABC123;timeout=30\r\nTransport: RTP/AVP;unicast;"
                "client_port=40000-40001;server_port=6970-6971\r\n");
    ASSERT_EQ(Method(), "SETUP");
    Reply(client, 200,
          tcp ? "Session: ABC123\r\nTransport: "
                "RTP/AVP/TCP;unicast;interleaved=2-3\r\n"
              : "Session: ABC123\r\nTransport: RTP/AVP;unicast;"
                "client_port=40002-40003;server_port=6972-6973\r\n");
    ASSERT_EQ(Method(), "PLAY");
    Reply(client, 200, "Session: ABC123\r\n");
  }

  std::vector<std::string> sent_;
  std::vector<RtspAction> actions_;
};

TEST_F(RtspClientTest, PlaysOverTcpInterleaved) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  Handshake(client, true);
  EXPECT_EQ(client.State(), RtspClientState::kPlaying);
  EXPECT_FALSE(client.UsingUdp());
  EXPECT_TRUE(HasAction(RtspAction::Kind::kTracksReady));
  EXPECT_TRUE(HasAction(RtspAction::Kind::kPlaying));
  EXPECT_FALSE(HasAction(RtspAction::Kind::kBindUdp));
  ASSERT_EQ(client.Tracks().size(), 2U);
  EXPECT_EQ(client.Tracks()[0].control_url,
            "rtsp://camera.example/stream1/trackID=0");
  EXPECT_EQ(client.Tracks()[1].format.codec, PayloadCodec::kAac);
  EXPECT_EQ(client.SessionId(), "ABC123");
  EXPECT_NE(sent_[2].find("Transport: RTP/AVP/TCP;unicast;interleaved=0-1"),
            std::string::npos);
  EXPECT_NE(sent_[3].find("Session: ABC123"), std::string::npos);
  EXPECT_NE(sent_[4].find("PLAY rtsp://camera.example/stream1/ RTSP/1.0"),
            std::string::npos);
  EXPECT_EQ(sent_[4].find("Range:"), std::string::npos);

  std::vector<uint8_t> frames = FrameInterleaved(2, Bytes("video"));
  const std::vector<uint8_t> rtcp = FrameInterleaved(1, Bytes("rr"));
  const std::vector<uint8_t> unknown = FrameInterleaved(9, Bytes("zz"));
  frames.insert(frames.end(), rtcp.begin(), rtcp.end());
  frames.insert(frames.end(), unknown.begin(), unknown.end());
  actions_.clear();
  client.OnControlBytes(frames, 10);
  Run(client);
  ASSERT_EQ(actions_.size(), 2U);
  EXPECT_EQ(actions_[0].kind, RtspAction::Kind::kMedia);
  EXPECT_EQ(actions_[0].track, 1U);
  EXPECT_FALSE(actions_[0].rtcp);
  EXPECT_EQ(actions_[1].track, 0U);
  EXPECT_TRUE(actions_[1].rtcp);
}

TEST_F(RtspClientTest, PlaysOverUdpAndBindsClientPorts) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  Handshake(client, false);
  EXPECT_TRUE(client.UsingUdp());
  EXPECT_EQ(client.State(), RtspClientState::kPlaying);
  EXPECT_NE(sent_[2].find("client_port=40000-40001"), std::string::npos);
  EXPECT_NE(sent_[3].find("client_port=40002-40003"), std::string::npos);
  std::size_t binds = 0;
  for (const RtspAction& action : actions_) {
    if (action.kind == RtspAction::Kind::kBindUdp) {
      ++binds;
      EXPECT_EQ(action.tracks.size(), 1U);
    }
  }
  EXPECT_EQ(binds, 2U);
  EXPECT_EQ(client.Tracks()[0].server_rtp_port, 6970);
  EXPECT_EQ(client.Tracks()[1].server_rtcp_port, 6973);
}

TEST_F(RtspClientTest, FallsBackToTcpWhenNoUdpMediaArrives) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  Handshake(client, false);
  const std::size_t before = sent_.size();
  actions_.clear();
  client.OnTick(2999999);
  Run(client);
  EXPECT_EQ(sent_.size(), before);
  client.OnTick(3000000);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kTearingDown);
  EXPECT_EQ(Method(), "TEARDOWN");
  EXPECT_TRUE(HasAction(RtspAction::Kind::kTransportFallback));
  EXPECT_TRUE(HasAction(RtspAction::Kind::kUnbindUdp));
  Reply(client, 200, "", "", 3100000);
  EXPECT_EQ(Method(), "SETUP");
  EXPECT_NE(sent_.back().find("RTP/AVP/TCP;unicast;interleaved=0-1"),
            std::string::npos);
  EXPECT_EQ(sent_.back().find("Session:"), std::string::npos);
  Reply(client, 200,
        "Session: NEW1\r\nTransport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n");
  Reply(client, 200,
        "Session: NEW1\r\nTransport: RTP/AVP/TCP;unicast;interleaved=2-3\r\n");
  EXPECT_EQ(Method(), "PLAY");
  Reply(client, 200);
  EXPECT_EQ(client.State(), RtspClientState::kPlaying);
  EXPECT_FALSE(client.UsingUdp());
  EXPECT_EQ(client.SessionId(), "NEW1");
}

TEST_F(RtspClientTest, UdpMediaCancelsTheFallback) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  Handshake(client, false);
  client.OnUdpMedia(1000);
  client.OnTick(10000000);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kPlaying);
  EXPECT_TRUE(client.UsingUdp());
}

TEST_F(RtspClientTest, ExplicitUdpFailsInsteadOfFallingBack) {
  RtspClient client(Config(RtspTransportMode::kUdp));
  Handshake(client, false);
  client.OnTick(3000000);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  ASSERT_FALSE(actions_.empty());
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kTimeout);
}

TEST_F(RtspClientTest, UnsupportedUdpTransportRestartsOverTcp) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 200, "", kSdp);
  ASSERT_EQ(Method(), "SETUP");
  Reply(client, 461);
  EXPECT_EQ(Method(), "SETUP");
  EXPECT_NE(sent_.back().find("RTP/AVP/TCP"), std::string::npos);
  EXPECT_TRUE(HasAction(RtspAction::Kind::kTransportFallback));
  EXPECT_FALSE(client.UsingUdp());
}

TEST_F(RtspClientTest, FailsWhenTheUdpPortsCannotBeBoundAndUdpIsRequired) {
  RtspClient client(Config(RtspTransportMode::kUdp));
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 200, "", kSdp);
  client.OnUdpBindFailed(0, 5);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
}

TEST_F(RtspClientTest, UdpBindFailureInAutoModeUsesTcp) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 200, "", kSdp);
  client.OnUdpBindFailed(0, 5);
  Run(client);
  EXPECT_EQ(Method(), "SETUP");
  EXPECT_NE(sent_.back().find("RTP/AVP/TCP"), std::string::npos);
}

TEST_F(RtspClientTest, UsesTcpWhenNoUdpPortsAreConfigured) {
  RtspClientConfig config = Config(RtspTransportMode::kAuto);
  config.client_port_base = 0;
  RtspClient client(config);
  Handshake(client, true);
  EXPECT_FALSE(client.UsingUdp());
}

TEST_F(RtspClientTest, AnswersWithDigestAuthentication) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("admin", "secret");
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 401,
        "WWW-Authenticate: Digest realm=\"cam\", nonce=\"abc\", "
        "qop=\"auth\"\r\n");
  ASSERT_EQ(Method(), "OPTIONS");
  EXPECT_NE(sent_.back().find("Authorization: Digest username=\"admin\""),
            std::string::npos);
  const auto md5 = [this](const std::string& text) {
    return hasher_->Hex(DigestHashFunction::kMd5, text);
  };
  const std::string ha1 = md5("admin:cam:secret");
  const std::string ha2 = md5(std::string("OPTIONS:") + std::string(kUrl));
  const std::string expected = md5(ha1 + ":abc:00000001:cnonce:auth:" + ha2);
  EXPECT_NE(sent_.back().find("response=\"" + expected + "\""),
            std::string::npos);
  Reply(client, 200);
  ASSERT_EQ(Method(), "DESCRIBE");
  EXPECT_NE(sent_.back().find("Authorization: Digest"), std::string::npos);
  EXPECT_NE(sent_.back().find("nc=00000002"), std::string::npos);
  EXPECT_EQ(sent_.back().find("secret"), std::string::npos);
  Reply(client, 200, "", kSdp);
  EXPECT_EQ(client.State(), RtspClientState::kSetup);
}

TEST_F(RtspClientTest, FailsOnWrongCredentials) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("admin", "wrong");
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 401, "WWW-Authenticate: Basic realm=\"cam\"\r\n");
  EXPECT_NE(sent_.back().find("Authorization: Basic"), std::string::npos);
  Reply(client, 401, "WWW-Authenticate: Basic realm=\"cam\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  ASSERT_FALSE(actions_.empty());
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnauthorized);
  EXPECT_EQ(actions_.back().status, 401);
}

TEST_F(RtspClientTest, FailsWithoutCredentials) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Reply(client, 401, "WWW-Authenticate: Basic realm=\"cam\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnauthorized);
}

TEST_F(RtspClientTest, AcceptsAStaleNonceOnce) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("u", "p");
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 401, "WWW-Authenticate: Digest realm=\"r\", nonce=\"one\"\r\n");
  Reply(client, 401,
        "WWW-Authenticate: Digest realm=\"r\", nonce=\"two\", stale=true\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kOptions);
  EXPECT_NE(sent_.back().find("nonce=\"two\""), std::string::npos);
}

TEST_F(RtspClientTest, FailsADigestChallengeWhenThePortCannotHash) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("u", "p");
  config.digest_hasher = std::make_shared<FakeDigestHasher>(false);
  RtspClient client(config);
  client.Start(0);
  Run(client);
  const std::size_t requests = sent_.size();
  Reply(client, 401, "WWW-Authenticate: Digest realm=\"r\", nonce=\"n\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(sent_.size(), requests);
  ASSERT_FALSE(actions_.empty());
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnauthorized);
  EXPECT_EQ(actions_.back().status, 401);
}

TEST_F(RtspClientTest, SendsNothingWhenADigestHashFailsAfterTheProbe) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("u", "p");
  const auto hasher = std::make_shared<FakeDigestHasher>();
  hasher->FailAfter(1);
  config.digest_hasher = hasher;
  RtspClient client(config);
  client.Start(0);
  Run(client);
  const std::size_t requests = sent_.size();
  Reply(client, 401, "WWW-Authenticate: Digest realm=\"r\", nonce=\"n\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(sent_.size(), requests);
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnauthorized);
}

TEST_F(RtspClientTest, FailsADigestChallengeWithoutADigestHasher) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("u", "p");
  config.digest_hasher = nullptr;
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 401, "WWW-Authenticate: Digest realm=\"r\", nonce=\"n\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnauthorized);
}

TEST_F(RtspClientTest, BasicAuthenticationNeedsNoDigestHasher) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.credentials = RtspCredentials("u", "p");
  config.digest_hasher = nullptr;
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 401, "WWW-Authenticate: Basic realm=\"r\"\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kOptions);
  EXPECT_NE(sent_.back().find("Authorization: Basic"), std::string::npos);
}

TEST_F(RtspClientTest, MapsDescribeErrors) {
  const std::vector<std::pair<int, RtspErrorKind>> cases = {
      {404, RtspErrorKind::kNotFound},
      {403, RtspErrorKind::kForbidden},
      {503, RtspErrorKind::kServer},
      {400, RtspErrorKind::kProtocol}};
  for (const auto& [status, kind] : cases) {
    sent_.clear();
    actions_.clear();
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 405);
    ASSERT_EQ(Method(), "DESCRIBE");
    Reply(client, status);
    EXPECT_EQ(client.State(), RtspClientState::kFailed) << status;
    EXPECT_EQ(actions_.back().error, kind) << status;
  }
}

TEST_F(RtspClientTest, FailsOnMalformedOrUnsupportedDescriptions) {
  {
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 200);
    Reply(client, 200, "", "garbage");
    EXPECT_EQ(actions_.back().error, RtspErrorKind::kProtocol);
  }
  {
    actions_.clear();
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 200);
    Reply(client, 200, "",
          "v=0\r\nm=video 0 RTP/AVP 99\r\na=rtpmap:99 VP9/90000\r\n");
    EXPECT_EQ(actions_.back().error, RtspErrorKind::kUnsupportedMedia);
  }
}

TEST_F(RtspClientTest, FollowsRedirectsUpToTheLimit) {
  RtspClientConfig config = Config(RtspTransportMode::kTcp);
  config.max_redirects = 1;
  RtspClient client(config);
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 302, "Location: rtsp://other.example/s\r\n");
  ASSERT_EQ(Method(), "DESCRIBE");
  EXPECT_NE(sent_.back().find("DESCRIBE rtsp://other.example/s RTSP/1.0"),
            std::string::npos);
  Reply(client, 302, "Location: rtsp://third.example/s\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
}

TEST_F(RtspClientTest, SendsFiniteRangeOnPlay) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 200, "", std::string(kSdp) + "a=range:npt=0-30\r\n");
  Reply(client, 200,
        "Session: S\r\nTransport: RTP/AVP/TCP;interleaved=0-1\r\n");
  Reply(client, 200,
        "Session: S\r\nTransport: RTP/AVP/TCP;interleaved=2-3\r\n");
  ASSERT_EQ(Method(), "PLAY");
  EXPECT_NE(sent_.back().find("Range: npt=0.000-"), std::string::npos);
}

TEST_F(RtspClientTest, SendsKeepAlivesAtHalfTheSessionTimeout) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  Handshake(client, true);
  ASSERT_TRUE(client.NextDeadlineUs().has_value());
  EXPECT_EQ(*client.NextDeadlineUs(), 15000000);
  const std::size_t before = sent_.size();
  client.OnTick(14999999);
  Run(client);
  EXPECT_EQ(sent_.size(), before);
  client.OnTick(15000000);
  Run(client);
  ASSERT_EQ(sent_.size(), before + 1);
  EXPECT_EQ(Method(), "GET_PARAMETER");
  EXPECT_NE(sent_.back().find("Session: ABC123"), std::string::npos);
  Reply(client, 200, "", "", 15000100);
  EXPECT_EQ(client.State(), RtspClientState::kPlaying);
  client.OnTick(30000000);
  Run(client);
  EXPECT_EQ(sent_.size(), before + 2);
}

TEST_F(RtspClientTest, KeepAliveUsesOptionsWhenGetParameterIsNotOffered) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Reply(client, 200, "Public: OPTIONS, DESCRIBE\r\n");
  Reply(client, 200, "", kSdp);
  Reply(client, 200,
        "Session: S;timeout=20\r\nTransport: RTP/AVP/TCP;interleaved=0-1\r\n");
  Reply(client, 200,
        "Session: S\r\nTransport: RTP/AVP/TCP;interleaved=2-3\r\n");
  Reply(client, 200);
  client.OnTick(10000000);
  Run(client);
  EXPECT_EQ(Method(), "OPTIONS");
}

TEST_F(RtspClientTest, AnswersServerRequestsAndHonoursServerTeardown) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  Handshake(client, true);
  Feed(client,
       "GET_PARAMETER rtsp://camera.example/stream1 RTSP/1.0\r\nCSeq: "
       "77\r\n\r\n");
  EXPECT_EQ(sent_.back(), "RTSP/1.0 200 OK\r\nCSeq: 77\r\n\r\n");
  Feed(client,
       "TEARDOWN rtsp://camera.example/stream1 RTSP/1.0\r\nCSeq: 78\r\n\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kClosed);
  EXPECT_TRUE(HasAction(RtspAction::Kind::kClosed));
}

TEST_F(RtspClientTest, StopSendsTeardownAndReleasesUdpPorts) {
  RtspClient client(Config(RtspTransportMode::kAuto));
  Handshake(client, false);
  actions_.clear();
  client.Stop(100);
  Run(client);
  EXPECT_EQ(Method(), "TEARDOWN");
  EXPECT_EQ(client.State(), RtspClientState::kClosed);
  EXPECT_TRUE(HasAction(RtspAction::Kind::kUnbindUdp));
  EXPECT_TRUE(HasAction(RtspAction::Kind::kClosed));
  EXPECT_FALSE(client.NextDeadlineUs().has_value());
}

TEST_F(RtspClientTest, TimesOutWhenTheServerDoesNotAnswer) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(1000);
  Run(client);
  ASSERT_TRUE(client.NextDeadlineUs().has_value());
  EXPECT_EQ(*client.NextDeadlineUs(), 1000 + 10000000);
  client.OnTick(10000999);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kOptions);
  client.OnTick(10001000);
  Run(client);
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kTimeout);
}

TEST_F(RtspClientTest, IgnoresResponsesWithTheWrongSequenceNumber) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Feed(client, Response(200, 99));
  EXPECT_EQ(client.State(), RtspClientState::kOptions);
}

TEST_F(RtspClientTest, FailsOnAProtocolViolation) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Feed(client, "RTSP/1.0 abc\r\n\r\n");
  EXPECT_EQ(client.State(), RtspClientState::kFailed);
  EXPECT_EQ(actions_.back().error, RtspErrorKind::kProtocol);
}

TEST_F(RtspClientTest, RejectsSetupWithoutTransportOrSession) {
  {
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 200);
    Reply(client, 200, "", kSdp);
    Reply(client, 200, "Session: S\r\n");
    EXPECT_EQ(client.State(), RtspClientState::kFailed);
  }
  {
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 200);
    Reply(client, 200, "", kSdp);
    Reply(client, 200, "Transport: RTP/AVP/TCP;interleaved=0-1\r\n");
    EXPECT_EQ(client.State(), RtspClientState::kFailed);
  }
  {
    RtspClient client(Config(RtspTransportMode::kTcp));
    client.Start(0);
    Run(client);
    Reply(client, 200);
    Reply(client, 200, "", kSdp);
    Reply(client, 200,
          "Session: S\r\nTransport: RTP/AVP;unicast;server_port=1-2\r\n");
    EXPECT_EQ(client.State(), RtspClientState::kFailed);
  }
}

TEST_F(RtspClientTest, ServerChosenInterleavedChannelsAreUsed) {
  RtspClient client(Config(RtspTransportMode::kTcp));
  client.Start(0);
  Run(client);
  Reply(client, 200);
  Reply(client, 200, "", kSdp);
  Reply(client, 200,
        "Session: S\r\nTransport: RTP/AVP/TCP;interleaved=4-5\r\n");
  Reply(client, 200,
        "Session: S\r\nTransport: RTP/AVP/TCP;interleaved=6-7\r\n");
  Reply(client, 200);
  actions_.clear();
  client.OnControlBytes(FrameInterleaved(6, Bytes("a")), 1);
  Run(client);
  ASSERT_EQ(actions_.size(), 1U);
  EXPECT_EQ(actions_[0].track, 1U);
}

}
}
