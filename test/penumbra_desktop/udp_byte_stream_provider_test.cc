#include "penumbra/desktop/udp_byte_stream_provider.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/url_redactor.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace penumbra::desktop {
namespace {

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
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    std::unique_lock lock(mutex_);
    while (!done()) {
      if (wake_.wait_until(
              lock, std::min(deadline, std::chrono::steady_clock::now() +
                                           std::chrono::milliseconds(5))) ==
              std::cv_status::timeout &&
          std::chrono::steady_clock::now() >= deadline) {
        return done();
      }
    }
    return true;
  }

  bool WaitForBytes(size_t count) {
    return WaitFor([this, count] { return data_.size() >= count; });
  }

  std::vector<uint8_t> Data() {
    const std::scoped_lock lock(mutex_);
    return data_;
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::optional<ByteStreamInfo> info_;
  std::vector<uint8_t> data_;
  bool ended_ = false;
  std::optional<absl::Status> error_;
};

class Socket {
 public:
  explicit Socket(int family) : fd_(socket(family, SOCK_DGRAM, 0)) {}
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  ~Socket() {
    if (fd_ >= 0) {
      close(fd_);
    }
  }
  [[nodiscard]] int Descriptor() const { return fd_; }

 private:
  int fd_;
};

uint16_t ToNetworkOrder(uint16_t value) {
  if constexpr (std::endian::native == std::endian::big) {
    return value;
  } else {
    return static_cast<uint16_t>((value << 8) | (value >> 8));
  }
}

uint16_t FromNetworkOrder(uint16_t value) { return ToNetworkOrder(value); }

uint16_t FreePort() {
  const Socket probe(AF_INET);
  EXPECT_GE(probe.Descriptor(), 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
  EXPECT_EQ(bind(probe.Descriptor(), reinterpret_cast<sockaddr*>(&address),
                 sizeof(address)),
            0);
  auto length = static_cast<decltype(addrinfo::ai_addrlen)>(sizeof(address));
  EXPECT_EQ(getsockname(probe.Descriptor(),
                        reinterpret_cast<sockaddr*>(&address), &length),
            0);
  return FromNetworkOrder(address.sin_port);
}

bool SendTo(const Socket& sender, const char* host, uint16_t port,
            const std::vector<uint8_t>& bytes) {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = ToNetworkOrder(port);
  inet_pton(AF_INET, host, &address.sin_addr);
  const auto sent =
      sendto(sender.Descriptor(), bytes.data(), bytes.size(), 0,
             reinterpret_cast<sockaddr*>(&address), sizeof(address));
  return static_cast<size_t>(sent) == bytes.size();
}

constexpr size_t kTransportPacketBytes = 188;
constexpr uint8_t kRtpMpegTransportPayloadType = 33;

std::vector<uint8_t> TransportPackets(size_t count, uint8_t seed) {
  std::vector<uint8_t> bytes(count * kTransportPacketBytes);
  for (size_t i = 0; i < bytes.size(); ++i) {
    bytes[i] =
        static_cast<uint8_t>(i % kTransportPacketBytes == 0 ? 0x47 : seed + i);
  }
  return bytes;
}

std::vector<uint8_t> RtpDatagram(uint16_t sequence,
                                 const std::vector<uint8_t>& payload,
                                 uint32_t ssrc = 0x01020304) {
  std::vector<uint8_t> bytes = {0x80,
                                kRtpMpegTransportPayloadType,
                                static_cast<uint8_t>(sequence >> 8),
                                static_cast<uint8_t>(sequence & 0xff),
                                0,
                                0,
                                0,
                                0,
                                static_cast<uint8_t>(ssrc >> 24),
                                static_cast<uint8_t>(ssrc >> 16),
                                static_cast<uint8_t>(ssrc >> 8),
                                static_cast<uint8_t>(ssrc)};
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  return bytes;
}

struct Opened {
  std::unique_ptr<ByteStream> stream;
  std::shared_ptr<Collector> collector;

  [[nodiscard]] UdpStreamStatistics Statistics() const {
    return dynamic_cast<UdpByteStream*>(stream.get())->Statistics();
  }
};

absl::StatusOr<Opened> OpenUrl(const std::string& url,
                               UdpProviderOptions options = {}) {
  UdpByteStreamProvider provider(std::move(options));
  auto collector = std::make_shared<Collector>();
  ByteStreamRequest request;
  request.url = url;
  auto stream = provider.Open(std::move(request), collector);
  if (!stream.ok()) {
    return stream.status();
  }
  return Opened{.stream = *std::move(stream), .collector = collector};
}

std::string UnicastUrl(const char* scheme, uint16_t port,
                       const std::string& options = "") {
  return std::string(scheme) + "://127.0.0.1:" + std::to_string(port) + options;
}

TEST(UdpUrlTest, ParsesListenForms) {
  const UdpProviderOptions defaults;
  auto multicast = ParseUdpUrl("udp://@239.0.0.1:1234", defaults);
  ASSERT_TRUE(multicast.ok());
  EXPECT_FALSE(multicast->rtp);
  EXPECT_EQ(multicast->host, "239.0.0.1");
  EXPECT_EQ(multicast->port, 1234);
  EXPECT_TRUE(multicast->multicast_interface.empty());
  EXPECT_TRUE(multicast->sources.empty());
  EXPECT_EQ(multicast->receive_buffer_bytes, kDefaultUdpReceiveBufferBytes);
  EXPECT_EQ(multicast->jitter_buffer_ms, kDefaultUdpJitterBufferMs);

  auto any = ParseUdpUrl("udp://@:5000", defaults);
  ASSERT_TRUE(any.ok());
  EXPECT_TRUE(any->host.empty());

  auto rtp = ParseUdpUrl("RTP://host.test:5004/", defaults);
  ASSERT_TRUE(rtp.ok());
  EXPECT_TRUE(rtp->rtp);
  EXPECT_EQ(rtp->host, "host.test");

  auto v6 = ParseUdpUrl("udp://[ff02::1]:9", defaults);
  ASSERT_TRUE(v6.ok());
  EXPECT_EQ(v6->host, "ff02::1");
  EXPECT_EQ(v6->port, 9);
}

TEST(UdpUrlTest, UrlOptionsOverrideTheSettings) {
  const UdpProviderOptions defaults = {.multicast_interface = "en0",
                                       .source_filter = "10.0.0.1, 10.0.0.2",
                                       .receive_buffer_bytes = 100000};
  auto inherited = ParseUdpUrl("udp://@239.0.0.1:1234", defaults);
  ASSERT_TRUE(inherited.ok());
  EXPECT_EQ(inherited->multicast_interface, "en0");
  EXPECT_EQ(inherited->sources,
            (std::vector<std::string>{"10.0.0.1", "10.0.0.2"}));
  EXPECT_EQ(inherited->receive_buffer_bytes, 100000);

  auto overridden = ParseUdpUrl(
      "udp://@239.0.0.1:1234?interface=lo0&source=192.0.2.1,192.0.2.2&"
      "source=192.0.2.3&buffer_size=262144",
      defaults);
  ASSERT_TRUE(overridden.ok());
  EXPECT_EQ(overridden->multicast_interface, "lo0");
  EXPECT_EQ(overridden->sources,
            (std::vector<std::string>{"192.0.2.1", "192.0.2.2", "192.0.2.3"}));
  EXPECT_EQ(overridden->receive_buffer_bytes, 262144);
}

TEST(UdpUrlTest, SettingsOptionsSitBetweenTheDefaultsAndTheUrl) {
  const std::vector<ProtocolOption> options = {
      {.key = "network.udp.multicast_interface", .value = "eth1"},
      {.key = "network.udp.multicast.source_filter", .value = "192.0.2.9"},
      {.key = "network.udp.receive_buffer_bytes", .value = "131072"},
      {.key = "network.protocol.jitter_buffer_ms", .value = "400"},
      {.key = "network.srt.latency_ms", .value = "250"},
  };
  UdpProviderOptions defaults;
  defaults.multicast_interface = "en0";
  auto from_options = ParseUdpUrl("rtp://@239.0.0.1:1234", defaults, options);
  ASSERT_TRUE(from_options.ok()) << from_options.status();
  EXPECT_EQ(from_options->multicast_interface, "eth1");
  EXPECT_EQ(from_options->sources, (std::vector<std::string>{"192.0.2.9"}));
  EXPECT_EQ(from_options->receive_buffer_bytes, 131072);
  EXPECT_EQ(from_options->jitter_buffer_ms, 400);

  auto from_url =
      ParseUdpUrl("udp://@239.0.0.1:1234?interface=lo0", {}, options);
  ASSERT_TRUE(from_url.ok()) << from_url.status();
  EXPECT_EQ(from_url->multicast_interface, "lo0");
}

TEST(UdpUrlTest, RejectsOptionsThatAreNotNumbersOrInRange) {
  for (const ProtocolOption& option : std::vector<ProtocolOption>{
           {.key = "network.udp.receive_buffer_bytes", .value = "lots"},
           {.key = "network.udp.receive_buffer_bytes", .value = "1"},
           {.key = "network.protocol.jitter_buffer_ms", .value = "-5"},
       }) {
    EXPECT_FALSE(ParseUdpUrl("udp://@239.0.0.1:1234", {}, {option}).ok())
        << option.key << "=" << option.value;
  }
}

TEST(UdpUrlTest, TheJitterBufferComesFromTheSettingsAndIsBounded) {
  UdpProviderOptions options;
  options.jitter_buffer_ms = 350;
  auto configured = ParseUdpUrl("rtp://@239.0.0.1:1234", options);
  ASSERT_TRUE(configured.ok());
  EXPECT_EQ(configured->jitter_buffer_ms, 350);

  options.jitter_buffer_ms = 0;
  EXPECT_TRUE(ParseUdpUrl("rtp://@239.0.0.1:1234", options).ok());
  options.jitter_buffer_ms = kMaxUdpJitterBufferMs;
  EXPECT_TRUE(ParseUdpUrl("rtp://@239.0.0.1:1234", options).ok());
  for (const int64_t invalid : {int64_t{-1}, kMaxUdpJitterBufferMs + 1}) {
    options.jitter_buffer_ms = invalid;
    EXPECT_FALSE(ParseUdpUrl("rtp://@239.0.0.1:1234", options).ok()) << invalid;
  }
}

TEST(UdpUrlTest, RejectsInvalidUrls) {
  const UdpProviderOptions defaults;
  for (const char* url :
       {"239.0.0.1:1234", "http://239.0.0.1:1234", "udp://239.0.0.1",
        "udp://239.0.0.1:0", "udp://239.0.0.1:70000", "udp://239.0.0.1:x",
        "udp://::1:1234", "udp://[::1]1234", "udp://239.0.0.1:1234/path",
        "udp://239.0.0.1:1234?unknown=1", "udp://239.0.0.1:1234?interface",
        "udp://239.0.0.1:1234?buffer_size=abc",
        "udp://239.0.0.1:1234?buffer_size=100",
        "udp://239.0.0.1:1234?buffer_size=999999999999"}) {
    EXPECT_FALSE(ParseUdpUrl(url, defaults).ok()) << url;
  }
}

TEST(UdpProviderTest, DeclaresTheUdpAndRtpSchemes) {
  EXPECT_EQ(UdpByteStreamProvider().Schemes(),
            (std::vector<std::string>{"udp", "rtp"}));
}

TEST(UdpProviderTest, ResolvesThroughTheSchemeRegistry) {
  auto registry = std::make_shared<umbra::source::SchemeRegistry>();
  ASSERT_TRUE(
      registry->RegisterByteStream(std::make_shared<UdpByteStreamProvider>())
          .ok());
  const umbra::source::SourceResolver resolver(
      registry, std::make_shared<umbra::base::UrlRedactor>());
  const auto resolved = resolver.Resolve("udp://@239.0.0.1:1234");
  ASSERT_TRUE(resolved.ok());
  EXPECT_EQ(resolved->kind, umbra::source::ProviderKind::kByteStream);
  EXPECT_FALSE(resolved->credential.has_value());
  EXPECT_TRUE(resolver.Resolve("rtp://239.0.0.1:1234").ok());
}

TEST(UdpProviderTest, RejectsUnusableRequests) {
  UdpByteStreamProvider provider;
  EXPECT_EQ(provider.Open({}, nullptr).status().code(),
            absl::StatusCode::kInvalidArgument);
  ByteStreamRequest ranged;
  ranged.url = "udp://127.0.0.1:1234";
  ranged.offset = 4;
  EXPECT_EQ(
      provider.Open(ranged, std::make_shared<Collector>()).status().code(),
      absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(OpenUrl("udp://127.0.0.1:1234?interface=no-such-interface0")
                .status()
                .code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(OpenUrl("udp://127.0.0.1:1234?source=::1").status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(OpenUrl("udp://127.0.0.1:1234?source=nonsense").status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(OpenUrl("udp://no-such-host.invalid:1234").status().code(),
            absl::StatusCode::kNotFound);
}

TEST(UdpProviderTest, DeliversUnicastDatagramsInOrder) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("udp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->collector->info_.has_value(); }));
  EXPECT_FALSE(opened->collector->info_->seekable);
  EXPECT_FALSE(opened->collector->info_->size.has_value());
  EXPECT_EQ(opened->collector->info_->content_type, "video/mp2t");

  const Socket sender(AF_INET);
  std::vector<uint8_t> expected;
  for (uint8_t i = 0; i < 20; ++i) {
    const std::vector<uint8_t> datagram = TransportPackets(7, i);
    ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, datagram));
    expected.insert(expected.end(), datagram.begin(), datagram.end());
  }
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
  const UdpStreamStatistics statistics = opened->Statistics();
  EXPECT_EQ(statistics.datagrams_received, 20U);
  EXPECT_EQ(statistics.bytes_delivered, expected.size());
  EXPECT_EQ(statistics.packets_lost, 0U);
}

TEST(UdpProviderTest, ReceivesAfterPauseAndResume) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("udp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  ASSERT_TRUE(opened->stream->Pause().ok());
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> second = TransportPackets(7, 2);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, first));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, second));
  ASSERT_TRUE(opened->stream->Resume().ok());
  std::vector<uint8_t> expected = first;
  expected.insert(expected.end(), second.begin(), second.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
}

TEST(UdpProviderTest, CancelEndsTheStreamAndRefusesFurtherControl) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("udp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  opened->stream->Cancel();
  EXPECT_EQ(opened->stream->Pause().code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(opened->stream->Resume().code(),
            absl::StatusCode::kFailedPrecondition);
  opened->stream.reset();
  EXPECT_FALSE(opened->collector->error_.has_value());
}

TEST(UdpProviderTest, SourceFilterIgnoresOtherSenders) {
  const uint16_t port = FreePort();
  auto blocked = OpenUrl(UnicastUrl("udp", port, "?source=192.0.2.77"));
  ASSERT_TRUE(blocked.ok()) << blocked.status();
  const Socket sender(AF_INET);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, TransportPackets(7, 1)));
  ASSERT_TRUE(blocked->collector->WaitFor(
      [&] { return blocked->Statistics().datagrams_filtered == 1U; }));
  EXPECT_EQ(blocked->Statistics().datagrams_received, 0U);
  EXPECT_TRUE(blocked->collector->Data().empty());
  blocked->stream.reset();

  auto allowed =
      OpenUrl(UnicastUrl("udp", port, "?source=192.0.2.77,127.0.0.1"));
  ASSERT_TRUE(allowed.ok()) << allowed.status();
  const std::vector<uint8_t> datagram = TransportPackets(7, 5);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, datagram));
  ASSERT_TRUE(allowed->collector->WaitForBytes(datagram.size()));
  EXPECT_EQ(allowed->collector->Data(), datagram);
}

TEST(UdpProviderTest, SettingsSourceFilterApplies) {
  const uint16_t port = FreePort();
  auto opened =
      OpenUrl(UnicastUrl("udp", port),
              {.multicast_interface = {},
               .source_filter = "192.0.2.77",
               .receive_buffer_bytes = kDefaultUdpReceiveBufferBytes});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, TransportPackets(7, 1)));
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->Statistics().datagrams_filtered == 1U; }));
}

TEST(UdpProviderTest, RtpRestoresOrderAndDropsHeaders) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  std::vector<std::vector<uint8_t>> payloads;
  payloads.reserve(6);
  for (uint8_t i = 0; i < 6; ++i) {
    payloads.push_back(TransportPackets(7, i));
  }
  for (const uint16_t sequence : {uint16_t{0}, uint16_t{2}, uint16_t{1},
                                  uint16_t{3}, uint16_t{5}, uint16_t{4}}) {
    ASSERT_TRUE(SendTo(sender, "127.0.0.1", port,
                       RtpDatagram(sequence, payloads[sequence])));
  }
  std::vector<uint8_t> expected;
  for (const auto& payload : payloads) {
    expected.insert(expected.end(), payload.begin(), payload.end());
  }
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
  EXPECT_EQ(opened->Statistics().packets_lost, 0U);
  EXPECT_GE(opened->Statistics().packets_reordered, 1U);
}

TEST(UdpProviderTest, RtpLossIsCountedAndTheStreamKeepsFlowing) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> third = TransportPackets(7, 3);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(10, first)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(12, third)));
  std::vector<uint8_t> expected = first;
  expected.insert(expected.end(), third.begin(), third.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->Statistics().packets_lost == 1U; }));
  const std::vector<uint8_t> next = TransportPackets(7, 4);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(13, next)));
  expected.insert(expected.end(), next.begin(), next.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
}

TEST(UdpProviderTest, RtpDuplicatesAndLatePacketsAreDroppedAndCounted) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> second = TransportPackets(7, 2);
  const std::vector<uint8_t> third = TransportPackets(7, 3);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(20, first)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(21, second)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(21, second)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(20, first)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(22, third)));
  std::vector<uint8_t> expected = first;
  expected.insert(expected.end(), second.begin(), second.end());
  expected.insert(expected.end(), third.begin(), third.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->Statistics().packets_late == 2U; }));
  EXPECT_EQ(opened->collector->Data(), expected);
  EXPECT_EQ(opened->Statistics().packets_lost, 0U);
}

TEST(UdpProviderTest, RtpResynchronisesAfterALargeSequenceJump) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> second = TransportPackets(7, 2);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(10, first)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(20000, second)));
  std::vector<uint8_t> expected = first;
  expected.insert(expected.end(), second.begin(), second.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
  EXPECT_EQ(opened->Statistics().sequence_resynchronisations, 1U);
}

TEST(UdpProviderTest, RtpWaitsForTheConfiguredJitterBufferBeforeSkippingAGap) {
  UdpProviderOptions options;
  options.jitter_buffer_ms = 800;
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port), options);
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> third = TransportPackets(7, 3);
  const auto sent_at = std::chrono::steady_clock::now();
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(10, first)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(12, third)));
  ASSERT_TRUE(opened->collector->WaitForBytes(first.size() + third.size()));
  EXPECT_GE(std::chrono::steady_clock::now() - sent_at,
            std::chrono::milliseconds(800));
  EXPECT_EQ(opened->Statistics().packets_lost, 1U);
}

TEST(UdpProviderTest, RtpStatisticsSurviveASourceChange) {
  UdpProviderOptions options;
  options.jitter_buffer_ms = 20;
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port), options);
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> second = TransportPackets(7, 2);
  const std::vector<uint8_t> third = TransportPackets(7, 3);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(1, first, 7)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(3, second, 7)));
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->Statistics().packets_lost == 1U; }));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(500, third, 8)));
  ASSERT_TRUE(opened->collector->WaitFor(
      [&] { return opened->Statistics().source_changes == 1U; }));
  ASSERT_TRUE(opened->collector->WaitForBytes(first.size() * 3));
  EXPECT_EQ(opened->Statistics().packets_lost, 1U);
}

TEST(UdpProviderTest, RtpDropsMalformedDatagramsAndFollowsSourceChanges) {
  const uint16_t port = FreePort();
  auto opened = OpenUrl(UnicastUrl("rtp", port));
  ASSERT_TRUE(opened.ok()) << opened.status();
  const Socket sender(AF_INET);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, {0x80, 33, 0, 1}));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port,
                     RtpDatagram(1, std::vector<uint8_t>(100, 0x47))));
  std::vector<uint8_t> wrong_type = RtpDatagram(1, TransportPackets(1, 1));
  wrong_type[1] = 14;
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, wrong_type));
  const std::vector<uint8_t> first = TransportPackets(7, 1);
  const std::vector<uint8_t> second = TransportPackets(7, 2);
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(1, first, 7)));
  ASSERT_TRUE(SendTo(sender, "127.0.0.1", port, RtpDatagram(900, second, 8)));
  std::vector<uint8_t> expected = first;
  expected.insert(expected.end(), second.begin(), second.end());
  ASSERT_TRUE(opened->collector->WaitForBytes(expected.size()));
  EXPECT_EQ(opened->collector->Data(), expected);
  const UdpStreamStatistics statistics = opened->Statistics();
  EXPECT_EQ(statistics.datagrams_malformed, 3U);
  EXPECT_EQ(statistics.source_changes, 1U);
  EXPECT_EQ(statistics.packets_lost, 0U);
}

struct MulticastFixture {
  Socket sender{AF_INET};
  bool usable = false;

  MulticastFixture() {
    in_addr loopback{};
    inet_pton(AF_INET, "127.0.0.1", &loopback);
    const unsigned char enable = 1;
    usable = setsockopt(sender.Descriptor(), IPPROTO_IP, IP_MULTICAST_IF,
                        &loopback, sizeof(loopback)) == 0 &&
             setsockopt(sender.Descriptor(), IPPROTO_IP, IP_MULTICAST_LOOP,
                        &enable, sizeof(enable)) == 0;
  }
};

TEST(UdpProviderTest, ReceivesMulticastOnTheLoopbackInterface) {
  const MulticastFixture fixture;
  if (!fixture.usable) {
    GTEST_SKIP() << "the host cannot send multicast on the loopback interface";
  }
  const uint16_t port = FreePort();
  auto opened = OpenUrl("udp://@239.255.42.99:" + std::to_string(port) +
                        "?interface=127.0.0.1");
  if (!opened.ok() &&
      opened.status().code() == absl::StatusCode::kUnavailable) {
    GTEST_SKIP() << opened.status();
  }
  ASSERT_TRUE(opened.ok()) << opened.status();
  const std::vector<uint8_t> datagram = TransportPackets(7, 9);
  if (!SendTo(fixture.sender, "239.255.42.99", port, datagram)) {
    GTEST_SKIP() << "the host has no multicast route on the loopback interface";
  }
  ASSERT_TRUE(opened->collector->WaitForBytes(datagram.size()));
  EXPECT_EQ(opened->collector->Data(), datagram);
}

TEST(UdpProviderTest, SourceSpecificMulticastIgnoresOtherSenders) {
  const MulticastFixture fixture;
  if (!fixture.usable) {
    GTEST_SKIP() << "the host cannot send multicast on the loopback interface";
  }
  const uint16_t port = FreePort();
  const std::string group = "udp://@239.255.42.98:" + std::to_string(port) +
                            "?interface=127.0.0.1&source=";
  auto allowed = OpenUrl(group + "127.0.0.1");
  auto excluded = OpenUrl(group + "192.0.2.77");
  if (!allowed.ok() &&
      allowed.status().code() == absl::StatusCode::kUnavailable) {
    GTEST_SKIP() << allowed.status();
  }
  if (!excluded.ok() &&
      excluded.status().code() == absl::StatusCode::kUnavailable) {
    GTEST_SKIP() << excluded.status();
  }
  ASSERT_TRUE(allowed.ok()) << allowed.status();
  ASSERT_TRUE(excluded.ok()) << excluded.status();
  const std::vector<uint8_t> datagram = TransportPackets(7, 3);
  if (!SendTo(fixture.sender, "239.255.42.98", port, datagram)) {
    GTEST_SKIP() << "the host has no multicast route on the loopback interface";
  }
  ASSERT_TRUE(allowed->collector->WaitForBytes(datagram.size()));
  EXPECT_EQ(allowed->collector->Data(), datagram);
  EXPECT_TRUE(excluded->collector->Data().empty());
}

}
}
