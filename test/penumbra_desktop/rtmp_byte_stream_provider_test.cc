#include "penumbra/desktop/rtmp_byte_stream_provider.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/obj_mac.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/types.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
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
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/amf0.h"
#include "penumbra/protocol/rtmp.h"
#include "rtmp_fake_server.h"
#include "umbra/base/url_redactor.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace penumbra::desktop {
namespace {

using protocol::Amf0Value;
using protocol::testing::FakeRtmpServer;

constexpr auto kWait = std::chrono::seconds(30);

class Collector final : public ByteStreamCallbacks {
 public:
  absl::Status OnOpen(ByteStreamInfo info) override {
    const std::scoped_lock lock(mutex_);
    info_ = std::move(info);
    opened_ = true;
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

  bool WaitUntil(const std::function<bool()>& predicate) {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, kWait, predicate);
  }
  bool WaitForEnd() {
    return WaitUntil([this] { return ended_ || error_.has_value(); });
  }
  bool WaitForBytes(std::size_t count) {
    return WaitUntil(
        [this, count] { return data_.size() >= count || error_.has_value(); });
  }

  std::vector<uint8_t> Data() {
    const std::scoped_lock lock(mutex_);
    return data_;
  }
  bool Opened() {
    const std::scoped_lock lock(mutex_);
    return opened_;
  }
  ByteStreamInfo Info() {
    const std::scoped_lock lock(mutex_);
    return info_;
  }
  bool Ended() {
    const std::scoped_lock lock(mutex_);
    return ended_;
  }
  std::optional<absl::Status> Error() {
    const std::scoped_lock lock(mutex_);
    return error_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable wake_;
  ByteStreamInfo info_;
  std::vector<uint8_t> data_;
  bool opened_ = false;
  bool ended_ = false;
  std::optional<absl::Status> error_;
};

class ServerIo {
 public:
  virtual ~ServerIo() = default;
  virtual bool ReadExact(std::span<uint8_t> out) = 0;
  virtual bool WriteAll(std::span<const uint8_t> data) = 0;
};

class PlainIo final : public ServerIo {
 public:
  explicit PlainIo(int fd) : fd_(fd) {}
  bool ReadExact(std::span<uint8_t> out) override {
    while (!out.empty()) {
      const auto got = recv(fd_, out.data(), out.size(), 0);
      if (got <= 0) {
        return false;
      }
      out = out.subspan(static_cast<std::size_t>(got));
    }
    return true;
  }
  bool WriteAll(std::span<const uint8_t> data) override {
    while (!data.empty()) {
      const auto sent = send(fd_, data.data(), data.size(), 0);
      if (sent <= 0) {
        return false;
      }
      data = data.subspan(static_cast<std::size_t>(sent));
    }
    return true;
  }

 private:
  int fd_;
};

class TlsIo final : public ServerIo {
 public:
  explicit TlsIo(SSL* ssl) : ssl_(ssl) {}
  bool ReadExact(std::span<uint8_t> out) override {
    while (!out.empty()) {
      std::size_t got = 0;
      if (SSL_read_ex(ssl_, out.data(), out.size(), &got) != 1) {
        return false;
      }
      out = out.subspan(got);
    }
    return true;
  }
  bool WriteAll(std::span<const uint8_t> data) override {
    std::size_t written = 0;
    return SSL_write_ex(ssl_, data.data(), data.size(), &written) == 1;
  }

 private:
  SSL* ssl_;
};

struct TlsMaterial {
  std::string pem;
  EVP_PKEY* key = nullptr;
  X509* certificate = nullptr;
  SSL_CTX* context = nullptr;

  TlsMaterial() = default;
  TlsMaterial(const TlsMaterial&) = delete;
  TlsMaterial& operator=(const TlsMaterial&) = delete;
  ~TlsMaterial() {
    SSL_CTX_free(context);
    X509_free(certificate);
    EVP_PKEY_free(key);
  }
};

std::unique_ptr<TlsMaterial> MakeTlsMaterial(const char* alternative_name) {
  auto material = std::make_unique<TlsMaterial>();
  material->key = EVP_EC_gen("P-256");
  material->certificate = X509_new();
  if (material->key == nullptr || material->certificate == nullptr) {
    return nullptr;
  }
  X509* certificate = material->certificate;
  X509_set_version(certificate, 2);
  ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
  X509_gmtime_adj(X509_getm_notBefore(certificate), -3600);
  X509_gmtime_adj(X509_getm_notAfter(certificate), 86400);
  X509_set_pubkey(certificate, material->key);
  X509_NAME* name = X509_get_subject_name(certificate);
  X509_NAME_add_entry_by_txt(
      name, "CN", MBSTRING_ASC,
      reinterpret_cast<const unsigned char*>("localhost"), -1, -1, 0);
  X509_set_issuer_name(certificate, name);
  X509V3_CTX extension_context;
  X509V3_set_ctx_nodb(&extension_context);
  X509V3_set_ctx(&extension_context, certificate, certificate, nullptr, nullptr,
                 0);
  X509_EXTENSION* extension = X509V3_EXT_conf_nid(
      nullptr, &extension_context, NID_subject_alt_name, alternative_name);
  if (extension == nullptr || X509_add_ext(certificate, extension, -1) != 1) {
    X509_EXTENSION_free(extension);
    return nullptr;
  }
  X509_EXTENSION_free(extension);
  if (X509_sign(certificate, material->key, EVP_sha256()) == 0) {
    return nullptr;
  }
  BIO* bio = BIO_new(BIO_s_mem());
  PEM_write_bio_X509(bio, certificate);
  const char* data = nullptr;
  const int64_t size = BIO_get_mem_data(bio, &data);
  material->pem.assign(data, static_cast<std::size_t>(size));
  BIO_free(bio);
  material->context = SSL_CTX_new(TLS_server_method());
  if (material->context == nullptr ||
      SSL_CTX_use_certificate(material->context, certificate) != 1 ||
      SSL_CTX_use_PrivateKey(material->context, material->key) != 1) {
    return nullptr;
  }
  return material;
}

struct ServerScript {
  std::string play_code = "NetStream.Play.Start";
  std::string play_level = "status";
  std::vector<std::vector<uint8_t>> frames;
  std::string final_code = "NetStream.Play.Stop";
  uint32_t chunk_size = 128;
  bool answer_handshake = true;
  bool close_before_play = false;
  bool hold_open = false;
};

class TestServer {
 public:
  explicit TestServer(ServerScript script, TlsMaterial* tls = nullptr)
      : script_(std::move(script)),
        tls_(tls),
        listener_(::socket(AF_INET, SOCK_STREAM, 0)) {
    if (listener_ < 0) {
      ADD_FAILURE() << "cannot create the listener";
      return;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    address.sin_port = 0;
    EXPECT_EQ(::bind(listener_, reinterpret_cast<sockaddr*>(&address),
                     sizeof(address)),
              0);
    EXPECT_EQ(::listen(listener_, 4), 0);
    socklen_t length = sizeof(address);
    getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length);
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { Serve(); });
  }

  TestServer(const TestServer&) = delete;
  TestServer& operator=(const TestServer&) = delete;

  ~TestServer() {
    stopping_ = true;
    shutdown(listener_, SHUT_RDWR);
    close(listener_);
    const int client = client_fd_;
    if (client >= 0) {
      shutdown(client, SHUT_RDWR);
    }
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  [[nodiscard]] int Port() const { return port_; }
  [[nodiscard]] std::string Url(std::string_view path,
                                std::string_view scheme = "rtmp",
                                std::string_view host = "127.0.0.1") const {
    return absl::StrCat(scheme, "://", host, ":", port_, "/", path);
  }

 private:
  struct Message {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
    uint32_t chunk_stream = 0;
    uint32_t stream_id = 0;
  };

  static std::optional<Message> ReadMessage(ServerIo& io) {
    std::array<uint8_t, 12> header{};
    if (!io.ReadExact(header)) {
      return std::nullopt;
    }
    Message message;
    message.chunk_stream = header[0] & 0x3F;
    const uint32_t length = (static_cast<uint32_t>(header[4]) << 16) |
                            (static_cast<uint32_t>(header[5]) << 8) |
                            static_cast<uint32_t>(header[6]);
    message.type = header[7];
    message.stream_id = static_cast<uint32_t>(header[8]) |
                        (static_cast<uint32_t>(header[9]) << 8);
    uint32_t remaining = length;
    while (remaining > 0) {
      const uint32_t take = std::min<uint32_t>(remaining, 128);
      std::vector<uint8_t> part(take);
      if (!io.ReadExact(part)) {
        return std::nullopt;
      }
      message.payload.insert(message.payload.end(), part.begin(), part.end());
      remaining -= take;
      if (remaining > 0) {
        std::array<uint8_t, 1> continuation{};
        if (!io.ReadExact(continuation)) {
          return std::nullopt;
        }
      }
    }
    return message;
  }

  static std::optional<Message> ReadMessageOfType(ServerIo& io, uint8_t type) {
    while (true) {
      std::optional<Message> message = ReadMessage(io);
      if (!message.has_value() || message->type == type) {
        return message;
      }
    }
  }

  void Serve() {
    sockaddr_in peer{};
    socklen_t length = sizeof(peer);
    const int client =
        ::accept(listener_, reinterpret_cast<sockaddr*>(&peer), &length);
    if (client < 0) {
      return;
    }
    client_fd_ = client;
#ifdef SO_NOSIGPIPE
    const int on = 1;
    setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    constexpr int kSigPipe = 13;
    static_cast<void>(std::signal(kSigPipe, SIG_IGN));
#endif
    std::unique_ptr<ServerIo> io;
    SSL* ssl = nullptr;
    if (tls_ != nullptr) {
      ssl = SSL_new(tls_->context);
      SSL_set_fd(ssl, client);
      if (SSL_accept(ssl) != 1) {
        SSL_free(ssl);
        close(client);
        client_fd_ = -1;
        return;
      }
      io = std::make_unique<TlsIo>(ssl);
    }
    if (io == nullptr) {
      io = std::make_unique<PlainIo>(client);
    }
    Session(*io);
    if (ssl != nullptr) {
      SSL_free(ssl);
    }
    client_fd_ = -1;
    close(client);
  }

  void Session(ServerIo& io) {
    std::vector<uint8_t> hello(1 + protocol::kRtmpHandshakeSize);
    if (!io.ReadExact(hello) || !script_.answer_handshake) {
      std::array<uint8_t, 1> sink{};
      while (io.ReadExact(sink)) {
      }
      return;
    }
    std::vector<uint8_t> reply = protocol::testing::ServerHello();
    const std::vector<uint8_t> echo = protocol::testing::ServerEcho(hello);
    reply.insert(reply.end(), echo.begin(), echo.end());
    std::vector<uint8_t> echoed(protocol::kRtmpHandshakeSize);
    if (!io.WriteAll(reply) || !io.ReadExact(echoed)) {
      return;
    }
    const FakeRtmpServer server;
    if (!ReadMessageOfType(io, 20).has_value()) {
      return;
    }
    if (script_.close_before_play) {
      return;
    }
    std::vector<uint8_t> out = server.WindowAckSize(2500000);
    const std::vector<uint8_t> bandwidth = server.PeerBandwidth(2500000);
    out.insert(out.end(), bandwidth.begin(), bandwidth.end());
    const std::vector<uint8_t> connected = server.ConnectResult();
    out.insert(out.end(), connected.begin(), connected.end());
    if (!io.WriteAll(out) || !ReadMessageOfType(io, 20).has_value()) {
      return;
    }
    if (!io.WriteAll(server.CreateStreamResult(1.0))) {
      return;
    }
    const std::optional<Message> play = ReadMessageOfType(io, 20);
    if (!play.has_value()) {
      return;
    }
    const std::vector<Amf0Value> arguments =
        protocol::ReadAmf0Values(play->payload);
    if (arguments.size() < 4 || arguments[3].text != "stream?token=abc") {
      return;
    }
    FakeRtmpServer media(script_.chunk_size);
    out = media.SetChunkSize(script_.chunk_size);
    const std::vector<uint8_t> status =
        media.Status(script_.play_code, script_.play_level);
    out.insert(out.end(), status.begin(), status.end());
    for (const std::vector<uint8_t>& frame : script_.frames) {
      out.insert(out.end(), frame.begin(), frame.end());
    }
    if (script_.play_code == "NetStream.Play.Start" &&
        !script_.final_code.empty() && !script_.hold_open) {
      const std::vector<uint8_t> done = media.Status(script_.final_code);
      out.insert(out.end(), done.begin(), done.end());
    }
    if (!io.WriteAll(out)) {
      return;
    }
    if (script_.hold_open) {
      std::array<uint8_t, 1> sink{};
      while (io.ReadExact(sink)) {
      }
    }
  }

  ServerScript script_;
  TlsMaterial* tls_;
  int listener_;
  int port_ = 0;
  std::atomic<int> client_fd_{-1};
  std::atomic<bool> stopping_{false};
  std::thread thread_;
};

std::vector<uint8_t> Payload(std::size_t size, uint8_t seed) {
  std::vector<uint8_t> out(size);
  for (std::size_t i = 0; i < size; ++i) {
    out[i] = static_cast<uint8_t>(seed + (i * 13));
  }
  return out;
}

std::vector<uint8_t> ExpectedFlv(
    const std::vector<
        std::pair<std::pair<uint8_t, uint32_t>, std::vector<uint8_t>>>& tags) {
  std::vector<uint8_t> flv = {'F', 'L', 'V', 1, 5, 0, 0, 0, 9, 0, 0, 0, 0};
  for (const auto& tag : tags) {
    flv.push_back(tag.first.first);
    protocol::testing::AppendU24(flv, static_cast<uint32_t>(tag.second.size()));
    protocol::testing::AppendU24(flv, tag.first.second & 0xFFFFFF);
    flv.push_back(static_cast<uint8_t>(tag.first.second >> 24));
    protocol::testing::AppendU24(flv, 0);
    flv.insert(flv.end(), tag.second.begin(), tag.second.end());
    protocol::testing::AppendU32(flv,
                                 static_cast<uint32_t>(11 + tag.second.size()));
  }
  return flv;
}

ByteStreamRequest Request(std::string url) {
  ByteStreamRequest request;
  request.url = std::move(url);
  return request;
}

RtmpProviderOptions FastOptions() {
  RtmpProviderOptions options;
  options.connect_timeout_ms = 20000;
  return options;
}

TEST(RtmpOptionsTest, TheConnectTimeoutOptionReplacesTheDefault) {
  const absl::StatusOr<RtmpProviderOptions> applied = ApplyRtmpOptions(
      {.connect_timeout_ms = 10000, .ca_bundle_path = "/ca.pem"},
      {{.key = "network.srt.latency_ms", .value = "250"},
       {.key = "network.rtmp.connect_timeout_ms", .value = "2500"}});
  ASSERT_TRUE(applied.ok()) << applied.status();
  EXPECT_EQ(applied->connect_timeout_ms, 2500);
  EXPECT_EQ(applied->ca_bundle_path, "/ca.pem");

  for (const std::string value : {"0", "600001", "fast"}) {
    EXPECT_EQ(ApplyRtmpOptions({}, {{.key = "network.rtmp.connect_timeout_ms",
                                     .value = value}})
                  .status()
                  .code(),
              absl::StatusCode::kInvalidArgument)
        << value;
  }
}

TEST(RtmpProviderTest, DeclaresItsSchemesAndResolvesThroughTheRegistry) {
  const RtmpByteStreamProvider provider;
  EXPECT_EQ(provider.Schemes(), (std::vector<std::string>{"rtmp", "rtmps"}));
  auto registry = std::make_shared<umbra::source::SchemeRegistry>();
  ASSERT_TRUE(
      registry->RegisterByteStream(std::make_shared<RtmpByteStreamProvider>())
          .ok());
  const umbra::source::SourceResolver resolver(
      registry, std::make_shared<umbra::base::UrlRedactor>());
  const auto resolved = resolver.Resolve("rtmp://media.test/live/stream");
  ASSERT_TRUE(resolved.ok());
  EXPECT_EQ(resolved->kind, umbra::source::ProviderKind::kByteStream);
  EXPECT_TRUE(resolver.Resolve("rtmps://media.test/live/stream").ok());
}

TEST(RtmpProviderTest, RejectsUnsupportedRequests) {
  RtmpByteStreamProvider provider;
  const auto callbacks = std::make_shared<Collector>();
  EXPECT_EQ(
      provider.Open(Request("rtmp://host/app/stream"), nullptr).status().code(),
      absl::StatusCode::kInvalidArgument);
  ByteStreamRequest ranged = Request("rtmp://host/app/stream");
  ranged.offset = 10;
  EXPECT_EQ(provider.Open(ranged, callbacks).status().code(),
            absl::StatusCode::kInvalidArgument);
  ranged.offset = 0;
  ranged.length = 10;
  EXPECT_EQ(provider.Open(ranged, callbacks).status().code(),
            absl::StatusCode::kInvalidArgument);
  ByteStreamRequest credentialed = Request("rtmp://host/app/stream");
  credentialed.credential = Credential{.username = "user", .password = "pw"};
  const auto rejected = provider.Open(credentialed, callbacks);
  EXPECT_EQ(rejected.status().code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(rejected.status().message().find("pw"), std::string::npos);
  for (const char* url : {"rtmp://host", "rtmp://host/app", "http://host/a/b",
                          "rtmp://host:0/a/b"}) {
    EXPECT_EQ(provider.Open(Request(url), callbacks).status().code(),
              absl::StatusCode::kInvalidArgument)
        << url;
  }
}

TEST(RtmpProviderTest, PlaysAStreamAsFlv) {
  ServerScript script;
  std::vector<std::pair<std::pair<uint8_t, uint32_t>, std::vector<uint8_t>>>
      tags;
  const FakeRtmpServer media(4096);
  uint32_t timestamp = 0;
  for (int i = 0; i < 20; ++i) {
    const std::vector<uint8_t> video = Payload(i == 0 ? 9000 : 300, i);
    const std::vector<uint8_t> audio = Payload(40, i + 100);
    script.frames.push_back(media.Message(6, 9, 1, timestamp, video));
    script.frames.push_back(media.Message(4, 8, 1, timestamp, audio));
    tags.push_back({{9, timestamp}, video});
    tags.push_back({{8, timestamp}, audio});
    timestamp += 40;
  }
  script.chunk_size = 4096;
  const TestServer server(script);
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(callbacks->WaitForEnd());
  EXPECT_FALSE(callbacks->Error().has_value());
  EXPECT_TRUE(callbacks->Opened());
  EXPECT_FALSE(callbacks->Info().seekable);
  EXPECT_EQ(callbacks->Info().content_type, "video/x-flv");
  EXPECT_EQ(callbacks->Data(), ExpectedFlv(tags));
  const auto* rtmp = dynamic_cast<RtmpByteStream*>(stream->get());
  ASSERT_NE(rtmp, nullptr);
  const RtmpStreamStatistics statistics = rtmp->Statistics();
  EXPECT_EQ(statistics.protocol.video_tags, 20U);
  EXPECT_EQ(statistics.protocol.audio_tags, 20U);
  EXPECT_EQ(statistics.bytes_delivered, callbacks->Data().size());
}

TEST(RtmpProviderTest, ReportsAMissingStream) {
  ServerScript script;
  script.play_code = "NetStream.Play.StreamNotFound";
  script.play_level = "error";
  const TestServer server(script);
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Error()->code(), absl::StatusCode::kNotFound);
  EXPECT_EQ(callbacks->Error()->message().find("token"), std::string::npos);
  EXPECT_FALSE(callbacks->Opened());
}

TEST(RtmpProviderTest, ReportsAClosedConnectionBeforePlayback) {
  ServerScript script;
  script.close_before_play = true;
  const TestServer server(script);
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Error()->code(), absl::StatusCode::kUnavailable);
}

TEST(RtmpProviderTest, ReportsARefusedConnection) {
  int port = 0;
  {
    const ServerScript script;
    const TestServer server(script);
    port = server.Port();
  }
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream = provider.Open(
      Request(absl::StrCat("rtmp://127.0.0.1:", port, "/live/stream")),
      callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Error()->code(), absl::StatusCode::kUnavailable);
}

TEST(RtmpProviderTest, TimesOutWhenTheServerStaysSilent) {
  ServerScript script;
  script.answer_handshake = false;
  const TestServer server(script);
  RtmpProviderOptions options;
  options.connect_timeout_ms = 100;
  RtmpByteStreamProvider provider(options);
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Error()->code(), absl::StatusCode::kDeadlineExceeded);
}

TEST(RtmpProviderTest, CancelStopsAStreamThatIsStillOpen) {
  ServerScript script;
  script.hold_open = true;
  const FakeRtmpServer media;
  script.frames.push_back(media.Message(6, 9, 1, 0, Payload(64, 1)));
  const TestServer server(script);
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForBytes(13 + 11 + 64 + 4));
  (*stream)->Cancel();
  EXPECT_EQ((*stream)->Pause().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ((*stream)->Resume().code(), absl::StatusCode::kFailedPrecondition);
  stream->reset();
  EXPECT_FALSE(callbacks->Ended());
  EXPECT_FALSE(callbacks->Error().has_value());
}

TEST(RtmpProviderTest, PausedStreamsResumeWithoutLosingData) {
  ServerScript script;
  script.hold_open = true;
  const FakeRtmpServer media;
  for (int i = 0; i < 4; ++i) {
    script.frames.push_back(media.Message(6, 9, 1, (40 * i), Payload(500, i)));
  }
  const TestServer server(script);
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream =
      provider.Open(Request(server.Url("live/stream?token=abc")), callbacks);
  ASSERT_TRUE(stream.ok());
  EXPECT_TRUE((*stream)->Pause().ok());
  EXPECT_TRUE((*stream)->Resume().ok());
  ASSERT_TRUE(callbacks->WaitForBytes(13 + (4 * (11 + 500 + 4))));
  EXPECT_EQ(callbacks->Data().size(), 13U + (4 * (11 + 500 + 4)));
}

class TempFile {
 public:
  explicit TempFile(const std::string& contents) {
    static std::atomic<int> counter{0};
    path_ = std::filesystem::temp_directory_path() /
            absl::StrCat("lux_rtmp_test_", ::getpid(), "_", counter++, ".pem");
    std::ofstream(path_) << contents;
  }
  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;
  ~TempFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }
  [[nodiscard]] std::string Path() const { return path_.string(); }

 private:
  std::filesystem::path path_;
};

ServerScript TlsScript() {
  ServerScript script;
  const FakeRtmpServer media;
  script.frames.push_back(media.Message(6, 9, 1, 0, Payload(2000, 4)));
  return script;
}

TEST(RtmpProviderTlsTest, PlaysOverTlsWhenTheCertificateIsTrusted) {
  const auto material = MakeTlsMaterial("DNS:localhost");
  ASSERT_NE(material, nullptr);
  const TempFile bundle(material->pem);
  const TestServer server(TlsScript(), material.get());
  RtmpProviderOptions options = FastOptions();
  options.ca_bundle_path = bundle.Path();
  RtmpByteStreamProvider provider(options);
  const auto callbacks = std::make_shared<Collector>();
  auto stream = provider.Open(
      Request(server.Url("live/stream?token=abc", "rtmps", "localhost")),
      callbacks);
  ASSERT_TRUE(stream.ok()) << stream.status();
  ASSERT_TRUE(callbacks->WaitForEnd());
  EXPECT_FALSE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Data(), ExpectedFlv({{{9, 0}, Payload(2000, 4)}}));
}

TEST(RtmpProviderTlsTest, RejectsAnUntrustedCertificate) {
  const auto material = MakeTlsMaterial("DNS:localhost");
  ASSERT_NE(material, nullptr);
  const TestServer server(TlsScript(), material.get());
  RtmpByteStreamProvider provider(FastOptions());
  const auto callbacks = std::make_shared<Collector>();
  auto stream = provider.Open(
      Request(server.Url("live/stream?token=abc", "rtmps", "localhost")),
      callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_EQ(callbacks->Error()->code(), absl::StatusCode::kUnavailable);
  EXPECT_NE(callbacks->Error()->message().find("TLS"), std::string::npos);
  EXPECT_TRUE(callbacks->Data().empty());
}

TEST(RtmpProviderTlsTest, RejectsACertificateForAnotherName) {
  const auto material = MakeTlsMaterial("DNS:localhost");
  ASSERT_NE(material, nullptr);
  const TempFile bundle(material->pem);
  const TestServer server(TlsScript(), material.get());
  RtmpProviderOptions options = FastOptions();
  options.ca_bundle_path = bundle.Path();
  RtmpByteStreamProvider provider(options);
  const auto callbacks = std::make_shared<Collector>();
  auto stream = provider.Open(
      Request(server.Url("live/stream?token=abc", "rtmps", "127.0.0.1")),
      callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  ASSERT_TRUE(callbacks->Error().has_value());
  EXPECT_NE(callbacks->Error()->message().find("TLS"), std::string::npos);
  EXPECT_TRUE(callbacks->Data().empty());
}

TEST(RtmpProviderTlsTest, AcceptsACertificateForAnIpAddress) {
  const auto material = MakeTlsMaterial("IP:127.0.0.1");
  ASSERT_NE(material, nullptr);
  const TempFile bundle(material->pem);
  const TestServer server(TlsScript(), material.get());
  RtmpProviderOptions options = FastOptions();
  options.ca_bundle_path = bundle.Path();
  RtmpByteStreamProvider provider(options);
  const auto callbacks = std::make_shared<Collector>();
  auto stream = provider.Open(
      Request(server.Url("live/stream?token=abc", "rtmps", "127.0.0.1")),
      callbacks);
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(callbacks->WaitForEnd());
  EXPECT_FALSE(callbacks->Error().has_value());
  EXPECT_FALSE(callbacks->Data().empty());
}

}
}
