#include "penumbra/desktop/srt_byte_stream_provider.h"

#include <netinet/in.h>
#include <srt/access_control.h>
#include <srt/srt.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/stream_provider.h"

namespace penumbra::desktop {
namespace {

constexpr size_t kMessageBytes = size_t{7} * 188;
constexpr std::string_view kPassphrase = "correct horse battery";

class Collector final : public ByteStreamCallbacks {
 public:
  absl::Status OnOpen(ByteStreamInfo info) override {
    const std::scoped_lock lock(mutex_);
    info_ = std::move(info);
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnData(ByteStreamChunk chunk) override {
    const std::scoped_lock lock(mutex_);
    const auto view = chunk.data.span();
    data_.insert(data_.end(), view.begin(), view.end());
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

  bool WaitFor(const std::function<bool()>& done) {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, std::chrono::seconds(20), done);
  }

  bool WaitForBytes(size_t count) {
    return WaitFor([this, count] { return data_.size() >= count; });
  }

  bool WaitForError() {
    return WaitFor([this] { return error_.has_value(); });
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::optional<ByteStreamInfo> info_;
  std::vector<uint8_t> data_;
  bool ended_ = false;
  std::optional<absl::Status> error_;
};

bool Eventually(const std::function<bool()>& done) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (!done()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return true;
}

std::vector<uint8_t> Message(int index) {
  std::vector<uint8_t> message(kMessageBytes);
  for (size_t i = 0; i < message.size(); ++i) {
    message[i] = static_cast<uint8_t>(i % 188 == 0 ? 0x47 : index + i);
  }
  return message;
}

uint16_t BoundPort(SRTSOCKET socket) {
  sockaddr_in address{};
  int length = sizeof(address);
  srt_getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length);
  return ntohs(address.sin_port);
}

uint16_t FreeUdpPort() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (fd < 0 ||
      bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    return 0;
  }
  socklen_t length = sizeof(address);
  getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length);
  close(fd);
  return ntohs(address.sin_port);
}

void SetBlockingLive(SRTSOCKET socket) {
  const int32_t live = SRTT_LIVE;
  srt_setsockflag(socket, SRTO_TRANSTYPE, &live, sizeof(live));
}

struct PeerOptions {
  std::optional<std::string> passphrase;
  std::string allowed_stream_id;
  int reject_code = SRT_REJX_FORBIDDEN;
  int messages = 0;
  bool close_after_sending = false;
};

PeerOptions SecuredPeer(int messages) {
  PeerOptions options;
  options.passphrase = std::string(kPassphrase);
  options.messages = messages;
  return options;
}

PeerOptions PlainPeer(int messages, bool close_after_sending) {
  PeerOptions options;
  options.messages = messages;
  options.close_after_sending = close_after_sending;
  return options;
}

PeerOptions GatedPeer(std::string allowed_stream_id, int reject_code,
                      int messages) {
  PeerOptions options;
  options.allowed_stream_id = std::move(allowed_stream_id);
  options.reject_code = reject_code;
  options.messages = messages;
  return options;
}

SrtProviderOptions ProviderOptions(SrtMode mode, int64_t latency_ms,
                                   std::string stream_id) {
  SrtProviderOptions options;
  options.mode = mode;
  options.latency_ms = latency_ms;
  options.stream_id = std::move(stream_id);
  return options;
}

class Peer {
 public:
  Peer() { srt_startup(); }
  Peer(const Peer&) = delete;
  Peer& operator=(const Peer&) = delete;
  ~Peer() {
    stop_ = true;
    if (listener_ != SRT_INVALID_SOCK) {
      srt_close(listener_);
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    srt_cleanup();
  }

  uint16_t Listen(PeerOptions options) {
    options_ = std::move(options);
    listener_ = srt_create_socket();
    SetBlockingLive(listener_);
    if (options_.passphrase.has_value()) {
      srt_setsockflag(listener_, SRTO_PASSPHRASE, options_.passphrase->data(),
                      static_cast<int>(options_.passphrase->size()));
    }
    if (!options_.allowed_stream_id.empty()) {
      srt_listen_callback(listener_, &Peer::CheckStreamId, this);
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    srt_bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    srt_listen(listener_, 1);
    thread_ = std::thread([this] { Accept(); });
    return BoundPort(listener_);
  }

  void Call(uint16_t port, PeerOptions options) {
    options_ = std::move(options);
    thread_ = std::thread([this, port] {
      while (!stop_) {
        const SRTSOCKET socket = srt_create_socket();
        SetBlockingLive(socket);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const int32_t timeout_ms = 500;
        srt_setsockflag(socket, SRTO_CONNTIMEO, &timeout_ms,
                        sizeof(timeout_ms));
        if (srt_connect(socket, reinterpret_cast<sockaddr*>(&address),
                        sizeof(address)) != SRT_ERROR) {
          Serve(socket);
          return;
        }
        srt_close(socket);
      }
    });
  }

 private:
  static int CheckStreamId(void* opaque, SRTSOCKET socket, int version,
                           const sockaddr* peer, const char* stream_id) {
    static_cast<void>(version);
    static_cast<void>(peer);
    auto* self = static_cast<Peer*>(opaque);
    if (self->options_.allowed_stream_id == stream_id) {
      return 0;
    }
    srt_setrejectreason(socket, self->options_.reject_code);
    return -1;
  }

  void Accept() {
    while (!stop_) {
      sockaddr_storage from{};
      int length = sizeof(from);
      const SRTSOCKET socket =
          srt_accept(listener_, reinterpret_cast<sockaddr*>(&from), &length);
      if (socket != SRT_INVALID_SOCK) {
        Serve(socket);
        return;
      }
    }
  }

  void Serve(SRTSOCKET socket) {
    for (int i = 0; i < options_.messages && !stop_; ++i) {
      const std::vector<uint8_t> message = Message(i);
      srt_sendmsg(socket, reinterpret_cast<const char*>(message.data()),
                  static_cast<int>(message.size()), -1, 1);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (options_.close_after_sending) {
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      srt_close(socket);
      return;
    }
    while (!stop_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    srt_close(socket);
  }

  PeerOptions options_;
  SRTSOCKET listener_ = SRT_INVALID_SOCK;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

std::vector<uint8_t> Expected(int messages) {
  std::vector<uint8_t> expected;
  for (int i = 0; i < messages; ++i) {
    const std::vector<uint8_t> message = Message(i);
    expected.insert(expected.end(), message.begin(), message.end());
  }
  return expected;
}

ByteStreamRequest Request(std::string url,
                          std::optional<std::string> passphrase = {}) {
  ByteStreamRequest request;
  request.url = std::move(url);
  if (passphrase.has_value()) {
    request.credential = Credential{.username = "", .password = *passphrase};
  }
  return request;
}

TEST(SrtUrlTest, TakesTheDefaultsWhenTheUrlHasNoParameters) {
  const absl::StatusOr<SrtEndpoint> endpoint =
      ParseSrtUrl("srt://origin.example:9000",
                  ProviderOptions(SrtMode::kCaller, 300, "#!::r=live"));
  ASSERT_TRUE(endpoint.ok()) << endpoint.status();
  EXPECT_EQ(endpoint->mode, SrtMode::kCaller);
  EXPECT_EQ(endpoint->host, "origin.example");
  EXPECT_EQ(endpoint->port, 9000);
  EXPECT_EQ(endpoint->latency_ms, 300);
  EXPECT_EQ(endpoint->connect_timeout_ms, kDefaultSrtConnectTimeoutMs);
  EXPECT_EQ(endpoint->stream_id, "#!::r=live");
}

TEST(SrtUrlTest, ReadsLibsrtParametersInMilliseconds) {
  const absl::StatusOr<SrtEndpoint> endpoint = ParseSrtUrl(
      "SRT://[::1]:9000/?mode=rendezvous&latency=400&conntimeo=1500&"
      "pbkeylen=24&streamid=%23%21%3A%3Ar%3Dcam",
      {});
  ASSERT_TRUE(endpoint.ok()) << endpoint.status();
  EXPECT_EQ(endpoint->mode, SrtMode::kRendezvous);
  EXPECT_EQ(endpoint->host, "::1");
  EXPECT_EQ(endpoint->latency_ms, 400);
  EXPECT_EQ(endpoint->connect_timeout_ms, 1500);
  EXPECT_EQ(endpoint->pbkeylen, 24);
  EXPECT_EQ(endpoint->stream_id, "#!::r=cam");
}

TEST(SrtUrlTest, SettingsOptionsSitBetweenTheDefaultsAndTheUrl) {
  const std::vector<ProtocolOption> options = {
      {.key = "network.srt.mode", .value = "rendezvous"},
      {.key = "network.srt.latency_ms", .value = "250"},
      {.key = "network.srt.connect_timeout_ms", .value = "4500"},
      {.key = "network.srt.pbkeylen", .value = "16"},
      {.key = "network.srt.streamid", .value = "#!::r=settings"},
      {.key = "network.udp.receive_buffer_bytes", .value = "1"},
  };
  const absl::StatusOr<SrtEndpoint> from_options = ParseSrtUrl(
      "srt://origin.example:9000",
      ProviderOptions(SrtMode::kCaller, 300, "#!::r=live"), options);
  ASSERT_TRUE(from_options.ok()) << from_options.status();
  EXPECT_EQ(from_options->mode, SrtMode::kRendezvous);
  EXPECT_EQ(from_options->latency_ms, 250);
  EXPECT_EQ(from_options->connect_timeout_ms, 4500);
  EXPECT_EQ(from_options->pbkeylen, 16);
  EXPECT_EQ(from_options->stream_id, "#!::r=settings");

  const absl::StatusOr<SrtEndpoint> from_url =
      ParseSrtUrl("srt://origin.example:9000?latency=600", {}, options);
  ASSERT_TRUE(from_url.ok()) << from_url.status();
  EXPECT_EQ(from_url->latency_ms, 600);
}

TEST(SrtUrlTest, RejectsOptionsOutsideTheirRange) {
  for (const ProtocolOption& option : std::vector<ProtocolOption>{
           {.key = "network.srt.mode", .value = "broadcast"},
           {.key = "network.srt.latency_ms", .value = "19"},
           {.key = "network.srt.connect_timeout_ms", .value = "soon"},
           {.key = "network.srt.pbkeylen", .value = "20"},
       }) {
    EXPECT_EQ(
        ParseSrtUrl("srt://origin.example:9000", {}, {option}).status().code(),
        absl::StatusCode::kInvalidArgument)
        << option.key;
  }
}

TEST(SrtUrlTest, ListenerMayOmitTheHost) {
  const absl::StatusOr<SrtEndpoint> endpoint =
      ParseSrtUrl("srt://:9000?mode=listener", {});
  ASSERT_TRUE(endpoint.ok()) << endpoint.status();
  EXPECT_EQ(endpoint->mode, SrtMode::kListener);
  EXPECT_TRUE(endpoint->host.empty());
}

TEST(SrtUrlTest, RejectsUrlsItCannotHonour) {
  for (const std::string_view url : {
           "srt://origin.example",
           "srt://origin.example:0",
           "srt://origin.example:9000/live",
           "srt://:9000",
           "srt://user@origin.example:9000",
           "srt://::1:9000",
           "srt://origin.example:9000?latency=120000",
           "srt://origin.example:9000?pbkeylen=17",
           "srt://origin.example:9000?mode=publisher",
           "srt://origin.example:9000?latency=200&latency=300",
           "srt://origin.example:9000?maxbw=0",
           "srt://origin.example:9000?streamid",
           "srt://origin.example:9000?streamid=%zz",
           "udp://origin.example:9000",
       }) {
    EXPECT_EQ(ParseSrtUrl(url, {}).status().code(),
              absl::StatusCode::kInvalidArgument)
        << url;
  }
}

TEST(SrtUrlTest, KeepsThePassphraseOutOfTheUrl) {
  const absl::Status status =
      ParseSrtUrl("srt://origin.example:9000?passphrase=secret-value-1", {})
          .status();
  EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(std::string(status.message()).find("secret"), std::string::npos);
}

TEST(SrtUrlTest, NeverEchoesTheStreamIdInErrors) {
  const std::string oversized(kMaxSrtStreamIdBytes + 1, 'k');
  const absl::Status status =
      ParseSrtUrl(
          absl::StrCat("srt://origin.example:9000?streamid=", oversized), {})
          .status();
  EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(std::string(status.message()).find("kkkk"), std::string::npos);
}

TEST(SrtRejectStatusTest, GivesEachRejectionItsOwnStatus) {
  EXPECT_EQ(SrtRejectStatus(SRT_REJ_BADSECRET).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(SrtRejectStatus(SRT_REJ_UNSECURE).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(SrtRejectStatus(SRT_REJ_TIMEOUT).code(),
            absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(SrtRejectStatus(SRT_REJX_FORBIDDEN).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(SrtRejectStatus(SRT_REJX_UNAUTHORIZED).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(SrtRejectStatus(SRT_REJX_NOTFOUND).code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(SrtRejectStatus(SRT_REJX_BAD_REQUEST).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(SrtRejectStatus(SRT_REJC_USERDEFINED + 7).code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(SrtRejectStatus(SRT_REJ_PEER).code(),
            absl::StatusCode::kUnavailable);
  EXPECT_NE(SrtRejectStatus(SRT_REJ_BADSECRET).message(),
            SrtRejectStatus(SRT_REJX_FORBIDDEN).message());
}

TEST(SrtProviderTest, ServesOnlyTheSrtScheme) {
  const SrtByteStreamProvider provider;
  EXPECT_EQ(provider.Schemes(), std::vector<std::string>{"srt"});
}

TEST(SrtProviderTest, RefusesRangesAndBadPassphrases) {
  SrtByteStreamProvider provider;
  ByteStreamRequest ranged = Request("srt://127.0.0.1:9000");
  ranged.offset = 10;
  EXPECT_EQ(
      provider.Open(ranged, std::make_shared<Collector>()).status().code(),
      absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(provider
                .Open(Request("srt://127.0.0.1:9000", "short"),
                      std::make_shared<Collector>())
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(
      provider.Open(Request("srt://127.0.0.1:9000"), nullptr).status().code(),
      absl::StatusCode::kInvalidArgument);
}

TEST(SrtProviderTest, CallerReceivesTheListenersTransportStream) {
  Peer peer;
  const uint16_t port = peer.Listen(SecuredPeer(200));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  absl::StatusOr<std::unique_ptr<ByteStream>> stream = provider.Open(
      Request(absl::StrCat("srt://127.0.0.1:", port, "?latency=40"),
              std::string(kPassphrase)),
      collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  const std::vector<uint8_t> expected = Expected(200);
  ASSERT_TRUE(collector->WaitForBytes(expected.size()));
  {
    const std::scoped_lock lock(collector->mutex_);
    ASSERT_TRUE(collector->info_.has_value());
    EXPECT_FALSE(collector->info_->seekable);
    EXPECT_FALSE(collector->info_->size.has_value());
    EXPECT_EQ(collector->info_->content_type, "video/mp2t");
    EXPECT_EQ(collector->data_, expected);
    EXPECT_FALSE(collector->error_.has_value());
  }
  auto* srt = dynamic_cast<SrtByteStream*>(stream->get());
  ASSERT_NE(srt, nullptr);
  ASSERT_TRUE(Eventually(
      [&] { return srt->Statistics().bytes_delivered == expected.size(); }));
  const SrtStreamStatistics statistics = srt->Statistics();
  EXPECT_TRUE(statistics.connected);
  EXPECT_GE(statistics.packets_received, 200);
  EXPECT_GE(statistics.negotiated_latency_ms, 40);
  const std::optional<TransportStatistics> transport =
      (*stream)->GetTransportStatistics();
  ASSERT_TRUE(transport.has_value());
  EXPECT_GE(transport->packets_received, 200);
  EXPECT_GE(transport->latency_ms, 40);
}

TEST(SrtProviderTest, ListenerReceivesTheCallersTransportStream) {
  const uint16_t port = FreeUdpPort();
  SrtByteStreamProvider provider(
      ProviderOptions(SrtMode::kListener, kDefaultSrtLatencyMs, ""));
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port)), collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  Peer peer;
  peer.Call(port, PlainPeer(50, false));
  const std::vector<uint8_t> expected = Expected(50);
  ASSERT_TRUE(collector->WaitForBytes(expected.size()));
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->data_, expected);
}

TEST(SrtProviderTest, WrongPassphraseIsItsOwnError) {
  Peer peer;
  const uint16_t port = peer.Listen(SecuredPeer(0));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream = provider.Open(
      Request(absl::StrCat("srt://127.0.0.1:", port), "not the passphrase"),
      collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kPermissionDenied);
  EXPECT_NE(std::string(collector->error_->message()).find("passphrase"),
            std::string::npos);
  EXPECT_FALSE(collector->info_.has_value());
}

TEST(SrtProviderTest, MissingPassphraseIsRefused) {
  Peer peer;
  const uint16_t port = peer.Listen(SecuredPeer(0));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port)), collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kPermissionDenied);
}

TEST(SrtProviderTest, RefusedStreamIdIsItsOwnError) {
  Peer peer;
  const uint16_t port =
      peer.Listen(GatedPeer("#!::r=allowed", SRT_REJX_FORBIDDEN, 0));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port,
                                         "?streamid=%23%21%3A%3Ar%3Dother")),
                    collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kPermissionDenied);
  const std::string message(collector->error_->message());
  EXPECT_NE(message.find("stream ID"), std::string::npos);
  EXPECT_EQ(message.find("other"), std::string::npos);
}

TEST(SrtProviderTest, UnknownStreamIdIsNotFound) {
  Peer peer;
  const uint16_t port =
      peer.Listen(GatedPeer("#!::r=allowed", SRT_REJX_NOTFOUND, 0));
  SrtByteStreamProvider provider(
      ProviderOptions(SrtMode::kCaller, kDefaultSrtLatencyMs, "#!::r=gone"));
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port)), collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kNotFound);
}

TEST(SrtProviderTest, AcceptedStreamIdConnects) {
  Peer peer;
  const uint16_t port =
      peer.Listen(GatedPeer("#!::r=allowed", SRT_REJX_FORBIDDEN, 10));
  SrtByteStreamProvider provider(
      ProviderOptions(SrtMode::kCaller, kDefaultSrtLatencyMs, "#!::r=allowed"));
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port)), collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  EXPECT_TRUE(collector->WaitForBytes(Expected(10).size()));
}

TEST(SrtProviderTest, SilentPeerTimesOut) {
  const uint16_t port = FreeUdpPort();
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream = provider.Open(
      Request(absl::StrCat("srt://127.0.0.1:", port, "?conntimeo=300")),
      collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kDeadlineExceeded);
}

TEST(SrtProviderTest, LostConnectionAfterDataIsAnError) {
  Peer peer;
  const uint16_t port = peer.Listen(PlainPeer(20, true));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const absl::StatusOr<std::unique_ptr<ByteStream>> stream =
      provider.Open(Request(absl::StrCat("srt://127.0.0.1:", port)), collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitForError());
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_EQ(collector->error_->code(), absl::StatusCode::kUnavailable);
  EXPECT_FALSE(collector->data_.empty());
}

TEST(SrtProviderTest, CancelDuringConnectMakesNoCallback) {
  const uint16_t port = FreeUdpPort();
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  const auto started = std::chrono::steady_clock::now();
  {
    absl::StatusOr<std::unique_ptr<ByteStream>> stream = provider.Open(
        Request(absl::StrCat("srt://127.0.0.1:", port, "?conntimeo=60000")),
        collector);
    ASSERT_TRUE(stream.ok()) << stream.status();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    (*stream)->Cancel();
  }
  EXPECT_LT(std::chrono::steady_clock::now() - started,
            std::chrono::seconds(5));
  const std::scoped_lock lock(collector->mutex_);
  EXPECT_FALSE(collector->error_.has_value());
  EXPECT_FALSE(collector->info_.has_value());
}

TEST(SrtProviderTest, PauseHoldsDeliveryUntilResume) {
  Peer peer;
  const uint16_t port = peer.Listen(PlainPeer(100, false));
  SrtByteStreamProvider provider;
  auto collector = std::make_shared<Collector>();
  absl::StatusOr<std::unique_ptr<ByteStream>> stream = provider.Open(
      Request(absl::StrCat("srt://127.0.0.1:", port, "?latency=40")),
      collector);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(collector->WaitFor([&] { return collector->info_.has_value(); }));
  ASSERT_TRUE((*stream)->Pause().ok());
  ASSERT_TRUE((*stream)->Resume().ok());
  EXPECT_TRUE(collector->WaitForBytes(Expected(100).size()));
  (*stream)->Cancel();
  EXPECT_EQ((*stream)->Pause().code(), absl::StatusCode::kFailedPrecondition);
}

}
}
