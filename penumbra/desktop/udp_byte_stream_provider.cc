#include "penumbra/desktop/udp_byte_stream_provider.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __linux__
#include <asm-generic/socket.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::desktop {
namespace {

using SocketLength = decltype(addrinfo::ai_addrlen);

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
constexpr int kSendFlags = MSG_DONTWAIT;
#endif

constexpr size_t kMaxDatagramBytes = 65536;
constexpr int kMaxDatagramsPerBatch = 64;
constexpr std::string_view kTransportStreamContentType = "video/mp2t";
constexpr size_t kTransportPacketBytes = 188;
constexpr uint8_t kRtpMpegTransportPayloadType = 33;
constexpr uint8_t kFirstDynamicPayloadType = 96;
constexpr size_t kMaxHeldRtpPackets = 4096;

class FileDescriptor {
 public:
  FileDescriptor() = default;
  explicit FileDescriptor(int fd) : fd_(fd) {}
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;
  FileDescriptor(FileDescriptor&& other) noexcept
      : fd_(std::exchange(other.fd_, -1)) {}
  FileDescriptor& operator=(FileDescriptor&& other) noexcept {
    if (this != &other) {
      Close();
      fd_ = std::exchange(other.fd_, -1);
    }
    return *this;
  }
  ~FileDescriptor() { Close(); }

  [[nodiscard]] int get() const { return fd_; }
  [[nodiscard]] bool Valid() const { return fd_ >= 0; }

 private:
  void Close() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }

  int fd_ = -1;
};

uint16_t ToNetworkOrder(uint16_t value) {
  if constexpr (std::endian::native == std::endian::big) {
    return value;
  } else {
    return static_cast<uint16_t>((value << 8) | (value >> 8));
  }
}

struct Address {
  sockaddr_storage storage{};
  SocketLength length = 0;

  [[nodiscard]] int Family() const { return storage.ss_family; }
  void Seal() {
#ifdef __APPLE__
    storage.ss_len = static_cast<uint8_t>(length);
#endif
  }
  [[nodiscard]] const sockaddr* SocketAddress() const {
    return reinterpret_cast<const sockaddr*>(&storage);
  }
};

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()));
}

std::string ErrnoText(int error) {
  return std::error_code(error, std::generic_category()).message();
}

absl::Status StatusFromErrno(int error, std::string_view what) {
  if (error == EACCES || error == EPERM) {
    return absl::PermissionDeniedError(
        absl::StrCat("permission denied: ", what));
  }
  return absl::UnavailableError(absl::StrCat(what, ": ", ErrnoText(error)));
}

bool IsMulticast(const Address& address) {
  if (address.Family() == AF_INET) {
    sockaddr_in v4{};
    std::memcpy(&v4, &address.storage, sizeof(v4));
    std::array<uint8_t, 4> octets{};
    std::memcpy(octets.data(), &v4.sin_addr, octets.size());
    return octets[0] >= 224 && octets[0] <= 239;
  }
  if (address.Family() == AF_INET6) {
    sockaddr_in6 v6{};
    std::memcpy(&v6, &address.storage, sizeof(v6));
    return IN6_IS_ADDR_MULTICAST(&v6.sin6_addr);
  }
  return false;
}

bool SameHost(const sockaddr_storage& a, const Address& b) {
  if (a.ss_family != b.Family()) {
    return false;
  }
  if (a.ss_family == AF_INET) {
    sockaddr_in left{};
    sockaddr_in right{};
    std::memcpy(&left, &a, sizeof(left));
    std::memcpy(&right, &b.storage, sizeof(right));
    return left.sin_addr.s_addr == right.sin_addr.s_addr;
  }
  if (a.ss_family == AF_INET6) {
    sockaddr_in6 left{};
    sockaddr_in6 right{};
    std::memcpy(&left, &a, sizeof(left));
    std::memcpy(&right, &b.storage, sizeof(right));
    return std::memcmp(&left.sin6_addr, &right.sin6_addr,
                       sizeof(left.sin6_addr)) == 0;
  }
  return false;
}

absl::StatusOr<Address> ResolveHost(std::string_view host, uint16_t port,
                                    bool passive) {
  addrinfo hints{};
  hints.ai_socktype = SOCK_DGRAM;
  hints.ai_family = AF_UNSPEC;
  hints.ai_flags = AI_NUMERICSERV | (passive ? AI_PASSIVE : 0);
  addrinfo* results = nullptr;
  const std::string host_text(host);
  const std::string port_text = std::to_string(port);
  const int code = getaddrinfo(host_text.empty() ? nullptr : host_text.c_str(),
                               port_text.c_str(), &hints, &results);
  if (code != 0) {
    return absl::NotFoundError(
        absl::StrCat("cannot resolve the host: ", gai_strerror(code)));
  }
  const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owned(results,
                                                                 &freeaddrinfo);
  for (const addrinfo* entry = results; entry != nullptr;
       entry = entry->ai_next) {
    if ((entry->ai_family == AF_INET || entry->ai_family == AF_INET6) &&
        entry->ai_addrlen <= sizeof(sockaddr_storage)) {
      Address address;
      std::memcpy(&address.storage, entry->ai_addr, entry->ai_addrlen);
      address.length = entry->ai_addrlen;
      return address;
    }
  }
  return absl::NotFoundError("the host has no IPv4 or IPv6 address");
}

absl::StatusOr<Address> ParseLiteralAddress(std::string_view text) {
  const std::string copy(text);
  Address address;
  sockaddr_in v4{};
  if (inet_pton(AF_INET, copy.c_str(), &v4.sin_addr) == 1) {
    v4.sin_family = AF_INET;
    std::memcpy(&address.storage, &v4, sizeof(v4));
    address.length = sizeof(v4);
    address.Seal();
    return address;
  }
  sockaddr_in6 v6{};
  if (inet_pton(AF_INET6, copy.c_str(), &v6.sin6_addr) == 1) {
    v6.sin6_family = AF_INET6;
    std::memcpy(&address.storage, &v6, sizeof(v6));
    address.length = sizeof(v6);
    address.Seal();
    return address;
  }
  return absl::InvalidArgumentError(
      absl::StrCat("'", text, "' is not an IP address"));
}

absl::StatusOr<unsigned int> InterfaceIndex(std::string_view interface_text) {
  if (interface_text.empty()) {
    return 0U;
  }
  const std::string text(interface_text);
  if (const unsigned int index = if_nametoindex(text.c_str()); index != 0) {
    return index;
  }
  absl::StatusOr<Address> literal = ParseLiteralAddress(interface_text);
  if (!literal.ok() || literal->Family() != AF_INET) {
    return absl::NotFoundError(
        absl::StrCat("no network interface matches '", interface_text, "'"));
  }
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) {
    return StatusFromErrno(errno, "cannot list network interfaces");
  }
  const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> owned(list,
                                                               &freeifaddrs);
  for (const ifaddrs* entry = list; entry != nullptr; entry = entry->ifa_next) {
    if (entry->ifa_addr == nullptr || entry->ifa_addr->sa_family != AF_INET) {
      continue;
    }
    sockaddr_storage candidate{};
    std::memcpy(&candidate, entry->ifa_addr, sizeof(sockaddr_in));
    if (SameHost(candidate, *literal)) {
      return if_nametoindex(entry->ifa_name);
    }
  }
  return absl::NotFoundError(
      absl::StrCat("no network interface has the address ", interface_text));
}

absl::Status Fail(std::string_view what) {
  return StatusFromErrno(errno, what);
}

absl::Status JoinGroup(int fd, const Address& group,
                       const std::vector<Address>& sources,
                       unsigned int interface_index) {
  const int level = group.Family() == AF_INET6 ? IPPROTO_IPV6 : IPPROTO_IP;
  if (sources.empty()) {
    group_req request{};
    request.gr_interface = interface_index;
    std::memcpy(&request.gr_group, &group.storage, group.length);
    if (setsockopt(fd, level, MCAST_JOIN_GROUP, &request, sizeof(request)) !=
        0) {
      return Fail("cannot join the multicast group");
    }
    return absl::OkStatus();
  }
  for (const Address& source : sources) {
    group_source_req request{};
    request.gsr_interface = interface_index;
    std::memcpy(&request.gsr_group, &group.storage, group.length);
    std::memcpy(&request.gsr_source, &source.storage, source.length);
    if (setsockopt(fd, level, MCAST_JOIN_SOURCE_GROUP, &request,
                   sizeof(request)) != 0) {
      return Fail("cannot join the source-specific multicast group");
    }
  }
  return absl::OkStatus();
}

struct OpenedSocket {
  FileDescriptor socket;
  std::vector<Address> sources;
};

absl::StatusOr<OpenedSocket> OpenSocket(const UdpEndpoint& endpoint) {
  absl::StatusOr<Address> local =
      ResolveHost(endpoint.host, endpoint.port, endpoint.host.empty());
  if (!local.ok()) {
    return local.status();
  }
  OpenedSocket opened;
  for (const std::string& text : endpoint.sources) {
    absl::StatusOr<Address> source = ParseLiteralAddress(text);
    if (!source.ok()) {
      return source.status();
    }
    if (source->Family() != local->Family()) {
      return absl::InvalidArgumentError(
          absl::StrCat("the source address '", text,
                       "' is not in the same address family as the host"));
    }
    opened.sources.push_back(*source);
  }
  absl::StatusOr<unsigned int> interface_index =
      InterfaceIndex(endpoint.multicast_interface);
  if (!interface_index.ok()) {
    return interface_index.status();
  }
  const bool multicast = IsMulticast(*local);
#ifdef SOCK_CLOEXEC
  const int socket_type = SOCK_DGRAM | SOCK_CLOEXEC;
#else
  const int socket_type = SOCK_DGRAM;
#endif
  opened.socket = FileDescriptor(socket(local->Family(), socket_type, 0));
  if (!opened.socket.Valid()) {
    return Fail("cannot create the UDP socket");
  }
  const int fd = opened.socket.get();
  const int enable = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &enable, sizeof(enable));
  const int buffer = static_cast<int>(endpoint.receive_buffer_bytes);
  setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof(buffer));
  Address bind_address = *local;
  if (multicast && local->Family() == AF_INET6) {
    sockaddr_in6 any{};
    any.sin6_family = AF_INET6;
    any.sin6_addr = in6addr_any;
    any.sin6_port = ToNetworkOrder(endpoint.port);
    std::memcpy(&bind_address.storage, &any, sizeof(any));
    bind_address.length = sizeof(any);
  }
  if (bind(fd, bind_address.SocketAddress(), bind_address.length) != 0) {
    return Fail(absl::StrCat("cannot bind port ", endpoint.port));
  }
  if (multicast) {
    if (absl::Status status =
            JoinGroup(fd, *local, opened.sources, *interface_index);
        !status.ok()) {
      return status;
    }
  }
  return opened;
}

class UdpStream final : public UdpByteStream {
 public:
  UdpStream(UdpEndpoint endpoint, OpenedSocket opened, FileDescriptor wake_read,
            FileDescriptor wake_write,
            std::shared_ptr<ByteStreamCallbacks> callbacks)
      : endpoint_(std::move(endpoint)),
        socket_(std::move(opened.socket)),
        sources_(std::move(opened.sources)),
        wake_read_(std::move(wake_read)),
        wake_write_(std::move(wake_write)),
        callbacks_(std::move(callbacks)),
        jitter_(protocol::JitterBufferConfig{
            .reorder_window_us = endpoint_.jitter_buffer_ms * 1000,
            .max_packets = kMaxHeldRtpPackets,
            .resynchronise_distance =
                protocol::JitterBufferConfig().resynchronise_distance}) {
    worker_ = std::thread([this] { Run(); });
  }

  UdpStream(const UdpStream&) = delete;
  UdpStream& operator=(const UdpStream&) = delete;

  ~UdpStream() override {
    Cancel();
    worker_.join();
  }

  void Cancel() override {
    cancelled_ = true;
    Wake();
  }

  absl::Status Pause() override {
    if (cancelled_ || finished_) {
      return absl::FailedPreconditionError("the stream is not active");
    }
    paused_ = true;
    Wake();
    return absl::OkStatus();
  }

  absl::Status Resume() override {
    if (cancelled_ || finished_) {
      return absl::FailedPreconditionError("the stream is not active");
    }
    paused_ = false;
    Wake();
    return absl::OkStatus();
  }

  [[nodiscard]] UdpStreamStatistics Statistics() const override {
    const std::scoped_lock lock(mutex_);
    return statistics_;
  }

 private:
  void Wake() const {
    const uint8_t byte = 1;
    static_cast<void>(send(wake_write_.get(), &byte, sizeof(byte), kSendFlags));
  }

  void Finish() { finished_ = true; }

  void FailWith(absl::Status error) {
    static_cast<void>(callbacks_->OnError(std::move(error)));
    Finish();
  }

  void DrainWake() {
    std::array<uint8_t, 16> sink{};
    static_cast<void>(
        recv(wake_read_.get(), sink.data(), sink.size(), MSG_DONTWAIT));
  }

  bool AcceptsSource(const sockaddr_storage& from) const {
    if (sources_.empty()) {
      return true;
    }
    return std::ranges::any_of(sources_, [&](const Address& source) {
      return SameHost(from, source);
    });
  }

  static void HandleTransportDatagram(std::span<const uint8_t> datagram,
                                      std::vector<uint8_t>& batch) {
    batch.insert(batch.end(), datagram.begin(), datagram.end());
  }

  void HandleRtpDatagram(std::span<const uint8_t> datagram, absl::Duration now,
                         std::vector<uint8_t>& batch) {
    const std::optional<protocol::RtpPacketView> packet =
        protocol::ParseRtpPacket(datagram);
    const bool carries_transport_stream =
        packet.has_value() &&
        (packet->payload_type == kRtpMpegTransportPayloadType ||
         packet->payload_type >= kFirstDynamicPayloadType) &&
        !packet->payload.empty() &&
        packet->payload.size() % kTransportPacketBytes == 0;
    if (!carries_transport_stream) {
      const std::scoped_lock lock(mutex_);
      ++statistics_.datagrams_malformed;
      return;
    }
    if (ssrc_.has_value() && *ssrc_ != packet->ssrc) {
      RestartSequence(batch);
      const std::scoped_lock lock(mutex_);
      ++statistics_.source_changes;
    }
    ssrc_ = packet->ssrc;
    static_cast<void>(jitter_.Push(protocol::JitterPacket{
        .sequence = packet->sequence,
        .timestamp = packet->timestamp,
        .arrival_us = absl::ToInt64Microseconds(now),
        .payload = std::vector<uint8_t>(packet->payload.begin(),
                                        packet->payload.end())}));
  }

  void RestartSequence(std::vector<uint8_t>& batch) {
    for (const protocol::JitterRelease& release : jitter_.Flush()) {
      batch.insert(batch.end(), release.packet.payload.begin(),
                   release.packet.payload.end());
    }
    AccumulateJitterStatistics();
    jitter_.Reset();
  }

  void AccumulateJitterStatistics() {
    const protocol::JitterBufferStats& stats = jitter_.Stats();
    carried_.lost += stats.lost;
    carried_.reordered += stats.reordered;
    carried_.late += stats.late + stats.duplicates;
    carried_.resynchronisations += stats.resynchronisations;
  }

  void ReleaseDue(absl::Duration now, std::vector<uint8_t>& batch) {
    for (const protocol::JitterRelease& release :
         jitter_.Release(absl::ToInt64Microseconds(now))) {
      batch.insert(batch.end(), release.packet.payload.begin(),
                   release.packet.payload.end());
    }
  }

  void PublishJitterStatistics() {
    const protocol::JitterBufferStats& stats = jitter_.Stats();
    const std::scoped_lock lock(mutex_);
    statistics_.packets_lost = carried_.lost + stats.lost;
    statistics_.packets_reordered = carried_.reordered + stats.reordered;
    statistics_.packets_late = carried_.late + stats.late + stats.duplicates;
    statistics_.sequence_resynchronisations =
        carried_.resynchronisations + stats.resynchronisations;
  }

  bool ReceiveBatch(std::vector<uint8_t>& datagram,
                    std::vector<uint8_t>& batch) {
    for (int i = 0; i < kMaxDatagramsPerBatch; ++i) {
      sockaddr_storage from{};
      SocketLength from_length = sizeof(from);
      const auto received = recvfrom(
          socket_.get(), datagram.data(), datagram.size(), MSG_DONTWAIT,
          reinterpret_cast<sockaddr*>(&from), &from_length);
      if (received < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return true;
        }
        FailWith(StatusFromErrno(errno, "cannot receive from the UDP socket"));
        return false;
      }
      if (!AcceptsSource(from)) {
        const std::scoped_lock lock(mutex_);
        ++statistics_.datagrams_filtered;
        continue;
      }
      {
        const std::scoped_lock lock(mutex_);
        ++statistics_.datagrams_received;
      }
      const std::span<const uint8_t> payload(datagram.data(),
                                             static_cast<size_t>(received));
      if (endpoint_.rtp) {
        HandleRtpDatagram(payload, Now(), batch);
      } else {
        HandleTransportDatagram(payload, batch);
      }
    }
    return true;
  }

  bool Deliver(std::vector<uint8_t>& batch) {
    if (batch.empty()) {
      return true;
    }
    {
      const std::scoped_lock lock(mutex_);
      statistics_.bytes_delivered += batch.size();
    }
    ByteStreamChunk chunk;
    chunk.data = SharedBytes::Copy(batch);
    chunk.arrival_time = Now();
    batch.clear();
    return callbacks_->OnData(std::move(chunk)).ok();
  }

  int PollTimeoutMillis() const {
    if (!endpoint_.rtp) {
      return -1;
    }
    const std::optional<int64_t> deadline = jitter_.NextDeadlineUs();
    if (!deadline.has_value()) {
      return -1;
    }
    const int64_t remaining_us = *deadline - absl::ToInt64Microseconds(Now());
    return static_cast<int>(
        std::clamp<int64_t>((remaining_us / 1000) + 1, 0, 1000));
  }

  void Run() {
    ByteStreamInfo info;
    info.seekable = false;
    info.content_type = std::string(kTransportStreamContentType);
    if (!callbacks_->OnOpen(std::move(info)).ok()) {
      Finish();
      return;
    }
    std::vector<uint8_t> datagram(kMaxDatagramBytes);
    std::vector<uint8_t> batch;
    while (!cancelled_) {
      const bool paused = paused_;
      std::array<pollfd, 2> descriptors{};
      descriptors[0] = {.fd = socket_.get(),
                        .events = static_cast<int16_t>(paused ? 0 : POLLIN),
                        .revents = 0};
      descriptors[1] = {.fd = wake_read_.get(), .events = POLLIN, .revents = 0};
      const int ready = poll(descriptors.data(), descriptors.size(),
                             paused ? -1 : PollTimeoutMillis());
      if (ready < 0 && errno != EINTR) {
        FailWith(StatusFromErrno(errno, "cannot wait for UDP data"));
        return;
      }
      if (ready > 0 && (descriptors[1].revents & POLLIN) != 0) {
        DrainWake();
      }
      if (cancelled_) {
        break;
      }
      if (!paused && ready > 0 && (descriptors[0].revents & POLLIN) != 0 &&
          !ReceiveBatch(datagram, batch)) {
        return;
      }
      if (endpoint_.rtp) {
        ReleaseDue(Now(), batch);
        PublishJitterStatistics();
      }
      if (!Deliver(batch)) {
        Finish();
        return;
      }
    }
    Finish();
  }

  UdpEndpoint endpoint_;
  FileDescriptor socket_;
  std::vector<Address> sources_;
  FileDescriptor wake_read_;
  FileDescriptor wake_write_;
  std::shared_ptr<ByteStreamCallbacks> callbacks_;
  protocol::JitterBuffer jitter_;
  protocol::JitterBufferStats carried_;
  std::optional<uint32_t> ssrc_;
  mutable std::mutex mutex_;
  UdpStreamStatistics statistics_;
  std::atomic<bool> paused_{false};
  std::atomic<bool> cancelled_{false};
  std::atomic<bool> finished_{false};
  std::thread worker_;
};

absl::StatusOr<std::pair<std::string, std::string>> SplitQueryPair(
    std::string_view pair) {
  const size_t equals = pair.find('=');
  if (equals == std::string_view::npos || equals == 0) {
    return absl::InvalidArgumentError(
        absl::StrCat("the URL option '", pair, "' is not key=value"));
  }
  return std::pair<std::string, std::string>(pair.substr(0, equals),
                                             pair.substr(equals + 1));
}

std::vector<std::string> SplitAddresses(std::string_view text) {
  std::vector<std::string> addresses;
  for (std::string_view part : absl::StrSplit(text, ',')) {
    part = absl::StripAsciiWhitespace(part);
    if (!part.empty()) {
      addresses.emplace_back(part);
    }
  }
  return addresses;
}

absl::Status ParseAuthority(std::string_view authority, UdpEndpoint& endpoint) {
  if (const size_t at = authority.rfind('@'); at != std::string_view::npos) {
    authority = authority.substr(at + 1);
  }
  std::string_view port_text;
  if (!authority.empty() && authority.front() == '[') {
    const size_t close = authority.find(']');
    if (close == std::string_view::npos || close + 1 >= authority.size() ||
        authority[close + 1] != ':') {
      return absl::InvalidArgumentError("the bracketed host has no port");
    }
    endpoint.host = std::string(authority.substr(1, close - 1));
    port_text = authority.substr(close + 2);
  } else {
    const size_t colon = authority.rfind(':');
    if (colon == std::string_view::npos) {
      return absl::InvalidArgumentError("the URL has no port");
    }
    endpoint.host = std::string(authority.substr(0, colon));
    if (endpoint.host.find(':') != std::string::npos) {
      return absl::InvalidArgumentError(
          "an IPv6 host must be written in brackets");
    }
    port_text = authority.substr(colon + 1);
  }
  uint32_t port = 0;
  if (!absl::SimpleAtoi(port_text, &port) || port == 0 || port > 65535) {
    return absl::InvalidArgumentError("the URL port is not in 1 to 65535");
  }
  endpoint.port = static_cast<uint16_t>(port);
  return absl::OkStatus();
}

absl::Status ApplyOption(const std::string& key, const std::string& value,
                         bool& source_overridden, UdpEndpoint& endpoint) {
  if (key == "interface") {
    endpoint.multicast_interface = value;
    return absl::OkStatus();
  }
  if (key == "source") {
    if (!source_overridden) {
      endpoint.sources.clear();
      source_overridden = true;
    }
    for (std::string& address : SplitAddresses(value)) {
      endpoint.sources.push_back(std::move(address));
    }
    return absl::OkStatus();
  }
  if (key == "buffer_size") {
    if (!absl::SimpleAtoi(value, &endpoint.receive_buffer_bytes)) {
      return absl::InvalidArgumentError(
          "the buffer_size option is not an integer");
    }
    return absl::OkStatus();
  }
  return absl::InvalidArgumentError(
      absl::StrCat("the UDP URL option '", key, "' is not supported"));
}

absl::Status ParseOptionInteger(const ProtocolOption& option, int64_t& out) {
  if (!absl::SimpleAtoi(option.value, &out)) {
    return absl::InvalidArgumentError(
        absl::StrCat("the ", option.key, " setting is not a whole number"));
  }
  return absl::OkStatus();
}

absl::Status ApplyOptions(const std::vector<ProtocolOption>& options,
                          UdpProviderOptions& settings) {
  for (const ProtocolOption& option : options) {
    absl::Status status;
    if (option.key == "network.udp.multicast_interface") {
      settings.multicast_interface = option.value;
    } else if (option.key == "network.udp.multicast.source_filter") {
      settings.source_filter = option.value;
    } else if (option.key == "network.udp.receive_buffer_bytes") {
      status = ParseOptionInteger(option, settings.receive_buffer_bytes);
    } else if (option.key == "network.protocol.jitter_buffer_ms") {
      status = ParseOptionInteger(option, settings.jitter_buffer_ms);
    }
    if (!status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

absl::Status ParseQuery(std::string_view query, UdpEndpoint& endpoint) {
  bool source_overridden = false;
  for (const std::string_view pair : absl::StrSplit(query, '&')) {
    if (pair.empty()) {
      continue;
    }
    absl::StatusOr<std::pair<std::string, std::string>> option =
        SplitQueryPair(pair);
    if (!option.ok()) {
      return option.status();
    }
    if (absl::Status status = ApplyOption(option->first, option->second,
                                          source_overridden, endpoint);
        !status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

}

absl::StatusOr<UdpEndpoint> ParseUdpUrl(
    std::string_view url, const UdpProviderOptions& base,
    const std::vector<ProtocolOption>& options) {
  UdpProviderOptions defaults = base;
  if (absl::Status status = ApplyOptions(options, defaults); !status.ok()) {
    return status;
  }
  UdpEndpoint endpoint;
  endpoint.multicast_interface = defaults.multicast_interface;
  endpoint.receive_buffer_bytes = defaults.receive_buffer_bytes;
  endpoint.jitter_buffer_ms = defaults.jitter_buffer_ms;
  endpoint.sources = SplitAddresses(defaults.source_filter);
  const size_t separator = url.find("://");
  if (separator == std::string_view::npos) {
    return absl::InvalidArgumentError("the URL has no scheme");
  }
  const std::string scheme = absl::AsciiStrToLower(url.substr(0, separator));
  if (scheme != "udp" && scheme != "rtp") {
    return absl::InvalidArgumentError(
        absl::StrCat("the '", scheme, "' scheme is not a UDP scheme"));
  }
  endpoint.rtp = scheme == "rtp";
  std::string_view rest = url.substr(separator + 3);
  rest = rest.substr(0, rest.find('#'));
  std::string_view query;
  if (const size_t mark = rest.find('?'); mark != std::string_view::npos) {
    query = rest.substr(mark + 1);
    rest = rest.substr(0, mark);
  }
  const size_t slash = rest.find('/');
  if (slash != std::string_view::npos && rest.substr(slash) != "/") {
    return absl::InvalidArgumentError("a UDP URL has no path");
  }
  if (absl::Status status = ParseAuthority(rest.substr(0, slash), endpoint);
      !status.ok()) {
    return status;
  }
  if (absl::Status status = ParseQuery(query, endpoint); !status.ok()) {
    return status;
  }
  if (endpoint.receive_buffer_bytes < kMinUdpReceiveBufferBytes ||
      endpoint.receive_buffer_bytes > kMaxUdpReceiveBufferBytes) {
    return absl::InvalidArgumentError(absl::StrCat(
        "the receive buffer must be between ", kMinUdpReceiveBufferBytes,
        " and ", kMaxUdpReceiveBufferBytes, " bytes"));
  }
  if (endpoint.jitter_buffer_ms < 0 ||
      endpoint.jitter_buffer_ms > kMaxUdpJitterBufferMs) {
    return absl::InvalidArgumentError(
        absl::StrCat("the jitter buffer must be between 0 and ",
                     kMaxUdpJitterBufferMs, " ms"));
  }
  return endpoint;
}

UdpByteStreamProvider::UdpByteStreamProvider(UdpProviderOptions options)
    : options_(std::move(options)) {}

std::vector<std::string> UdpByteStreamProvider::Schemes() const {
  return {"udp", "rtp"};
}

absl::StatusOr<std::unique_ptr<ByteStream>> UdpByteStreamProvider::Open(
    ByteStreamRequest request, std::shared_ptr<ByteStreamCallbacks> callbacks) {
  if (callbacks == nullptr) {
    return absl::InvalidArgumentError("callbacks are required");
  }
  if (request.offset != 0 || request.length.has_value()) {
    return absl::InvalidArgumentError("a UDP stream cannot be ranged");
  }
  absl::StatusOr<UdpEndpoint> endpoint =
      ParseUdpUrl(request.url, options_, request.options);
  if (!endpoint.ok()) {
    return endpoint.status();
  }
  absl::StatusOr<OpenedSocket> opened = OpenSocket(*endpoint);
  if (!opened.ok()) {
    return opened.status();
  }
  std::array<int, 2> pipe_fds{-1, -1};
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, pipe_fds.data()) != 0) {
    return Fail("cannot create the wake-up channel");
  }
  FileDescriptor wake_read(pipe_fds[0]);
  FileDescriptor wake_write(pipe_fds[1]);
  return std::make_unique<UdpStream>(
      *std::move(endpoint), *std::move(opened), std::move(wake_read),
      std::move(wake_write), std::move(callbacks));
}

}
