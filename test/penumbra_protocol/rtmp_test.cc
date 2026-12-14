#include "penumbra/protocol/rtmp.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/protocol/amf0.h"
#include "rtmp_fake_server.h"

namespace penumbra::protocol {
namespace {

using testing::ClientMessage;
using testing::DecodeClientMessages;
using testing::FakeRtmpServer;

RtmpPlayConfig Config() {
  RtmpPlayConfig config;
  config.app = "live";
  config.stream = "camera?token=abc";
  config.tc_url = "rtmp://media.test/live";
  config.random_seed = 7;
  return config;
}

void Append(std::vector<uint8_t>& target, const std::vector<uint8_t>& more) {
  target.insert(target.end(), more.begin(), more.end());
}

std::vector<uint8_t> Bytes(std::size_t count, uint8_t seed) {
  std::vector<uint8_t> out(count);
  for (std::size_t i = 0; i < count; ++i) {
    out[i] = static_cast<uint8_t>(seed + (i * 7));
  }
  return out;
}

std::vector<Amf0Value> Arguments(const ClientMessage& message) {
  return ReadAmf0Values(message.payload);
}

struct Session {
  Session() : client(Config()) {
    client.Start();
    hello = client.TakeOutput();
  }

  std::vector<ClientMessage> Feed(const std::vector<uint8_t>& bytes) {
    EXPECT_TRUE(client.Receive(bytes));
    return DecodeClientMessages(client.TakeOutput());
  }

  void Handshake() {
    std::vector<uint8_t> server_bytes = testing::ServerHello();
    Append(server_bytes, testing::ServerEcho(hello));
    ASSERT_TRUE(client.Receive(server_bytes));
    connect_output = client.TakeOutput();
  }

  void Play() {
    Handshake();
    Feed(server.WindowAckSize(2500000));
    Feed(server.ConnectResult());
    Feed(server.CreateStreamResult(1.0));
    Feed(server.Status("NetStream.Play.Reset"));
    Feed(server.Status("NetStream.Play.Start"));
  }

  RtmpPlayClient client;
  FakeRtmpServer server;
  std::vector<uint8_t> hello;
  std::vector<uint8_t> connect_output;
};

TEST(RtmpUrlTest, ParsesTheCommonForms) {
  auto url = ParseRtmpUrl("rtmp://media.test/live/camera");
  ASSERT_TRUE(url.has_value());
  EXPECT_FALSE(url->secure);
  EXPECT_EQ(url->host, "media.test");
  EXPECT_EQ(url->port, kDefaultRtmpPort);
  EXPECT_EQ(url->app, "live");
  EXPECT_EQ(url->stream, "camera");
  EXPECT_EQ(url->tc_url, "rtmp://media.test/live");

  url = ParseRtmpUrl("RTMPS://media.test:8443/a/b/c?token=1#frag");
  ASSERT_TRUE(url.has_value());
  EXPECT_TRUE(url->secure);
  EXPECT_EQ(url->port, 8443);
  EXPECT_EQ(url->app, "a");
  EXPECT_EQ(url->stream, "b/c?token=1");
  EXPECT_EQ(url->tc_url, "RTMPS://media.test:8443/a");

  url = ParseRtmpUrl("rtmps://media.test/live/camera");
  ASSERT_TRUE(url.has_value());
  EXPECT_EQ(url->port, kDefaultRtmpsPort);

  url = ParseRtmpUrl("rtmp://[::1]:1936/live/camera");
  ASSERT_TRUE(url.has_value());
  EXPECT_EQ(url->host, "::1");
  EXPECT_EQ(url->port, 1936);

  url = ParseRtmpUrl("rtmp://user:secret@media.test/live/camera");
  ASSERT_TRUE(url.has_value());
  EXPECT_EQ(url->host, "media.test");
  EXPECT_EQ(url->tc_url, "rtmp://media.test/live");
}

TEST(RtmpUrlTest, RejectsMalformedUrls) {
  for (const char* url :
       {"http://media.test/live/camera", "rtmp://media.test",
        "rtmp://media.test/live", "rtmp://media.test/live/",
        "rtmp://media.test//camera", "rtmp:///live/camera",
        "rtmp://media.test:0/live/camera", "rtmp://media.test:70000/live/a",
        "rtmp://media.test:x/live/a", "rtmp://media.test:/live/a",
        "rtmp://[::1/live/a", "rtmp://[::1]x/live/a", "media.test/live/a",
        "rtmp://media.test/live/?x=1", "rtmp://me dia.test/live/a"}) {
    EXPECT_FALSE(ParseRtmpUrl(url).has_value()) << url;
  }
}

TEST(RtmpClientTest, StartSendsAVersionThreeHandshakeBlock) {
  RtmpPlayClient client(Config());
  EXPECT_EQ(client.State(), RtmpState::kIdle);
  client.Start();
  const std::vector<uint8_t> hello = client.TakeOutput();
  ASSERT_EQ(hello.size(), 1 + kRtmpHandshakeSize);
  EXPECT_EQ(hello[0], 3);
  for (std::size_t i = 1; i < 9; ++i) {
    EXPECT_EQ(hello[i], 0);
  }
  EXPECT_EQ(client.State(), RtmpState::kAwaitServerHello);
  EXPECT_TRUE(client.TakeOutput().empty());

  RtmpPlayClient same(Config());
  same.Start();
  EXPECT_EQ(same.TakeOutput(), hello);
  RtmpPlayConfig other = Config();
  other.random_seed = 8;
  RtmpPlayClient different(other);
  different.Start();
  EXPECT_NE(different.TakeOutput(), hello);
}

TEST(RtmpClientTest, EchoesTheServerBlockAndConnects) {
  Session session;
  session.Handshake();
  ASSERT_GT(session.connect_output.size(), kRtmpHandshakeSize);
  const std::vector<uint8_t> server_block = testing::ServerHello();
  for (std::size_t i = 0; i < kRtmpHandshakeSize; ++i) {
    const uint8_t expected = (i >= 4 && i < 8) ? 0 : server_block[1 + i];
    EXPECT_EQ(session.connect_output[i], expected) << i;
  }
  EXPECT_EQ(session.client.State(), RtmpState::kConnecting);
}

TEST(RtmpClientTest, SendsAConnectCommandWithTheEnhancedCodecList) {
  Session session;
  session.Handshake();
  const std::vector<uint8_t> chunks(
      session.connect_output.begin() + kRtmpHandshakeSize,
      session.connect_output.end());
  const std::vector<ClientMessage> messages = DecodeClientMessages(chunks);
  ASSERT_EQ(messages.size(), 2U);
  EXPECT_EQ(messages[0].type, 5);
  EXPECT_EQ(messages[1].type, 20);
  EXPECT_EQ(messages[1].chunk_stream, 3U);
  const std::vector<Amf0Value> values = Arguments(messages[1]);
  ASSERT_EQ(values.size(), 3U);
  EXPECT_EQ(values[0].text, "connect");
  EXPECT_DOUBLE_EQ(values[1].number, 1.0);
  EXPECT_EQ(values[2].FindString("app"), "live");
  EXPECT_EQ(values[2].FindString("tcUrl"), "rtmp://media.test/live");
  EXPECT_EQ(values[2].FindString("type"), "nonprivate");
  const Amf0Value* codecs = values[2].Find("fourCcList");
  ASSERT_NE(codecs, nullptr);
  ASSERT_EQ(codecs->elements.size(), 3U);
  EXPECT_EQ(codecs->elements[1].text, "hvc1");
}

TEST(RtmpClientTest, WaitsForACompleteServerBlockAcrossReads) {
  Session session;
  std::vector<uint8_t> bytes = testing::ServerHello();
  Append(bytes, testing::ServerEcho(session.hello));
  for (std::size_t i = 0; i + 1 < bytes.size(); ++i) {
    ASSERT_TRUE(session.client.Receive(std::span(bytes).subspan(i, 1)));
    EXPECT_NE(session.client.State(), RtmpState::kConnecting) << i;
  }
  ASSERT_TRUE(
      session.client.Receive(std::span(bytes).subspan(bytes.size() - 1)));
  EXPECT_EQ(session.client.State(), RtmpState::kConnecting);
}

TEST(RtmpClientTest, RunsTheConnectCreateStreamPlaySequence) {
  Session session;
  session.Handshake();
  EXPECT_TRUE(session.Feed(session.server.WindowAckSize(2500000)).empty());
  EXPECT_TRUE(session.Feed(session.server.UserControl(0, Bytes(4, 0))).empty());
  EXPECT_EQ(session.client.State(), RtmpState::kConnecting);

  std::vector<ClientMessage> sent =
      session.Feed(session.server.ConnectResult());
  ASSERT_EQ(sent.size(), 1U);
  EXPECT_EQ(session.client.State(), RtmpState::kCreatingStream);
  std::vector<Amf0Value> values = Arguments(sent[0]);
  EXPECT_EQ(values[0].text, "createStream");
  EXPECT_DOUBLE_EQ(values[1].number, 2.0);

  sent = session.Feed(session.server.CreateStreamResult(5.0));
  ASSERT_EQ(sent.size(), 2U);
  EXPECT_EQ(session.client.State(), RtmpState::kPlayRequested);
  EXPECT_EQ(sent[0].type, 4);
  ASSERT_EQ(sent[0].payload.size(), 10U);
  EXPECT_EQ(sent[0].payload[1], 3);
  EXPECT_EQ(sent[0].payload[5], 5);
  EXPECT_EQ(sent[1].type, 20);
  EXPECT_EQ(sent[1].chunk_stream, 8U);
  EXPECT_EQ(sent[1].stream_id, 5U);
  values = Arguments(sent[1]);
  ASSERT_EQ(values.size(), 5U);
  EXPECT_EQ(values[0].text, "play");
  EXPECT_EQ(values[3].text, "camera?token=abc");
  EXPECT_DOUBLE_EQ(values[4].number, -2.0);

  EXPECT_TRUE(
      session.Feed(session.server.Status("NetStream.Play.Start")).empty());
  EXPECT_TRUE(session.client.Playing());
  EXPECT_FALSE(session.client.Finished());
}

TEST(RtmpClientTest, AnswersPeerBandwidthAndPings) {
  Session session;
  session.Handshake();
  std::vector<ClientMessage> sent =
      session.Feed(session.server.PeerBandwidth(5000000));
  ASSERT_EQ(sent.size(), 1U);
  EXPECT_EQ(sent[0].type, 5);
  EXPECT_EQ(sent[0].payload, (std::vector<uint8_t>{0, 0x4C, 0x4B, 0x40}));

  sent = session.Feed(
      session.server.UserControl(6, std::vector<uint8_t>{1, 2, 3, 4}));
  ASSERT_EQ(sent.size(), 1U);
  EXPECT_EQ(sent[0].type, 4);
  EXPECT_EQ(sent[0].payload, (std::vector<uint8_t>{0, 7, 1, 2, 3, 4}));
}

TEST(RtmpClientTest, AcknowledgesAfterTheWindowIsConsumed) {
  Session session;
  session.Handshake();
  session.Feed(session.server.WindowAckSize(1000));
  session.Feed(session.server.ConnectResult());
  session.Feed(session.server.CreateStreamResult(1.0));
  session.Feed(session.server.Status("NetStream.Play.Start"));
  std::vector<ClientMessage> acknowledgements;
  for (int i = 0; i < 12; ++i) {
    for (ClientMessage& message : session.Feed(session.server.Message(
             6, 9, 1, 40 * i, Bytes(200, static_cast<uint8_t>(i))))) {
      acknowledgements.push_back(std::move(message));
    }
  }
  ASSERT_GE(acknowledgements.size(), 2U);
  EXPECT_EQ(acknowledgements[0].type, 3);
  ASSERT_EQ(acknowledgements[0].payload.size(), 4U);
  const uint32_t first =
      (acknowledgements[0].payload[2] << 8) | acknowledgements[0].payload[3];
  EXPECT_GE(first, 1000U);
  EXPECT_EQ(session.client.Stats().acknowledgements, acknowledgements.size());
}

TEST(RtmpClientTest, WritesFlvTagsForAudioVideoAndScriptData) {
  Session session;
  session.Play();
  const std::vector<uint8_t> video = {0x17, 0x01, 0, 0, 0, 0xAA, 0xBB};
  const std::vector<uint8_t> audio = {0xAF, 0x01, 0x11};
  std::vector<uint8_t> script;
  WriteAmf0Value(Amf0Value::String("onMetaData"), script);
  WriteAmf0Value(
      Amf0Value::Object({{.name = "width", .value = Amf0Value::Number(640)}}),
      script);
  session.Feed(session.server.Message(4, 18, 1, 0, script));
  session.Feed(session.server.Message(6, 9, 1, 1000, video));
  session.Feed(session.server.Message(4, 8, 1, 0x1234567, audio));
  const std::vector<uint8_t> flv = session.client.TakeFlv();
  ASSERT_GE(flv.size(), 13U);
  EXPECT_EQ(
      (std::vector<uint8_t>(flv.begin(), flv.begin() + 13)),
      (std::vector<uint8_t>{'F', 'L', 'V', 1, 5, 0, 0, 0, 9, 0, 0, 0, 0}));
  std::size_t pos = 13;
  const auto expect_tag = [&](uint8_t type, uint32_t timestamp,
                              const std::vector<uint8_t>& payload) {
    ASSERT_GE(flv.size(), pos + 11 + payload.size() + 4);
    EXPECT_EQ(flv[pos], type);
    const uint32_t size =
        (flv[pos + 1] << 16) | (flv[pos + 2] << 8) | flv[pos + 3];
    EXPECT_EQ(size, payload.size());
    const uint32_t read = (static_cast<uint32_t>(flv[pos + 7]) << 24) |
                          (flv[pos + 4] << 16) | (flv[pos + 5] << 8) |
                          flv[pos + 6];
    EXPECT_EQ(read, timestamp);
    EXPECT_EQ(flv[pos + 8] | flv[pos + 9] | flv[pos + 10], 0);
    EXPECT_EQ((std::vector<uint8_t>(flv.begin() + pos + 11,
                                    flv.begin() + pos + 11 + payload.size())),
              payload);
    const std::size_t tail = pos + 11 + payload.size();
    const uint32_t previous = (static_cast<uint32_t>(flv[tail]) << 24) |
                              (flv[tail + 1] << 16) | (flv[tail + 2] << 8) |
                              flv[tail + 3];
    EXPECT_EQ(previous, 11 + payload.size());
    pos = tail + 4;
  };
  expect_tag(18, 0, script);
  expect_tag(9, 1000, video);
  expect_tag(8, 0x1234567, audio);
  EXPECT_EQ(pos, flv.size());
  EXPECT_EQ(session.client.Stats().audio_tags, 1U);
  EXPECT_EQ(session.client.Stats().video_tags, 1U);
  EXPECT_EQ(session.client.Stats().script_tags, 1U);
  EXPECT_EQ(session.client.Stats().flv_bytes, flv.size());
  EXPECT_TRUE(session.client.TakeFlv().empty());
}

TEST(RtmpClientTest, ReassemblesMessagesAcrossChunksAndChunkSizeChanges) {
  Session session;
  session.Play();
  const std::vector<uint8_t> first = Bytes(300, 1);
  session.Feed(session.server.Message(6, 9, 1, 10, first));
  EXPECT_EQ(session.client.Stats().incoming_chunk_size, 128U);
  session.Feed(session.server.SetChunkSize(4096));
  EXPECT_EQ(session.client.Stats().incoming_chunk_size, 4096U);
  const std::vector<uint8_t> second = Bytes(10000, 9);
  session.Feed(session.server.Message(6, 9, 1, 20, second));
  const std::vector<uint8_t> flv = session.client.TakeFlv();
  const std::size_t first_tag = 13;
  EXPECT_EQ((std::vector<uint8_t>(flv.begin() + first_tag + 11,
                                  flv.begin() + first_tag + 11 + 300)),
            first);
  const std::size_t second_tag = first_tag + 11 + 300 + 4;
  EXPECT_EQ((std::vector<uint8_t>(flv.begin() + second_tag + 11,
                                  flv.begin() + second_tag + 11 + 10000)),
            second);
}

TEST(RtmpClientTest, ProducesTheSameOutputWhenFedOneByteAtATime) {
  std::vector<uint8_t> stream;
  FakeRtmpServer server;
  Append(stream, server.WindowAckSize(2500000));
  Append(stream, server.ConnectResult());
  Append(stream, server.CreateStreamResult(1.0));
  Append(stream, server.Status("NetStream.Play.Start"));
  Append(stream, server.SetChunkSize(64));
  for (int i = 0; i < 6; ++i) {
    Append(stream, server.Message(6, 9, 1, 3000 * i,
                                  Bytes(150, static_cast<uint8_t>(i))));
    Append(stream, server.Message(4, 8, 1, 1000 * i, Bytes(20, 3)));
  }
  std::vector<uint8_t> hello = testing::ServerHello();
  RtmpPlayClient bulk(Config());
  bulk.Start();
  Append(hello, testing::ServerEcho(bulk.TakeOutput()));
  RtmpPlayClient single(Config());
  single.Start();
  static_cast<void>(single.TakeOutput());
  ASSERT_TRUE(bulk.Receive(hello));
  ASSERT_TRUE(single.Receive(hello));
  ASSERT_TRUE(bulk.Receive(stream));
  for (const uint8_t byte : stream) {
    ASSERT_TRUE(single.Receive(std::span(&byte, 1)));
  }
  EXPECT_FALSE(bulk.TakeFlv().empty());
  RtmpPlayClient again(Config());
  again.Start();
  static_cast<void>(again.TakeOutput());
  ASSERT_TRUE(again.Receive(hello));
  for (const uint8_t byte : stream) {
    ASSERT_TRUE(again.Receive(std::span(&byte, 1)));
  }
  EXPECT_EQ(again.TakeFlv(), single.TakeFlv());
  EXPECT_EQ(again.Stats().video_tags, 6U);
  EXPECT_EQ(again.Stats().audio_tags, 6U);
}

std::vector<uint8_t> RawChunk(uint8_t format, uint32_t chunk_stream,
                              const std::vector<uint8_t>& header,
                              const std::vector<uint8_t>& body) {
  std::vector<uint8_t> out;
  testing::AppendBasicHeader(out, format, chunk_stream);
  Append(out, header);
  Append(out, body);
  return out;
}

TEST(RtmpClientTest, AppliesTimestampDeltasFromShortChunkHeaders) {
  Session session;
  session.Play();
  const std::vector<uint8_t> body = Bytes(4, 1);
  session.Feed(RawChunk(0, 6, {0, 0, 100, 0, 0, 4, 9, 1, 0, 0, 0}, body));
  session.Feed(RawChunk(1, 6, {0, 0, 20, 0, 0, 4, 9}, body));
  session.Feed(RawChunk(2, 6, {0, 0, 30}, body));
  session.Feed(RawChunk(3, 6, {}, body));
  const std::vector<uint8_t> flv = session.client.TakeFlv();
  std::vector<uint32_t> timestamps;
  for (std::size_t pos = 13; pos < flv.size(); pos += 11 + 4 + 4) {
    timestamps.push_back((flv[pos + 4] << 16) | (flv[pos + 5] << 8) |
                         flv[pos + 6]);
  }
  EXPECT_EQ(timestamps, (std::vector<uint32_t>{100, 120, 150, 180}));
}

TEST(RtmpClientTest, ReadsExtendedTimestampsOnEveryChunkOfAMessage) {
  Session session;
  session.Play();
  const std::vector<uint8_t> payload = Bytes(200, 3);
  session.Feed(session.server.Message(6, 9, 1, 0x01000005, payload));
  const std::vector<uint8_t> flv = session.client.TakeFlv();
  ASSERT_GE(flv.size(), 13U + 11 + 200);
  EXPECT_EQ(flv[13 + 7], 0x01);
  EXPECT_EQ((flv[13 + 4] << 16) | (flv[13 + 5] << 8) | flv[13 + 6], 5);
  EXPECT_EQ((std::vector<uint8_t>(flv.begin() + 13 + 11,
                                  flv.begin() + 13 + 11 + 200)),
            payload);
}

TEST(RtmpClientTest, ReadsLargeChunkStreamIds) {
  Session session;
  session.Play();
  const std::vector<uint8_t> payload = Bytes(10, 5);
  session.Feed(session.server.Message(70, 9, 1, 1, payload));
  EXPECT_EQ(session.client.Stats().video_tags, 1U);
  session.Feed(session.server.Message(400, 9, 1, 2, payload));
  EXPECT_EQ(session.client.Stats().video_tags, 2U);
}

TEST(RtmpClientTest, SplitsAggregateMessages) {
  Session session;
  session.Play();
  std::vector<uint8_t> aggregate;
  const auto sub = [&](uint8_t type, uint32_t timestamp,
                       const std::vector<uint8_t>& body) {
    aggregate.push_back(type);
    testing::AppendU24(aggregate, static_cast<uint32_t>(body.size()));
    testing::AppendU24(aggregate, timestamp & 0xFFFFFF);
    aggregate.push_back(static_cast<uint8_t>(timestamp >> 24));
    testing::AppendU24(aggregate, 0);
    Append(aggregate, body);
    testing::AppendU32(aggregate, static_cast<uint32_t>(11 + body.size()));
  };
  sub(9, 5000, Bytes(5, 1));
  sub(8, 5023, Bytes(3, 2));
  session.Feed(session.server.Message(6, 22, 1, 1000, aggregate));
  const std::vector<uint8_t> flv = session.client.TakeFlv();
  EXPECT_EQ(session.client.Stats().video_tags, 1U);
  EXPECT_EQ(session.client.Stats().audio_tags, 1U);
  const std::size_t second = 13 + 11 + 5 + 4;
  EXPECT_EQ(flv[13 + 6], 1000 & 0xFF);
  EXPECT_EQ((flv[second + 5] << 8) | flv[second + 6], 1023);
}

TEST(RtmpClientTest, RejectsATruncatedAggregate) {
  Session session;
  session.Play();
  std::vector<uint8_t> aggregate = {9, 0, 0, 50, 0, 0, 0, 0, 0, 0, 0, 1};
  EXPECT_FALSE(
      session.client.Receive(session.server.Message(6, 22, 1, 0, aggregate)));
  EXPECT_EQ(session.client.Failure(), RtmpFailure::kProtocol);
}

TEST(RtmpClientTest, ReadsCommandsAndDataSentAsAmf3) {
  Session session;
  session.Handshake();
  session.Feed(session.server.ConnectResult());
  session.Feed(session.server.CreateStreamResult(1.0));
  std::vector<uint8_t> body = {0};
  Append(body,
         FakeRtmpServer::CommandBody(
             "onStatus", 0.0,
             {Amf0Value::Null(),
              Amf0Value::Object(
                  {{.name = "code",
                    .value = Amf0Value::String("NetStream.Play.Start")}})}));
  session.Feed(session.server.Message(3, 17, 1, 0, body));
  EXPECT_TRUE(session.client.Playing());
  std::vector<uint8_t> data = {0};
  WriteAmf0Value(Amf0Value::String("onMetaData"), data);
  session.Feed(session.server.Message(4, 15, 1, 0, data));
  session.Feed(session.server.Message(4, 15, 1, 0, std::vector<uint8_t>{3, 1}));
  EXPECT_EQ(session.client.Stats().script_tags, 1U);
}

TEST(RtmpClientTest, IgnoresMediaBeforePlayIsRequested) {
  Session session;
  session.Handshake();
  session.Feed(session.server.Message(6, 9, 1, 0, Bytes(10, 1)));
  EXPECT_TRUE(session.client.TakeFlv().empty());
  EXPECT_EQ(session.client.Stats().video_tags, 0U);
}

TEST(RtmpClientTest, SkipsEmptyMediaMessages) {
  Session session;
  session.Play();
  session.Feed(session.server.Message(6, 9, 1, 0, {}));
  EXPECT_TRUE(session.client.TakeFlv().empty());
}

TEST(RtmpClientTest, AbortDiscardsAPartialMessage) {
  Session session;
  session.Play();
  const std::vector<uint8_t> payload = Bytes(300, 1);
  std::vector<uint8_t> chunk = session.server.Message(6, 9, 1, 0, payload);
  chunk.resize(12 + 128);
  session.Feed(chunk);
  std::vector<uint8_t> abort;
  testing::AppendU32(abort, 6);
  session.Feed(session.server.Control(2, abort));
  session.Feed(session.server.Message(6, 9, 1, 5, Bytes(8, 2)));
  EXPECT_EQ(session.client.Stats().video_tags, 1U);
}

TEST(RtmpClientTest, EndsOnPlayStopAndStreamEnd) {
  for (const char* code : {"NetStream.Play.Stop", "NetStream.Play.Complete",
                           "NetStream.Play.UnpublishNotify"}) {
    Session session;
    session.Play();
    session.Feed(session.server.Message(6, 9, 1, 0, Bytes(8, 1)));
    session.Feed(session.server.Status(code));
    EXPECT_EQ(session.client.State(), RtmpState::kEnded) << code;
    EXPECT_TRUE(session.client.Played());
    EXPECT_FALSE(session.client.Playing());
    EXPECT_TRUE(session.client.Finished());
    session.Feed(session.server.Message(6, 9, 1, 0, Bytes(8, 1)));
    EXPECT_EQ(session.client.Stats().video_tags, 1U);
    EXPECT_TRUE(session.client.Receive(Bytes(4, 0)));
  }
  Session eof;
  eof.Play();
  eof.Feed(eof.server.UserControl(1, Bytes(4, 0)));
  EXPECT_EQ(eof.client.State(), RtmpState::kEnded);
  Session closed;
  closed.Play();
  closed.Feed(closed.server.Command("close", 0.0, {Amf0Value::Null()}));
  EXPECT_EQ(closed.client.State(), RtmpState::kEnded);
}

TEST(RtmpClientTest, FailsWhenTheServerRejectsTheConnection) {
  Session session;
  session.Handshake();
  EXPECT_FALSE(session.client.Receive(
      session.server.ConnectResult("NetConnection.Connect.Rejected")));
  EXPECT_EQ(session.client.State(), RtmpState::kFailed);
  EXPECT_EQ(session.client.Failure(), RtmpFailure::kRejected);
  EXPECT_EQ(session.client.FailureMessage(), "NetConnection.Connect.Rejected");
  EXPECT_FALSE(session.client.Receive(Bytes(4, 0)));
}

TEST(RtmpClientTest, FailsWhenTheStreamIsMissing) {
  Session session;
  session.Handshake();
  session.Feed(session.server.ConnectResult());
  session.Feed(session.server.CreateStreamResult(1.0));
  EXPECT_FALSE(session.client.Receive(
      session.server.Status("NetStream.Play.StreamNotFound", "error")));
  EXPECT_EQ(session.client.Failure(), RtmpFailure::kRejected);
  EXPECT_EQ(session.client.FailureMessage(),
            "NetStream.Play.StreamNotFound: detail");
}

TEST(RtmpClientTest, FailsOnAnErrorResult) {
  Session session;
  session.Handshake();
  EXPECT_FALSE(session.client.Receive(session.server.Command(
      "_error", 1.0,
      {Amf0Value::Null(),
       Amf0Value::Object(
           {{.name = "code",
             .value = Amf0Value::String("NetConnection.Call.Failed")}})})));
  EXPECT_EQ(session.client.FailureMessage(), "NetConnection.Call.Failed");
}

TEST(RtmpClientTest, FailsOnABadCreateStreamResult) {
  for (const Amf0Value& bad :
       {Amf0Value::String("x"), Amf0Value::Number(0.0), Amf0Value::Number(-1.0),
        Amf0Value::Number(1e12),
        Amf0Value::Number(std::numeric_limits<double>::quiet_NaN())}) {
    Session session;
    session.Handshake();
    session.Feed(session.server.ConnectResult());
    EXPECT_FALSE(session.client.Receive(
        session.server.Command("_result", 2.0, {Amf0Value::Null(), bad})));
    EXPECT_EQ(session.client.Failure(), RtmpFailure::kProtocol);
  }
}

TEST(RtmpClientTest, FailsOnAnUnsupportedVersion) {
  Session session;
  EXPECT_FALSE(session.client.Receive(testing::ServerHello(6)));
  EXPECT_EQ(session.client.Failure(), RtmpFailure::kProtocol);
}

TEST(RtmpClientTest, FailsOnContinuationsWithoutAHeader) {
  Session session;
  session.Handshake();
  EXPECT_FALSE(
      session.client.Receive(RawChunk(1, 6, {0, 0, 1, 0, 0, 1, 9}, {1})));
  EXPECT_EQ(session.client.Failure(), RtmpFailure::kProtocol);
  Session third;
  third.Handshake();
  EXPECT_FALSE(third.client.Receive(RawChunk(3, 6, {}, {1})));
}

TEST(RtmpClientTest, FailsOnAnInvalidChunkSize) {
  Session zero;
  zero.Handshake();
  EXPECT_FALSE(zero.client.Receive(zero.server.SetChunkSize(0)));
  Session huge;
  huge.Handshake();
  EXPECT_FALSE(huge.client.Receive(huge.server.SetChunkSize(0x7FFFFFFF)));
  EXPECT_EQ(huge.client.Failure(), RtmpFailure::kProtocol);
}

TEST(RtmpClientTest, LimitsTheNumberOfChunkStreams) {
  Session session;
  session.Handshake();
  bool failed = false;
  for (uint32_t id = 3; id < 3 + kMaxRtmpChunkStreams + 2 && !failed; ++id) {
    failed = !session.client.Receive(session.server.Message(id, 99, 0, 0, {}));
  }
  EXPECT_TRUE(failed);
}

TEST(RtmpClientTest, RejectsInputBeforeStart) {
  RtmpPlayClient client(Config());
  EXPECT_FALSE(client.Receive(Bytes(4, 0)));
  EXPECT_EQ(client.State(), RtmpState::kFailed);
}

TEST(RtmpClientTest, ToleratesUnknownMessagesAndCommands) {
  Session session;
  session.Play();
  session.Feed(session.server.Message(6, 99, 1, 0, Bytes(4, 1)));
  session.Feed(session.server.Command("onBWDone", 0.0, {Amf0Value::Null()}));
  session.Feed(session.server.Command("_result", 99.0, {Amf0Value::Null()}));
  session.Feed(session.server.Message(3, 20, 0, 0, Bytes(4, 1)));
  session.Feed(session.server.Status("NetStream.Data.Start"));
  EXPECT_TRUE(session.client.Playing());
}

}
}
