#include "penumbra/desktop/srt_byte_stream_provider.h"

#include <netdb.h>
#include <netinet/in.h>
#include <srt/access_control.h>
#include <srt/srt.h>
#include <sys/socket.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"

namespace penumbra::desktop {

class SrtLibrary {
 public:
  SrtLibrary() : started_(srt_startup() >= 0) {}
  SrtLibrary(const SrtLibrary&) = delete;
  SrtLibrary& operator=(const SrtLibrary&) = delete;
  ~SrtLibrary() {
    if (started_) {
      srt_cleanup();
    }
  }

  [[nodiscard]] bool Started() const { return started_; }

 private:
  bool started_;
};

namespace {

constexpr std::string_view kScheme = "srt://";
constexpr std::string_view kTransportStreamContentType = "video/mp2t";
constexpr int kPollIntervalMs = 100;
constexpr int kMaxMessagesPerBatch = 64;
constexpr size_t kMaxMessageBytes = 1500;
constexpr int kStatisticsIntervalMs = 500;

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()));
}

std::optional<std::string> PercentDecode(std::string_view text) {
  std::string decoded;
  decoded.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '%') {
      decoded.push_back(text[i]);
      continue;
    }
    if (i + 2 >= text.size() || !absl::ascii_isxdigit(text[i + 1]) ||
        !absl::ascii_isxdigit(text[i + 2])) {
      return std::nullopt;
    }
    const auto nibble = [](char c) {
      return absl::ascii_isdigit(c) ? c - '0'
                                    : absl::ascii_tolower(c) - 'a' + 10;
    };
    decoded.push_back(
        static_cast<char>((nibble(text[i + 1]) << 4) | nibble(text[i + 2])));
    i += 2;
  }
  return decoded;
}

absl::Status ParseAuthority(std::string_view authority, SrtEndpoint& endpoint) {
  std::string_view host;
  std::string_view port;
  if (authority.starts_with('[')) {
    const size_t close = authority.find(']');
    if (close == std::string_view::npos) {
      return absl::InvalidArgumentError("an SRT URL has an unclosed IPv6 host");
    }
    host = authority.substr(1, close - 1);
    const std::string_view rest = authority.substr(close + 1);
    if (!rest.starts_with(':')) {
      return absl::InvalidArgumentError("an SRT URL needs a port");
    }
    port = rest.substr(1);
  } else {
    const size_t colon = authority.rfind(':');
    if (colon == std::string_view::npos) {
      return absl::InvalidArgumentError("an SRT URL needs a port");
    }
    host = authority.substr(0, colon);
    port = authority.substr(colon + 1);
    if (host.find(':') != std::string_view::npos) {
      return absl::InvalidArgumentError(
          "an IPv6 host in an SRT URL needs square brackets");
    }
  }
  if (host.find('@') != std::string_view::npos) {
    return absl::InvalidArgumentError(
        "an SRT URL cannot carry user information; the passphrase is a "
        "credential");
  }
  uint32_t number = 0;
  if (!absl::SimpleAtoi(port, &number) || number == 0 || number > 65535) {
    return absl::InvalidArgumentError(
        "an SRT URL needs a port from 1 to 65535");
  }
  endpoint.host = std::string(host);
  endpoint.port = static_cast<uint16_t>(number);
  return absl::OkStatus();
}

absl::Status ParseMilliseconds(std::string_view value, int64_t min, int64_t max,
                               std::string_view name, int64_t& out) {
  int64_t parsed = 0;
  if (!absl::SimpleAtoi(value, &parsed) || parsed < min || parsed > max) {
    return absl::InvalidArgumentError(absl::StrCat(
        "the SRT ", name, " must be between ", min, " and ", max, " ms"));
  }
  out = parsed;
  return absl::OkStatus();
}

absl::Status ParseParameter(std::string_view name, std::string_view value,
                            SrtEndpoint& endpoint) {
  if (name == "mode") {
    if (value == "caller" || value == "client") {
      endpoint.mode = SrtMode::kCaller;
    } else if (value == "listener" || value == "server") {
      endpoint.mode = SrtMode::kListener;
    } else if (value == "rendezvous") {
      endpoint.mode = SrtMode::kRendezvous;
    } else {
      return absl::InvalidArgumentError(
          "the SRT mode must be caller, listener or rendezvous");
    }
    return absl::OkStatus();
  }
  if (name == "latency" || name == "rcvlatency") {
    return ParseMilliseconds(value, kMinSrtLatencyMs, kMaxSrtLatencyMs,
                             "latency", endpoint.latency_ms);
  }
  if (name == "conntimeo") {
    return ParseMilliseconds(value, kMinSrtConnectTimeoutMs,
                             kMaxSrtConnectTimeoutMs, "connection timeout",
                             endpoint.connect_timeout_ms);
  }
  if (name == "pbkeylen") {
    int parsed = -1;
    if (!absl::SimpleAtoi(value, &parsed) ||
        (parsed != 0 && parsed != 16 && parsed != 24 && parsed != 32)) {
      return absl::InvalidArgumentError(
          "the SRT key length must be 0, 16, 24 or 32 bytes");
    }
    endpoint.pbkeylen = parsed;
    return absl::OkStatus();
  }
  if (name == "streamid") {
    if (value.size() > kMaxSrtStreamIdBytes) {
      return absl::InvalidArgumentError(absl::StrCat(
          "the SRT stream ID is longer than ", kMaxSrtStreamIdBytes, " bytes"));
    }
    endpoint.stream_id = std::string(value);
    return absl::OkStatus();
  }
  if (name == "passphrase") {
    return absl::InvalidArgumentError(
        "an SRT passphrase belongs in the credential, not the URL");
  }
  return absl::InvalidArgumentError(
      "an SRT URL parameter is not supported; set the matching network.srt.* "
      "setting instead");
}

struct OptionParameter {
  std::string_view key;
  std::string_view parameter;
};

constexpr std::array<OptionParameter, 5> kOptionParameters = {{
    {.key = "network.srt.mode", .parameter = "mode"},
    {.key = "network.srt.latency_ms", .parameter = "latency"},
    {.key = "network.srt.connect_timeout_ms", .parameter = "conntimeo"},
    {.key = "network.srt.pbkeylen", .parameter = "pbkeylen"},
    {.key = "network.srt.streamid", .parameter = "streamid"},
}};

absl::Status ApplyOptions(const std::vector<ProtocolOption>& options,
                          SrtEndpoint& endpoint) {
  for (const ProtocolOption& option : options) {
    const auto* const mapping =
        std::ranges::find(kOptionParameters, option.key, &OptionParameter::key);
    if (mapping == kOptionParameters.end()) {
      continue;
    }
    if (absl::Status status =
            ParseParameter(mapping->parameter, option.value, endpoint);
        !status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

absl::Status ParseQuery(std::string_view query, SrtEndpoint& endpoint) {
  std::vector<std::string> seen;
  for (const std::string_view pair : absl::StrSplit(query, '&')) {
    if (pair.empty()) {
      continue;
    }
    const size_t equals = pair.find('=');
    if (equals == std::string_view::npos) {
      return absl::InvalidArgumentError("an SRT URL parameter has no value");
    }
    const std::string name(pair.substr(0, equals));
    if (std::ranges::find(seen, name) != seen.end()) {
      return absl::InvalidArgumentError(
          "an SRT URL parameter is given more than once");
    }
    seen.push_back(name);
    const std::optional<std::string> value =
        PercentDecode(pair.substr(equals + 1));
    if (!value.has_value()) {
      return absl::InvalidArgumentError(
          "an SRT URL parameter has a malformed percent escape");
    }
    if (absl::Status status = ParseParameter(name, *value, endpoint);
        !status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

absl::Status ValidateDefaults(const SrtProviderOptions& options) {
  if (options.latency_ms < kMinSrtLatencyMs ||
      options.latency_ms > kMaxSrtLatencyMs) {
    return absl::InvalidArgumentError(
        absl::StrCat("the SRT latency must be between ", kMinSrtLatencyMs,
                     " and ", kMaxSrtLatencyMs, " ms"));
  }
  if (options.connect_timeout_ms < kMinSrtConnectTimeoutMs ||
      options.connect_timeout_ms > kMaxSrtConnectTimeoutMs) {
    return absl::InvalidArgumentError(absl::StrCat(
        "the SRT connection timeout must be between ", kMinSrtConnectTimeoutMs,
        " and ", kMaxSrtConnectTimeoutMs, " ms"));
  }
  if (options.pbkeylen != 0 && options.pbkeylen != 16 &&
      options.pbkeylen != 24 && options.pbkeylen != 32) {
    return absl::InvalidArgumentError(
        "the SRT key length must be 0, 16, 24 or 32 bytes");
  }
  if (options.stream_id.size() > kMaxSrtStreamIdBytes) {
    return absl::InvalidArgumentError(absl::StrCat(
        "the SRT stream ID is longer than ", kMaxSrtStreamIdBytes, " bytes"));
  }
  return absl::OkStatus();
}

std::string LastErrorText() { return {srt_getlasterror_str()}; }

absl::Status Fail(std::string_view what) {
  return absl::UnavailableError(absl::StrCat(what, ": ", LastErrorText()));
}

struct ResolvedAddress {
  sockaddr_storage storage{};
  int length = 0;

  [[nodiscard]] const sockaddr* Get() const {
    return reinterpret_cast<const sockaddr*>(&storage);
  }
};

absl::StatusOr<ResolvedAddress> Resolve(const std::string& host, uint16_t port,
                                        bool passive) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  hints.ai_flags = AI_NUMERICSERV | (passive ? AI_PASSIVE : 0);
  addrinfo* found = nullptr;
  const std::string service = absl::StrCat(port);
  const int result = getaddrinfo(host.empty() ? nullptr : host.c_str(),
                                 service.c_str(), &hints, &found);
  if (result != 0 || found == nullptr) {
    return absl::UnavailableError("cannot resolve the SRT host");
  }
  const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owned(found,
                                                                 &freeaddrinfo);
  ResolvedAddress address;
  if (found->ai_addrlen > sizeof(address.storage)) {
    return absl::InternalError("the SRT host address is too long");
  }
  std::memcpy(&address.storage, found->ai_addr, found->ai_addrlen);
  address.length = static_cast<int>(found->ai_addrlen);
  return address;
}

uint16_t ToNetworkOrder(uint16_t value) {
  if constexpr (std::endian::native == std::endian::little) {
    return static_cast<uint16_t>((value << 8) | (value >> 8));
  }
  return value;
}

ResolvedAddress AnyAddress(int family, uint16_t port) {
  ResolvedAddress address;
  if (family == AF_INET6) {
    sockaddr_in6 any{};
    any.sin6_family = AF_INET6;
    any.sin6_port = ToNetworkOrder(port);
    any.sin6_addr = in6addr_any;
    std::memcpy(&address.storage, &any, sizeof(any));
    address.length = sizeof(any);
  } else {
    sockaddr_in any{};
    any.sin_family = AF_INET;
    any.sin_port = ToNetworkOrder(port);
    std::memcpy(&address.storage, &any, sizeof(any));
    address.length = sizeof(any);
  }
  return address;
}

class Socket {
 public:
  explicit Socket(SRTSOCKET socket) : socket_(socket) {}
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  Socket(Socket&& other) noexcept
      : socket_(std::exchange(other.socket_, SRT_INVALID_SOCK)) {}
  Socket& operator=(Socket&&) = delete;
  ~Socket() { Close(); }

  [[nodiscard]] SRTSOCKET get() const { return socket_; }
  [[nodiscard]] bool Valid() const { return socket_ != SRT_INVALID_SOCK; }

 private:
  void Close() {
    if (socket_ != SRT_INVALID_SOCK) {
      srt_close(socket_);
      socket_ = SRT_INVALID_SOCK;
    }
  }

  SRTSOCKET socket_ = SRT_INVALID_SOCK;
};

class Poller {
 public:
  Poller() : id_(srt_epoll_create()) {}
  Poller(const Poller&) = delete;
  Poller& operator=(const Poller&) = delete;
  ~Poller() {
    if (id_ >= 0) {
      srt_epoll_release(id_);
    }
  }

  [[nodiscard]] bool Valid() const { return id_ >= 0; }

  [[nodiscard]] bool Watch(SRTSOCKET socket, int events) const {
    return srt_epoll_add_usock(id_, socket, &events) == 0;
  }

  [[nodiscard]] int Wait(int timeout_ms) const {
    std::array<SRT_EPOLL_EVENT, 1> events{};
    return srt_epoll_uwait(id_, events.data(), static_cast<int>(events.size()),
                           timeout_ms);
  }

 private:
  int id_;
};

template <typename T>
bool SetOption(SRTSOCKET socket, SRT_SOCKOPT option, T value) {
  return srt_setsockflag(socket, option, &value, sizeof(value)) == 0;
}

class SrtStream final : public SrtByteStream {
 public:
  SrtStream(SrtEndpoint endpoint, std::optional<std::string> passphrase,
            std::string final_url, std::shared_ptr<SrtLibrary> library,
            std::shared_ptr<ByteStreamCallbacks> callbacks)
      : endpoint_(std::move(endpoint)),
        passphrase_(std::move(passphrase)),
        final_url_(std::move(final_url)),
        library_(std::move(library)),
        callbacks_(std::move(callbacks)) {
    worker_ = std::thread([this] { Run(); });
  }

  SrtStream(const SrtStream&) = delete;
  SrtStream& operator=(const SrtStream&) = delete;

  ~SrtStream() override {
    Cancel();
    worker_.join();
  }

  void Cancel() override {
    cancelled_ = true;
    wake_.notify_all();
  }

  absl::Status Pause() override {
    if (cancelled_ || finished_) {
      return absl::FailedPreconditionError("the stream is not active");
    }
    {
      const std::scoped_lock lock(mutex_);
      paused_ = true;
    }
    wake_.notify_all();
    return absl::OkStatus();
  }

  absl::Status Resume() override {
    if (cancelled_ || finished_) {
      return absl::FailedPreconditionError("the stream is not active");
    }
    {
      const std::scoped_lock lock(mutex_);
      paused_ = false;
    }
    wake_.notify_all();
    return absl::OkStatus();
  }

  [[nodiscard]] SrtStreamStatistics Statistics() const override {
    const std::scoped_lock lock(mutex_);
    return statistics_;
  }

  [[nodiscard]] std::optional<TransportStatistics> GetTransportStatistics()
      const override {
    const std::scoped_lock lock(mutex_);
    if (!statistics_.connected) {
      return std::nullopt;
    }
    return TransportStatistics{
        .packets_received = statistics_.packets_received,
        .packets_lost = statistics_.packets_lost,
        .packets_dropped = statistics_.packets_dropped,
        .packets_retransmitted = statistics_.packets_retransmitted,
        .round_trip_ms = statistics_.round_trip_ms,
        .latency_ms = statistics_.negotiated_latency_ms};
  }

 private:
  void Finish() { finished_ = true; }

  void FailWith(absl::Status error) {
    if (!cancelled_) {
      static_cast<void>(callbacks_->OnError(std::move(error)));
    }
    Finish();
  }

  absl::Status Configure(SRTSOCKET socket, bool sends_stream_id) {
    const int32_t live = SRTT_LIVE;
    const bool no = false;
    const auto latency = static_cast<int32_t>(endpoint_.latency_ms);
    const auto timeout = static_cast<int32_t>(endpoint_.connect_timeout_ms);
    if (!SetOption(socket, SRTO_TRANSTYPE, live) ||
        !SetOption(socket, SRTO_RCVSYN, no) ||
        !SetOption(socket, SRTO_SNDSYN, no) ||
        !SetOption(socket, SRTO_LATENCY, latency) ||
        !SetOption(socket, SRTO_RCVLATENCY, latency) ||
        !SetOption(socket, SRTO_CONNTIMEO, timeout)) {
      return Fail("cannot configure the SRT socket");
    }
    if (endpoint_.pbkeylen != 0 &&
        !SetOption(socket, SRTO_PBKEYLEN,
                   static_cast<int32_t>(endpoint_.pbkeylen))) {
      return Fail("cannot set the SRT key length");
    }
    if (passphrase_.has_value() &&
        srt_setsockflag(socket, SRTO_PASSPHRASE, passphrase_->data(),
                        static_cast<int>(passphrase_->size())) != 0) {
      return absl::InvalidArgumentError("the SRT passphrase was not accepted");
    }
    if (sends_stream_id && !endpoint_.stream_id.empty() &&
        srt_setsockflag(socket, SRTO_STREAMID, endpoint_.stream_id.data(),
                        static_cast<int>(endpoint_.stream_id.size())) != 0) {
      return absl::InvalidArgumentError("the SRT stream ID was not accepted");
    }
    return absl::OkStatus();
  }

  absl::Status WaitForConnection(SRTSOCKET socket) {
    const Poller poller;
    if (!poller.Valid() ||
        !poller.Watch(socket, SRT_EPOLL_OUT | SRT_EPOLL_ERR)) {
      return Fail("cannot watch the SRT connection");
    }
    while (!cancelled_) {
      const SRT_SOCKSTATUS state = srt_getsockstate(socket);
      if (state == SRTS_CONNECTED) {
        return absl::OkStatus();
      }
      if (state == SRTS_BROKEN || state == SRTS_CLOSED ||
          state == SRTS_NONEXIST) {
        return SrtRejectStatus(srt_getrejectreason(socket));
      }
      static_cast<void>(poller.Wait(kPollIntervalMs));
    }
    return absl::CancelledError("the stream was cancelled");
  }

  absl::StatusOr<Socket> Call() {
    absl::StatusOr<ResolvedAddress> remote =
        Resolve(endpoint_.host, endpoint_.port, false);
    if (!remote.ok()) {
      return remote.status();
    }
    Socket socket(srt_create_socket());
    if (!socket.Valid()) {
      return Fail("cannot create the SRT socket");
    }
    if (absl::Status status = Configure(socket.get(), true); !status.ok()) {
      return status;
    }
    if (endpoint_.mode == SrtMode::kRendezvous) {
      const bool yes = true;
      const ResolvedAddress local =
          AnyAddress(remote->storage.ss_family, endpoint_.port);
      if (!SetOption(socket.get(), SRTO_RENDEZVOUS, yes) ||
          srt_bind(socket.get(), local.Get(), local.length) != 0) {
        return Fail("cannot bind the SRT rendezvous socket");
      }
    }
    if (srt_connect(socket.get(), remote->Get(), remote->length) == SRT_ERROR) {
      return SrtRejectStatus(srt_getrejectreason(socket.get()));
    }
    if (absl::Status status = WaitForConnection(socket.get()); !status.ok()) {
      return status;
    }
    return socket;
  }

  absl::StatusOr<Socket> Listen() {
    absl::StatusOr<ResolvedAddress> local =
        Resolve(endpoint_.host, endpoint_.port, true);
    if (!local.ok()) {
      return local.status();
    }
    const Socket listener(srt_create_socket());
    if (!listener.Valid()) {
      return Fail("cannot create the SRT socket");
    }
    if (absl::Status status = Configure(listener.get(), false); !status.ok()) {
      return status;
    }
    if (srt_bind(listener.get(), local->Get(), local->length) != 0) {
      return Fail("cannot bind the SRT listener");
    }
    if (srt_listen(listener.get(), 1) != 0) {
      return Fail("cannot listen for an SRT caller");
    }
    const Poller poller;
    if (!poller.Valid() || !poller.Watch(listener.get(), SRT_EPOLL_IN)) {
      return Fail("cannot watch the SRT listener");
    }
    while (!cancelled_) {
      if (poller.Wait(kPollIntervalMs) <= 0) {
        continue;
      }
      sockaddr_storage from{};
      int from_length = sizeof(from);
      Socket accepted(srt_accept(
          listener.get(), reinterpret_cast<sockaddr*>(&from), &from_length));
      if (accepted.Valid()) {
        return accepted;
      }
    }
    return absl::CancelledError("the stream was cancelled");
  }

  void PublishStatistics(SRTSOCKET socket, uint64_t delivered) {
    SRT_TRACEBSTATS stats{};
    if (srt_bstats(socket, &stats, 0) != 0) {
      return;
    }
    const std::scoped_lock lock(mutex_);
    statistics_.connected = true;
    statistics_.bytes_delivered = delivered;
    statistics_.packets_received = stats.pktRecvTotal;
    statistics_.packets_lost = stats.pktRcvLossTotal;
    statistics_.packets_dropped = stats.pktRcvDropTotal;
    statistics_.packets_retransmitted = stats.pktRcvRetrans;
    statistics_.round_trip_ms = stats.msRTT;
    statistics_.receive_rate_mbps = stats.mbpsRecvRate;
    statistics_.negotiated_latency_ms = stats.msRcvTsbPdDelay;
  }

  bool WaitWhilePaused() {
    std::unique_lock lock(mutex_);
    if (!paused_) {
      return true;
    }
    wake_.wait_for(lock, std::chrono::milliseconds(kPollIntervalMs));
    return false;
  }

  void Receive(SRTSOCKET socket) {
    const Poller poller;
    if (!poller.Valid() ||
        !poller.Watch(socket, SRT_EPOLL_IN | SRT_EPOLL_ERR)) {
      FailWith(Fail("cannot watch the SRT connection"));
      return;
    }
    std::vector<uint8_t> message(kMaxMessageBytes);
    std::vector<uint8_t> batch;
    uint64_t delivered = 0;
    absl::Duration published = Now();
    while (!cancelled_) {
      if (!WaitWhilePaused()) {
        continue;
      }
      static_cast<void>(poller.Wait(kPollIntervalMs));
      batch.clear();
      for (int i = 0; i < kMaxMessagesPerBatch && !cancelled_; ++i) {
        const int received =
            srt_recvmsg(socket, reinterpret_cast<char*>(message.data()),
                        static_cast<int>(message.size()));
        if (received > 0) {
          batch.insert(batch.end(), message.begin(),
                       message.begin() + received);
          continue;
        }
        if (received == SRT_ERROR &&
            srt_getlasterror(nullptr) == SRT_EASYNCRCV) {
          break;
        }
        if (!Deliver(batch, delivered)) {
          return;
        }
        PublishStatistics(socket, delivered);
        FailWith(absl::UnavailableError("the SRT connection was lost"));
        return;
      }
      if (!Deliver(batch, delivered)) {
        return;
      }
      if (Now() - published >= absl::Milliseconds(kStatisticsIntervalMs)) {
        PublishStatistics(socket, delivered);
        published = Now();
      }
    }
  }

  bool Deliver(const std::vector<uint8_t>& batch, uint64_t& delivered) {
    if (batch.empty() || cancelled_) {
      return !cancelled_;
    }
    delivered += batch.size();
    ByteStreamChunk chunk;
    chunk.data = SharedBytes::Copy(batch);
    chunk.arrival_time = Now();
    if (absl::Status status = callbacks_->OnData(std::move(chunk));
        !status.ok()) {
      FailWith(std::move(status));
      return false;
    }
    return true;
  }

  void Run() {
    absl::StatusOr<Socket> socket =
        endpoint_.mode == SrtMode::kListener ? Listen() : Call();
    if (cancelled_) {
      Finish();
      return;
    }
    if (!socket.ok()) {
      FailWith(socket.status());
      return;
    }
    PublishStatistics(socket->get(), 0);
    ByteStreamInfo info;
    info.seekable = false;
    info.content_type = std::string(kTransportStreamContentType);
    info.final_url = final_url_;
    if (absl::Status status = callbacks_->OnOpen(std::move(info));
        !status.ok()) {
      FailWith(std::move(status));
      return;
    }
    Receive(socket->get());
    Finish();
  }

  SrtEndpoint endpoint_;
  std::optional<std::string> passphrase_;
  std::string final_url_;
  std::shared_ptr<SrtLibrary> library_;
  std::shared_ptr<ByteStreamCallbacks> callbacks_;
  std::atomic<bool> cancelled_{false};
  std::atomic<bool> finished_{false};
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool paused_ = false;
  SrtStreamStatistics statistics_;
  std::thread worker_;
};

}

absl::StatusOr<SrtEndpoint> ParseSrtUrl(
    std::string_view url, const SrtProviderOptions& defaults,
    const std::vector<ProtocolOption>& options) {
  if (url.size() < kScheme.size() ||
      !absl::EqualsIgnoreCase(url.substr(0, kScheme.size()), kScheme)) {
    return absl::InvalidArgumentError("an SRT URL starts with srt://");
  }
  if (absl::Status status = ValidateDefaults(defaults); !status.ok()) {
    return status;
  }
  SrtEndpoint endpoint{.mode = defaults.mode,
                       .host = {},
                       .port = 0,
                       .latency_ms = defaults.latency_ms,
                       .connect_timeout_ms = defaults.connect_timeout_ms,
                       .pbkeylen = defaults.pbkeylen,
                       .stream_id = defaults.stream_id};
  if (absl::Status status = ApplyOptions(options, endpoint); !status.ok()) {
    return status;
  }
  std::string_view rest = url.substr(kScheme.size());
  if (const size_t hash = rest.find('#'); hash != std::string_view::npos) {
    rest = rest.substr(0, hash);
  }
  std::string_view query;
  if (const size_t mark = rest.find('?'); mark != std::string_view::npos) {
    query = rest.substr(mark + 1);
    rest = rest.substr(0, mark);
  }
  const size_t slash = rest.find('/');
  if (slash != std::string_view::npos && rest.substr(slash) != "/") {
    return absl::InvalidArgumentError("an SRT URL has no path");
  }
  if (absl::Status status = ParseAuthority(rest.substr(0, slash), endpoint);
      !status.ok()) {
    return status;
  }
  if (absl::Status status = ParseQuery(query, endpoint); !status.ok()) {
    return status;
  }
  if (endpoint.host.empty() && endpoint.mode != SrtMode::kListener) {
    return absl::InvalidArgumentError(
        "an SRT caller or rendezvous URL needs a host");
  }
  return endpoint;
}

absl::Status SrtRejectStatus(int reason) {
  switch (reason) {
    case SRT_REJ_BADSECRET:
      return absl::PermissionDeniedError("the SRT passphrase was rejected");
    case SRT_REJ_UNSECURE:
      return absl::PermissionDeniedError(
          "the SRT peer and the player disagree on whether the stream is "
          "encrypted; check the passphrase");
    case SRT_REJ_TIMEOUT:
      return absl::DeadlineExceededError("the SRT connection timed out");
    case SRT_REJX_UNAUTHORIZED:
    case SRT_REJX_FORBIDDEN:
      return absl::PermissionDeniedError(
          "the SRT peer refused access to the stream ID");
    case SRT_REJX_NOTFOUND:
      return absl::NotFoundError(
          "the SRT peer has no stream for the stream ID");
    case SRT_REJX_BAD_REQUEST:
      return absl::InvalidArgumentError(
          "the SRT peer could not read the stream ID");
    default:
      break;
  }
  if (reason >= SRT_REJC_PREDEFINED) {
    return absl::PermissionDeniedError(absl::StrCat(
        "the SRT peer rejected the connection with code ", reason));
  }
  return absl::UnavailableError(absl::StrCat("the SRT connection failed: ",
                                             srt_rejectreason_str(reason)));
}

SrtByteStreamProvider::SrtByteStreamProvider(SrtProviderOptions options)
    : options_(std::move(options)), library_(std::make_shared<SrtLibrary>()) {}

SrtByteStreamProvider::~SrtByteStreamProvider() = default;

std::vector<std::string> SrtByteStreamProvider::Schemes() const {
  return {"srt"};
}

absl::StatusOr<std::unique_ptr<ByteStream>> SrtByteStreamProvider::Open(
    ByteStreamRequest request, std::shared_ptr<ByteStreamCallbacks> callbacks) {
  if (callbacks == nullptr) {
    return absl::InvalidArgumentError("callbacks are required");
  }
  if (request.offset != 0 || request.length.has_value()) {
    return absl::InvalidArgumentError("an SRT stream cannot be ranged");
  }
  if (!library_->Started()) {
    return absl::UnavailableError("the SRT library did not start");
  }
  absl::StatusOr<SrtEndpoint> endpoint =
      ParseSrtUrl(request.url, options_, request.options);
  if (!endpoint.ok()) {
    return endpoint.status();
  }
  if (request.connect_timeout > absl::ZeroDuration()) {
    endpoint->connect_timeout_ms =
        std::clamp(absl::ToInt64Milliseconds(request.connect_timeout),
                   kMinSrtConnectTimeoutMs, kMaxSrtConnectTimeoutMs);
  }
  std::optional<std::string> passphrase;
  if (request.credential.has_value() && !request.credential->password.empty()) {
    if (request.credential->password.size() < kMinSrtPassphraseBytes ||
        request.credential->password.size() > kMaxSrtPassphraseBytes) {
      return absl::InvalidArgumentError(
          "the SRT passphrase must be 10 to 79 bytes long");
    }
    passphrase = request.credential->password;
  }
  std::string final_url = request.url;
  if (const size_t mark = final_url.find_first_of("?#");
      mark != std::string::npos) {
    final_url.resize(mark);
  }
  return std::make_unique<SrtStream>(
      *std::move(endpoint), std::move(passphrase), std::move(final_url),
      library_, std::move(callbacks));
}

}
