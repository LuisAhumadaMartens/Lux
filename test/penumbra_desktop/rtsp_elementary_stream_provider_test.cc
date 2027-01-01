#include "penumbra/desktop/rtsp_elementary_stream_provider.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_client.h"
#include "penumbra/protocol/rtsp_message.h"

namespace penumbra::desktop {
namespace {

constexpr auto kWait = std::chrono::seconds(30);

constexpr std::string_view kSps = "Z0IAH5WoFAFuQA==";
constexpr std::string_view kPps = "aM48gA==";

std::string Sdp(bool with_parameter_sets) {
  std::string sdp =
      "v=0\r\ns=Camera\r\nt=0 0\r\na=control:*\r\n"
      "m=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n"
      "a=fmtp:96 packetization-mode=1";
  if (with_parameter_sets) {
    sdp +=
        ";sprop-parameter-sets=" + std::string(kSps) + "," + std::string(kPps);
  }
  sdp +=
      "\r\na=control:trackID=0\r\n"
      "m=audio 0 RTP/AVP 97\r\na=rtpmap:97 MPEG4-GENERIC/48000/2\r\n"
      "a=fmtp:97 mode=AAC-hbr;sizelength=13;indexlength=3;"
      "indexdeltalength=3;config=1190\r\n"
      "a=control:trackID=1\r\n";
  return sdp;
}

std::vector<uint8_t> RtpPacket(uint8_t payload_type, uint16_t sequence,
                               uint32_t timestamp, bool marker,
                               const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> packet = {
      0x80,
      static_cast<uint8_t>((marker ? 0x80U : 0U) | payload_type),
      static_cast<uint8_t>(sequence >> 8U),
      static_cast<uint8_t>(sequence & 0xFFU),
      static_cast<uint8_t>(timestamp >> 24U),
      static_cast<uint8_t>((timestamp >> 16U) & 0xFFU),
      static_cast<uint8_t>((timestamp >> 8U) & 0xFFU),
      static_cast<uint8_t>(timestamp & 0xFFU),
      0x12,
      0x34,
      0x56,
      0x78};
  packet.insert(packet.end(), payload.begin(), payload.end());
  return packet;
}

std::vector<uint8_t> AacPayload(const std::vector<uint8_t>& frame) {
  const auto size = static_cast<uint32_t>(frame.size());
  std::vector<uint8_t> payload = {0x00, 0x10, static_cast<uint8_t>(size >> 5U),
                                  static_cast<uint8_t>((size & 0x1FU) << 3U)};
  payload.insert(payload.end(), frame.begin(), frame.end());
  return payload;
}

std::vector<std::vector<uint8_t>> DefaultMedia() {
  std::vector<std::vector<uint8_t>> frames;
  const std::vector<uint8_t> idr = {0x65, 0x88, 0x84, 0x21};
  const std::vector<uint8_t> slice = {0x41, 0x9A, 0x02};
  const std::vector<uint8_t> aac = {0x21, 0x10, 0x05};
  frames.push_back(
      protocol::FrameInterleaved(0, RtpPacket(96, 100, 9000, true, idr)));
  frames.push_back(protocol::FrameInterleaved(
      2, RtpPacket(97, 500, 48000, true, AacPayload(aac))));
  frames.push_back(
      protocol::FrameInterleaved(0, RtpPacket(96, 101, 12000, true, slice)));
  frames.push_back(protocol::FrameInterleaved(
      2, RtpPacket(97, 501, 49024, true, AacPayload(aac))));
  return frames;
}

struct ServerScript {
  std::string sdp = Sdp(true);
  std::optional<std::string> expected_authorization;
  int describe_status = 200;
  bool silent = false;
  bool close_after_media = true;
  int udp_setup_status = 200;
  bool udp_media = true;
  std::vector<std::vector<uint8_t>> media = DefaultMedia();
};

int BoundUdpSocket() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    ADD_FAILURE() << "socket failed";
    return fd;
  }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  EXPECT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)),
            0);
  return fd;
}

int LocalPort(int fd) {
  sockaddr_in address{};
  socklen_t length = sizeof(address);
  EXPECT_EQ(getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length), 0);
  return ntohs(address.sin_port);
}

std::optional<int> ClientRtpPort(std::string_view transport) {
  constexpr std::string_view kClientPort = "client_port=";
  const std::size_t start = transport.find(kClientPort);
  if (start == std::string_view::npos) {
    return std::nullopt;
  }
  const std::size_t end = transport.find('-', start);
  return std::stoi(std::string(transport.substr(
      start + kClientPort.size(), end - start - kClientPort.size())));
}

RtspProviderOptions Tcp() {
  RtspProviderOptions options;
  options.transport = protocol::RtspTransportMode::kTcp;
  return options;
}

RtspProviderOptions Transport(protocol::RtspTransportMode transport) {
  RtspProviderOptions options;
  options.transport = transport;
  options.udp_fallback_timeout_ms = kMinRtspUdpFallbackTimeoutMs;
  return options;
}

std::optional<std::string> HeaderValue(std::string_view request,
                                       std::string_view name) {
  std::size_t start = request.find("\r\n");
  while (start != std::string_view::npos && start + 2 < request.size()) {
    const std::size_t end = request.find("\r\n", start + 2);
    const std::string_view line = request.substr(start + 2, end - start - 2);
    if (line.size() > name.size() + 1 && line.starts_with(name) &&
        line[name.size()] == ':') {
      std::string_view value = line.substr(name.size() + 1);
      while (value.starts_with(' ')) {
        value.remove_prefix(1);
      }
      return std::string(value);
    }
    start = end;
  }
  return std::nullopt;
}

class FakeRtspServer {
 public:
  explicit FakeRtspServer(ServerScript script)
      : script_(std::move(script)),
        listener_(socket(AF_INET, SOCK_STREAM, 0)),
        rtp_(BoundUdpSocket()),
        rtcp_(BoundUdpSocket()) {
    constexpr int kSigPipe = 13;
    static_cast<void>(std::signal(kSigPipe, SIG_IGN));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    EXPECT_EQ(
        bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)),
        0);
    EXPECT_EQ(listen(listener_, 1), 0);
    socklen_t length = sizeof(address);
    EXPECT_EQ(
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length),
        0);
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { Serve(); });
  }

  FakeRtspServer(const FakeRtspServer&) = delete;
  FakeRtspServer& operator=(const FakeRtspServer&) = delete;

  ~FakeRtspServer() {
    stop_ = true;
    thread_.join();
    close(listener_);
    close(rtp_);
    close(rtcp_);
  }

  [[nodiscard]] std::string Url(std::string_view user_info = "") const {
    return "rtsp://" + std::string(user_info) +
           "127.0.0.1:" + std::to_string(port_) + "/stream1";
  }

  [[nodiscard]] std::vector<std::string> Methods() const {
    const std::scoped_lock lock(mutex_);
    return methods_;
  }

  [[nodiscard]] std::vector<std::string> Requests() const {
    const std::scoped_lock lock(mutex_);
    return requests_;
  }

  bool WaitForReports(std::size_t count) {
    std::unique_lock lock(mutex_);
    return seen_.wait_for(lock, kWait, [this, count] {
      return report_channels_.size() >= count;
    });
  }

  [[nodiscard]] std::vector<uint8_t> ReportChannels() const {
    const std::scoped_lock lock(mutex_);
    return report_channels_;
  }

  bool WaitForUdpReports(std::size_t count) const {
    const auto deadline = std::chrono::steady_clock::now() + kWait;
    std::size_t seen = 0;
    std::array<uint8_t, 2048> datagram{};
    while (seen < count && std::chrono::steady_clock::now() < deadline) {
      pollfd descriptor{.fd = rtcp_, .events = POLLIN, .revents = 0};
      if (poll(&descriptor, 1, 100) <= 0) {
        continue;
      }
      const auto received =
          recv(rtcp_, datagram.data(), datagram.size(), MSG_DONTWAIT);
      if (received > 1 && datagram[1] == 201) {
        ++seen;
      }
    }
    return seen >= count;
  }

  bool WaitForMethod(std::string_view method) {
    std::unique_lock lock(mutex_);
    return seen_.wait_for(lock, kWait, [this, method] {
      return std::ranges::any_of(methods_, [method](const std::string& seen) {
        return seen == method;
      });
    });
  }

 private:
  bool Readable(int fd) const {
    while (!stop_) {
      pollfd descriptor{.fd = fd, .events = POLLIN, .revents = 0};
      if (poll(&descriptor, 1, 50) > 0) {
        return true;
      }
    }
    return false;
  }

  static void SendAll(int fd, std::string_view text) {
    while (!text.empty()) {
      const auto sent = send(fd, text.data(), text.size(), 0);
      if (sent <= 0) {
        return;
      }
      text.remove_prefix(static_cast<std::size_t>(sent));
    }
  }

  std::string Respond(const std::string& request) {
    const std::string method = request.substr(0, request.find(' '));
    const std::string cseq = HeaderValue(request, "CSeq").value_or("0");
    {
      const std::scoped_lock lock(mutex_);
      methods_.push_back(method);
      requests_.push_back(request);
      seen_.notify_all();
    }
    const auto response = [&cseq](int status, const std::string& headers,
                                  const std::string& body) {
      std::string text = "RTSP/1.0 " + std::to_string(status) +
                         " X\r\nCSeq: " + cseq + "\r\n" + headers;
      if (!body.empty()) {
        text += "Content-Length: " + std::to_string(body.size()) + "\r\n";
      }
      return text + "\r\n" + body;
    };
    if (method == "OPTIONS") {
      return response(
          200, "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n", "");
    }
    if (method == "DESCRIBE") {
      if (script_.expected_authorization.has_value() &&
          HeaderValue(request, "Authorization") !=
              script_.expected_authorization) {
        return response(401, "WWW-Authenticate: Basic realm=\"camera\"\r\n",
                        "");
      }
      if (script_.describe_status != 200) {
        return response(script_.describe_status, "", "");
      }
      return response(
          200,
          "Content-Base: " + Url() + "/\r\nContent-Type: application/sdp\r\n",
          script_.sdp);
    }
    if (method == "SETUP") {
      const std::string transport =
          HeaderValue(request, "Transport").value_or("");
      if (const std::optional<int> port = ClientRtpPort(transport)) {
        if (script_.udp_setup_status != 200) {
          return response(script_.udp_setup_status, "", "");
        }
        client_rtp_ports_.push_back(*port);
        return response(
            200,
            "Session: ABC123;timeout=60\r\nTransport: " + transport +
                ";server_port=" + std::to_string(LocalPort(rtp_)) + "-" +
                std::to_string(LocalPort(rtcp_)) + "\r\n",
            "");
      }
      return response(
          200, "Session: ABC123;timeout=60\r\nTransport: " + transport + "\r\n",
          "");
    }
    if (method == "PLAY" && !client_rtp_ports_.empty()) {
      udp_pending_ = script_.udp_media;
      return response(200, "Session: ABC123\r\n", "");
    }
    if (method == "TEARDOWN") {
      client_rtp_ports_.clear();
    }
    if (method == "PLAY") {
      std::string text = response(200, "Session: ABC123\r\n", "");
      for (const std::vector<uint8_t>& frame : script_.media) {
        text.append(frame.begin(), frame.end());
      }
      play_sent_ = true;
      return text;
    }
    return response(200, "Session: ABC123\r\n", "");
  }

  void SendUdpMedia() {
    constexpr auto kSettle = std::chrono::milliseconds(100);
    std::this_thread::sleep_for(kSettle);
    for (const std::vector<uint8_t>& frame : script_.media) {
      const std::size_t track = frame[1] / 2U;
      if (track >= client_rtp_ports_.size()) {
        continue;
      }
      sockaddr_in target{};
      target.sin_family = AF_INET;
      target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      target.sin_port = htons(static_cast<uint16_t>(client_rtp_ports_[track]));
      const std::span<const uint8_t> payload =
          std::span<const uint8_t>(frame).subspan(4);
      static_cast<void>(sendto(rtp_, payload.data(), payload.size(), 0,
                               reinterpret_cast<sockaddr*>(&target),
                               sizeof(target)));
    }
  }

  void TakeInterleaved(std::string& buffer) {
    constexpr std::size_t kFrameHeader = 4;
    while (buffer.size() >= kFrameHeader && buffer.front() == '$') {
      const std::size_t length =
          (static_cast<std::size_t>(static_cast<uint8_t>(buffer[2])) << 8U) |
          static_cast<uint8_t>(buffer[3]);
      if (buffer.size() < kFrameHeader + length) {
        return;
      }
      const auto channel = static_cast<uint8_t>(buffer[1]);
      const std::string payload = buffer.substr(kFrameHeader, length);
      buffer.erase(0, kFrameHeader + length);
      const std::scoped_lock lock(mutex_);
      if (payload.size() > 1 && static_cast<uint8_t>(payload[1]) == 201) {
        report_channels_.push_back(channel);
        seen_.notify_all();
      }
    }
  }

  void Serve() {
    if (!Readable(listener_)) {
      return;
    }
    const int client = accept(listener_, nullptr, nullptr);
    if (client < 0) {
      return;
    }
#ifdef SO_NOSIGPIPE
    const int on = 1;
    setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
    std::string buffer;
    std::array<char, 4096> chunk{};
    while (Readable(client)) {
      const auto received = recv(client, chunk.data(), chunk.size(), 0);
      if (received <= 0) {
        break;
      }
      buffer.append(chunk.data(), static_cast<std::size_t>(received));
      TakeInterleaved(buffer);
      std::size_t end = buffer.find("\r\n\r\n");
      while (end != std::string::npos) {
        const std::string request = buffer.substr(0, end + 4);
        buffer.erase(0, end + 4);
        if (script_.silent) {
          const std::scoped_lock lock(mutex_);
          methods_.push_back(request.substr(0, request.find(' ')));
          seen_.notify_all();
        } else {
          SendAll(client, Respond(request));
          if (std::exchange(udp_pending_, false)) {
            SendUdpMedia();
          }
        }
        TakeInterleaved(buffer);
        end = buffer.find("\r\n\r\n");
      }
      if (play_sent_ && script_.close_after_media) {
        break;
      }
    }
    close(client);
  }

  ServerScript script_;
  int listener_ = -1;
  int rtp_ = -1;
  int rtcp_ = -1;
  uint16_t port_ = 0;
  bool play_sent_ = false;
  bool udp_pending_ = false;
  std::vector<int> client_rtp_ports_;
  std::atomic<bool> stop_{false};
  mutable std::mutex mutex_;
  std::condition_variable seen_;
  std::vector<std::string> methods_;
  std::vector<std::string> requests_;
  std::vector<uint8_t> report_channels_;
  std::thread thread_;
};

class Collector final : public ElementaryStreamCallbacks {
 public:
  absl::Status OnStreams(std::vector<StreamInfo> streams) override {
    const std::scoped_lock lock(mutex_);
    ++stream_announcements_;
    streams_ = std::move(streams);
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnSample(EncodedSample sample,
                        absl::Duration arrival_time) override {
    static_cast<void>(arrival_time);
    const std::scoped_lock lock(mutex_);
    if (ended_ || error_.has_value()) {
      late_callback_ = true;
    }
    samples_.push_back(std::move(sample));
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnEnd() override {
    const std::scoped_lock lock(mutex_);
    ended_ = true;
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status error) override {
    const std::scoped_lock lock(mutex_);
    error_ = std::move(error);
    wake_.notify_all();
    return absl::OkStatus();
  }

  bool WaitFinished() {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, kWait,
                          [this] { return ended_ || error_.has_value(); });
  }

  bool WaitForSamples(std::size_t count) {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, kWait,
                          [this, count] { return samples_.size() >= count; });
  }

  [[nodiscard]] int StreamAnnouncements() const {
    const std::scoped_lock lock(mutex_);
    return stream_announcements_;
  }

  bool WaitForStreams() {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, kWait, [this] { return !streams_.empty(); });
  }

  [[nodiscard]] std::vector<StreamInfo> Streams() const {
    const std::scoped_lock lock(mutex_);
    return streams_;
  }
  [[nodiscard]] std::vector<EncodedSample> Samples() const {
    const std::scoped_lock lock(mutex_);
    return samples_;
  }
  [[nodiscard]] bool Ended() const {
    const std::scoped_lock lock(mutex_);
    return ended_;
  }
  [[nodiscard]] std::optional<absl::Status> Error() const {
    const std::scoped_lock lock(mutex_);
    return error_;
  }
  [[nodiscard]] bool LateCallback() const {
    const std::scoped_lock lock(mutex_);
    return late_callback_;
  }

 private:
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::vector<StreamInfo> streams_;
  std::vector<EncodedSample> samples_;
  int stream_announcements_ = 0;
  bool ended_ = false;
  bool late_callback_ = false;
  std::optional<absl::Status> error_;
};

std::vector<uint8_t> Bytes(std::initializer_list<uint8_t> bytes) {
  return {bytes};
}

std::vector<uint8_t> View(const EncodedSample& sample) {
  const auto span = sample.data.span();
  return {span.begin(), span.end()};
}

TEST(RtspUrlTest, ParsesHostPortAndPath) {
  const absl::StatusOr<RtspUrl> url =
      ParseRtspUrl("RTSP://camera.example:8554/live/main?token=1");
  ASSERT_TRUE(url.ok()) << url.status();
  EXPECT_EQ(url->host, "camera.example");
  EXPECT_EQ(url->port, 8554);
  EXPECT_EQ(url->url, "rtsp://camera.example:8554/live/main?token=1");
  EXPECT_FALSE(url->credential.has_value());
}

TEST(RtspUrlTest, UsesTheDefaultPort) {
  const absl::StatusOr<RtspUrl> url = ParseRtspUrl("rtsp://camera.example");
  ASSERT_TRUE(url.ok()) << url.status();
  EXPECT_EQ(url->port, kDefaultRtspPort);
  EXPECT_EQ(url->url, "rtsp://camera.example");
}

TEST(RtspUrlTest, MovesUserInformationIntoACredential) {
  const absl::StatusOr<RtspUrl> url =
      ParseRtspUrl("rtsp://ad%40min:p%3Ass@[::1]:554/stream");
  ASSERT_TRUE(url.ok()) << url.status();
  EXPECT_EQ(url->host, "::1");
  EXPECT_EQ(url->url, "rtsp://[::1]:554/stream");
  ASSERT_TRUE(url->credential.has_value());
  EXPECT_EQ(url->credential->username, "ad@min");
  EXPECT_EQ(url->credential->password, "p:ss");
}

TEST(RtspOptionsTest, AppliesTheJitterBufferAndAcceptsTcp) {
  const absl::StatusOr<RtspProviderOptions> options = ApplyRtspOptions(
      {}, {{.key = "network.protocol.jitter_buffer_ms", .value = "450"},
           {.key = "network.rtsp.transport", .value = "tcp"},
           {.key = "network.rtsp.udp_fallback_timeout_ms", .value = "2000"}});
  ASSERT_TRUE(options.ok()) << options.status();
  EXPECT_EQ(options->jitter_buffer_ms, 450);
  EXPECT_EQ(options->transport, protocol::RtspTransportMode::kTcp);
  EXPECT_EQ(options->udp_fallback_timeout_ms, 2000);
  EXPECT_EQ(options->connect_timeout_ms, kDefaultRtspConnectTimeoutMs);
  EXPECT_TRUE(
      ApplyRtspOptions({}, {{.key = "network.rtsp.transport", .value = "auto"}})
          .ok());
}

TEST(RtspOptionsTest, DefaultsToAutoAndAcceptsUdp) {
  EXPECT_EQ(RtspProviderOptions{}.transport,
            protocol::RtspTransportMode::kAuto);
  const absl::StatusOr<RtspProviderOptions> options =
      ApplyRtspOptions({}, {{.key = "network.rtsp.transport", .value = "udp"}});
  ASSERT_TRUE(options.ok()) << options.status();
  EXPECT_EQ(options->transport, protocol::RtspTransportMode::kUdp);
}

TEST(RtspOptionsTest, RejectsUnknownAndOutOfRangeValues) {
  EXPECT_EQ(ApplyRtspOptions(
                {}, {{.key = "network.rtsp.transport", .value = "multicast"}})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(
      ApplyRtspOptions(
          {}, {{.key = "network.rtsp.udp_fallback_timeout_ms", .value = "499"}})
          .status()
          .code(),
      absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(ApplyRtspOptions({}, {{.key = "network.protocol.jitter_buffer_ms",
                                   .value = "5001"}})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(ApplyRtspOptions({}, {{.key = "network.protocol.jitter_buffer_ms",
                                   .value = "soon"}})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(RtspUrlTest, RejectsInvalidUrls) {
  for (const std::string_view text :
       {"http://camera.example/", "rtsp://", "rtsp://:554/stream",
        "rtsp://camera.example:0/", "rtsp://camera.example:70000/",
        "rtsp://camera.example:abc/", "rtsp://[::1/stream",
        "rtsp://user:%zz@camera.example/"}) {
    EXPECT_EQ(ParseRtspUrl(text).status().code(),
              absl::StatusCode::kInvalidArgument)
        << text;
  }
}

protocol::RtspTrack H264Track(bool with_parameter_sets) {
  protocol::RtspTrack track;
  track.index = 0;
  track.format.codec = protocol::PayloadCodec::kH264;
  if (with_parameter_sets) {
    track.format.parameter_sets = {
        Bytes({0x67, 0x42, 0x00, 0x1F, 0x95, 0xA8, 0x14, 0x01, 0x6E, 0x40}),
        Bytes({0x68, 0xCE, 0x3C, 0x80})};
  }
  return track;
}

TEST(RtspStreamInfoTest, DescribesH264FromParameterSets) {
  const absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(H264Track(true));
  ASSERT_TRUE(info.ok()) << info.status();
  EXPECT_EQ(info->track_id, 1U);
  EXPECT_EQ(info->codec, CodecId::kH264);
  EXPECT_EQ(info->codec_string, "avc1.42001f");
  EXPECT_EQ(info->nal_unit_framing, NalUnitFraming::kAnnexB);
  EXPECT_EQ(info->nal_length_size, 4);
  EXPECT_FALSE(info->codec_config.empty());
  EXPECT_EQ(info->time_base, kMicrosecondTimeBase);
  ASSERT_TRUE(std::holds_alternative<VideoInfo>(info->format));
  EXPECT_EQ(std::get<VideoInfo>(info->format).coded_width, 1280);
  EXPECT_EQ(std::get<VideoInfo>(info->format).coded_height, 720);
}

TEST(RtspStreamInfoTest, LeavesH264ParameterSetsInBandWithoutSprop) {
  const absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(H264Track(false));
  ASSERT_TRUE(info.ok()) << info.status();
  EXPECT_EQ(info->codec, CodecId::kH264);
  EXPECT_EQ(info->nal_unit_framing, NalUnitFraming::kAnnexB);
  EXPECT_TRUE(info->codec_config.empty());
  EXPECT_TRUE(info->codec_string.empty());
}

TEST(RtspStreamInfoTest, DescribesAacFromItsConfig) {
  protocol::RtspTrack track;
  track.index = 1;
  track.format.codec = protocol::PayloadCodec::kAac;
  track.format.clock_rate = 48000;
  track.format.audio_config = Bytes({0x11, 0x90});
  const absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(track);
  ASSERT_TRUE(info.ok()) << info.status();
  EXPECT_EQ(info->track_id, 2U);
  EXPECT_EQ(info->codec, CodecId::kAac);
  EXPECT_EQ(info->codec_string, "mp4a.40.2");
  EXPECT_EQ(info->aac_framing, AacFraming::kRaw);
  ASSERT_TRUE(std::holds_alternative<AudioInfo>(info->format));
  EXPECT_EQ(std::get<AudioInfo>(info->format).sample_rate, 48000);
  EXPECT_EQ(std::get<AudioInfo>(info->format).channel_count, 2);
}

TEST(RtspStreamInfoTest, RejectsTracksItCannotDescribe) {
  protocol::RtspTrack aac;
  aac.format.codec = protocol::PayloadCodec::kAac;
  EXPECT_EQ(RtspTrackStreamInfo(aac).status().code(),
            absl::StatusCode::kUnimplemented);
  aac.format.audio_config = Bytes({0x00});
  EXPECT_EQ(RtspTrackStreamInfo(aac).status().code(),
            absl::StatusCode::kDataLoss);
  protocol::RtspTrack ts;
  ts.format.codec = protocol::PayloadCodec::kMpegTs;
  EXPECT_EQ(RtspTrackStreamInfo(ts).status().code(),
            absl::StatusCode::kUnimplemented);
}

TEST(RtspSampleTest, WritesVideoAsAnnexBWithThePresentationTime) {
  const absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(H264Track(true));
  ASSERT_TRUE(info.ok());
  protocol::DepacketisedUnit unit;
  unit.parts = {Bytes({0x06, 0x01}), Bytes({0x65, 0x88})};
  unit.key_frame = true;
  const EncodedSample sample = RtspTrackSample(*info, unit, 40000);
  EXPECT_EQ(sample.track_id, 1U);
  EXPECT_EQ(View(sample),
            Bytes({0, 0, 0, 1, 0x06, 0x01, 0, 0, 0, 1, 0x65, 0x88}));
  EXPECT_EQ(sample.pts.value, 40000);
  EXPECT_FALSE(sample.dts.is_known());
  EXPECT_TRUE(sample.key_frame);
  EXPECT_FALSE(sample.discontinuity);
}

TEST(RtspSampleTest, WritesAudioAsRawFramesWithADecodeTime) {
  protocol::RtspTrack track;
  track.format.codec = protocol::PayloadCodec::kAac;
  track.format.audio_config = Bytes({0x11, 0x90});
  const absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(track);
  ASSERT_TRUE(info.ok());
  protocol::DepacketisedUnit unit;
  unit.parts = {Bytes({0x21, 0x10, 0x05})};
  unit.discontinuity = true;
  const EncodedSample sample = RtspTrackSample(*info, unit, 21333);
  EXPECT_EQ(View(sample), Bytes({0x21, 0x10, 0x05}));
  EXPECT_EQ(sample.pts.value, 21333);
  EXPECT_EQ(sample.dts, sample.pts);
  EXPECT_TRUE(sample.key_frame);
  EXPECT_TRUE(sample.discontinuity);
}

TEST(RtspFailureStatusTest, MapsEachErrorToAStatusCode) {
  using protocol::RtspErrorKind;
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kUnauthorized, 401).code(),
            absl::StatusCode::kUnauthenticated);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kForbidden, 403).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kNotFound, 404).code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kServer, 503).code(),
            absl::StatusCode::kUnavailable);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kUnsupportedMedia, 200).code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kUnsupportedTransport, 461).code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kTimeout, 0).code(),
            absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kProtocol, 0).code(),
            absl::StatusCode::kDataLoss);
  EXPECT_EQ(RtspFailureStatus(RtspErrorKind::kProtocol, 405).code(),
            absl::StatusCode::kUnavailable);
}

TEST(RtspProviderTest, DeclaresTheRtspScheme) {
  const RtspElementaryStreamProvider provider;
  EXPECT_EQ(provider.Schemes(), std::vector<std::string>{"rtsp"});
}

TEST(RtspProviderTest, RejectsInvalidRequests) {
  RtspElementaryStreamProvider provider;
  EXPECT_EQ(provider
                .Open({.url = "rtsp://camera.example/",
                       .credential = {},
                       .options = {}},
                      nullptr)
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(
      provider
          .Open({.url = "rtsp:///stream", .credential = {}, .options = {}},
                std::make_shared<Collector>())
          .status()
          .code(),
      absl::StatusCode::kInvalidArgument);
}

TEST(RtspProviderTest, PlaysVideoAndAudioOverTcp) {
  FakeRtspServer const server{ServerScript{}};
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
  EXPECT_TRUE(collector->Ended());
  const std::vector<StreamInfo> streams = collector->Streams();
  ASSERT_EQ(streams.size(), 2U);
  EXPECT_EQ(streams[0].codec, CodecId::kH264);
  EXPECT_EQ(streams[1].codec, CodecId::kAac);
  const std::vector<EncodedSample> samples = collector->Samples();
  ASSERT_EQ(samples.size(), 4U);
  std::vector<EncodedSample> video;
  std::vector<EncodedSample> audio;
  for (const EncodedSample& sample : samples) {
    (sample.track_id == 1 ? video : audio).push_back(sample);
  }
  ASSERT_EQ(video.size(), 2U);
  ASSERT_EQ(audio.size(), 2U);
  EXPECT_EQ(View(video[0]), Bytes({0, 0, 0, 1, 0x65, 0x88, 0x84, 0x21}));
  EXPECT_TRUE(video[0].key_frame);
  EXPECT_FALSE(video[1].key_frame);
  EXPECT_EQ(video[0].pts.value, 0);
  EXPECT_EQ(video[1].pts.value, 33333);
  EXPECT_EQ(View(audio[0]), Bytes({0x21, 0x10, 0x05}));
  EXPECT_EQ(audio[1].pts.value - audio[0].pts.value, 21333);
  const std::vector<std::string> methods = server.Methods();
  ASSERT_GE(methods.size(), 5U);
  EXPECT_EQ(methods[0], "OPTIONS");
  EXPECT_EQ(methods[1], "DESCRIBE");
  EXPECT_EQ(methods[2], "SETUP");
  EXPECT_EQ(methods[3], "SETUP");
  EXPECT_EQ(methods[4], "PLAY");
  const std::vector<std::string> requests = server.Requests();
  EXPECT_NE(requests[2].find("RTP/AVP/TCP;unicast;interleaved=0-1"),
            std::string::npos);
  EXPECT_NE(requests[0].find("User-Agent: Lux"), std::string::npos);
}

TEST(RtspProviderTest, AuthenticatesWithUserInformationFromTheUrl) {
  ServerScript script;
  script.expected_authorization =
      "Basic " + protocol::EncodeBase64("admin:secret");
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open({.url = server.Url("admin:secret@"),
                     .credential = std::nullopt,
                     .options = {}},
                    collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
  EXPECT_EQ(collector->Samples().size(), 4U);
  for (const std::string& request : server.Requests()) {
    EXPECT_EQ(request.find("admin:secret@"), std::string::npos);
  }
}

TEST(RtspProviderTest, PrefersTheRequestCredential) {
  ServerScript script;
  script.expected_authorization =
      "Basic " + protocol::EncodeBase64("viewer:right");
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url("viewer:wrong@"),
           .credential = Credential{.username = "viewer", .password = "right"},
           .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
}

TEST(RtspProviderTest, ReportsWrongCredentials) {
  ServerScript script;
  script.expected_authorization =
      "Basic " + protocol::EncodeBase64("admin:secret");
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(),
           .credential = Credential{.username = "admin", .password = "nope"},
           .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_EQ(collector->Error()->code(), absl::StatusCode::kUnauthenticated);
  EXPECT_EQ(collector->Error()->message().find("nope"), std::string::npos);
}

TEST(RtspProviderTest, ReportsAMissingStream) {
  ServerScript script;
  script.describe_status = 404;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_EQ(collector->Error()->code(), absl::StatusCode::kNotFound);
}

TEST(RtspProviderTest, ReportsASessionWithNoPlayableTrack) {
  ServerScript script;
  script.sdp =
      "v=0\r\ns=TS\r\nt=0 0\r\nm=video 0 RTP/AVP 33\r\na=control:track1\r\n";
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_EQ(collector->Error()->code(), absl::StatusCode::kUnimplemented);
  EXPECT_TRUE(collector->Streams().empty());
}

TEST(RtspProviderTest, DescribesH264WithoutParameterSetsForInBandDecoding) {
  ServerScript script;
  script.sdp = Sdp(false);
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_EQ(collector->Streams().size(), 2U);
  EXPECT_TRUE(collector->Streams()[0].codec_config.empty());
}

TEST(RtspProviderTest, ReportsARefusedConnection) {
  int port = 0;
  {
    FakeRtspServer const server{ServerScript{}};
    const std::string url = server.Url();
    port = std::stoi(url.substr(url.rfind(':') + 1));
  }
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = "rtsp://127.0.0.1:" + std::to_string(port) + "/stream",
           .credential = std::nullopt,
           .options = {}},
          collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_EQ(collector->Error()->code(), absl::StatusCode::kUnavailable);
}

TEST(RtspProviderTest, TimesOutWhenTheServerStaysSilent) {
  ServerScript script;
  script.silent = true;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(
      RtspProviderOptions{.connect_timeout_ms = 300,
                          .jitter_buffer_ms = 0,
                          .transport = protocol::RtspTransportMode::kTcp,
                          .crypto = nullptr});
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_EQ(collector->Error()->code(), absl::StatusCode::kDeadlineExceeded);
}

TEST(RtspProviderTest, CancelTearsDownAndStopsCallbacks) {
  ServerScript script;
  script.close_after_media = false;
  FakeRtspServer server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> stream = provider.Open(
      {.url = server.Url(), .credential = std::nullopt, .options = {}},
      collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitForStreams());
  (*stream)->Cancel();
  EXPECT_TRUE(server.WaitForMethod("TEARDOWN"));
  stream->reset();
  EXPECT_FALSE(collector->Ended());
  EXPECT_FALSE(collector->Error().has_value());
  EXPECT_FALSE(collector->LateCallback());
}

TEST(RtspProviderTest, SendsReceiverReportsOnEachRtcpChannel) {
  ServerScript script;
  script.close_after_media = false;
  FakeRtspServer server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> stream = provider.Open(
      {.url = server.Url(), .credential = std::nullopt, .options = {}},
      collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(server.WaitForReports(2));
  std::vector<uint8_t> channels = server.ReportChannels();
  std::ranges::sort(channels);
  EXPECT_EQ(channels.front(), 1);
  EXPECT_NE(std::ranges::find(channels, 3), channels.end());
  stream->reset();
  EXPECT_FALSE(collector->Error().has_value());
}

TEST(RtspProviderTest, PauseAndResumeKeepTheStreamOpen) {
  ServerScript script;
  script.close_after_media = false;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(Tcp());
  absl::StatusOr<std::unique_ptr<ElementaryStream>> stream = provider.Open(
      {.url = server.Url(), .credential = std::nullopt, .options = {}},
      collector);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(collector->WaitForStreams());
  EXPECT_TRUE((*stream)->Pause().ok());
  EXPECT_TRUE((*stream)->Resume().ok());
  auto* rtsp = dynamic_cast<RtspElementaryStream*>(stream->get());
  ASSERT_NE(rtsp, nullptr);
  EXPECT_TRUE(rtsp->Statistics().playing);
  stream->reset();
  EXPECT_FALSE(collector->Error().has_value());
}

TEST(RtspProviderTest, PlaysOverUdpAndReportsOnTheRtcpPort) {
  ServerScript script;
  script.close_after_media = false;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(
      Transport(protocol::RtspTransportMode::kUdp));
  absl::StatusOr<std::unique_ptr<ElementaryStream>> stream = provider.Open(
      {.url = server.Url(), .credential = std::nullopt, .options = {}},
      collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  EXPECT_TRUE(server.WaitForUdpReports(2));
  ASSERT_TRUE(collector->WaitForSamples(4));
  const std::vector<EncodedSample> samples = collector->Samples();
  std::vector<EncodedSample> video;
  for (const EncodedSample& sample : samples) {
    if (sample.track_id == 1) {
      video.push_back(sample);
    }
  }
  ASSERT_EQ(video.size(), 2U);
  EXPECT_EQ(View(video[0]), Bytes({0, 0, 0, 1, 0x65, 0x88, 0x84, 0x21}));
  EXPECT_EQ(video[1].pts.value, 33333);
  const std::vector<std::string> requests = server.Requests();
  ASSERT_GE(requests.size(), 4U);
  EXPECT_NE(requests[2].find("RTP/AVP;unicast;client_port="),
            std::string::npos);
  auto* rtsp = dynamic_cast<RtspElementaryStream*>(stream->get());
  ASSERT_NE(rtsp, nullptr);
  EXPECT_TRUE(rtsp->Statistics().udp);
  const auto deadline = std::chrono::steady_clock::now() + kWait;
  while (rtsp->Statistics().rtp_packets < 4U &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  EXPECT_GE(rtsp->Statistics().rtp_packets, 4U);
  stream->reset();
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
}

TEST(RtspProviderTest, AutoFallsBackToTcpWhenNoUdpMediaArrives) {
  ServerScript script;
  script.udp_media = false;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(
      Transport(protocol::RtspTransportMode::kAuto));
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
  EXPECT_EQ(collector->Samples().size(), 4U);
  EXPECT_EQ(collector->StreamAnnouncements(), 1);
  const std::vector<std::string> methods = server.Methods();
  const auto teardown = std::ranges::find(methods, "TEARDOWN");
  ASSERT_NE(teardown, methods.end());
  EXPECT_NE(std::find(teardown, methods.end(), "PLAY"), methods.end());
  const std::vector<std::string> requests = server.Requests();
  EXPECT_TRUE(std::ranges::any_of(requests, [](const std::string& request) {
    return request.find("RTP/AVP/TCP;unicast;interleaved=0-1") !=
           std::string::npos;
  }));
  auto* rtsp = dynamic_cast<RtspElementaryStream*>(stream->get());
  ASSERT_NE(rtsp, nullptr);
  EXPECT_FALSE(rtsp->Statistics().udp);
}

TEST(RtspProviderTest, AutoUsesTcpWhenTheServerRefusesUdp) {
  ServerScript script;
  script.udp_setup_status = 461;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(
      Transport(protocol::RtspTransportMode::kAuto));
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  EXPECT_FALSE(collector->Error().has_value()) << *collector->Error();
  EXPECT_EQ(collector->Samples().size(), 4U);
}

TEST(RtspProviderTest, UdpFailsWhenTheServerRefusesUdp) {
  ServerScript script;
  script.udp_setup_status = 461;
  FakeRtspServer const server(std::move(script));
  auto collector = std::make_shared<Collector>();
  RtspElementaryStreamProvider provider(
      Transport(protocol::RtspTransportMode::kUdp));
  absl::StatusOr<std::unique_ptr<ElementaryStream>> const stream =
      provider.Open(
          {.url = server.Url(), .credential = std::nullopt, .options = {}},
          collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFinished());
  ASSERT_TRUE(collector->Error().has_value());
  EXPECT_NE(collector->Error()->code(), absl::StatusCode::kOk);
  EXPECT_TRUE(collector->Samples().empty());
}

}
}
