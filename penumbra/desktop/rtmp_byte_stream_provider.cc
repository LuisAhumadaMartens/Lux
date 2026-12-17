#include "penumbra/desktop/rtmp_byte_stream_provider.h"

#include <curl/curl.h>
#include <curl/easy.h>
#include <curl/system.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/rtmp.h"

namespace penumbra::desktop {
namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
constexpr int kSendFlags = MSG_DONTWAIT;
#endif

#ifdef __APPLE__
constexpr bool kSystemTrustStore = true;
#else
constexpr bool kSystemTrustStore = false;
#endif

constexpr std::size_t kReadBufferBytes = 65536;
constexpr int kMaxReadsPerWake = 32;
constexpr std::string_view kFlvContentType = "video/x-flv";

using Clock = std::chrono::steady_clock;

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      Clock::now().time_since_epoch()));
}

class FileDescriptor {
 public:
  explicit FileDescriptor(int fd) : fd_(fd) {}
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;
  FileDescriptor(FileDescriptor&& other) noexcept
      : fd_(std::exchange(other.fd_, -1)) {}
  FileDescriptor& operator=(FileDescriptor&&) = delete;
  ~FileDescriptor() { Reset(); }

  [[nodiscard]] int get() const { return fd_; }

  void Reset() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }

 private:
  int fd_ = -1;
};

struct IoResult {
  enum class Kind {
    kOk,
    kWantRead,
    kWantWrite,
    kClosed,
    kError,
  };

  Kind kind = Kind::kOk;
  std::size_t bytes = 0;
  std::string error;
};

std::optional<std::string> FindSystemCaBundle() {
  if (kSystemTrustStore) {
    return std::nullopt;
  }
  static constexpr std::array<std::string_view, 6> kCandidates = {
      "/etc/ssl/certs/ca-certificates.crt",
      "/etc/pki/tls/certs/ca-bundle.crt",
      "/etc/ssl/ca-bundle.pem",
      "/etc/pki/tls/cacert.pem",
      "/etc/ssl/cert.pem",
      "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
  };
  for (const std::string_view candidate : kCandidates) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(std::string(candidate), ec)) {
      return std::string(candidate);
    }
  }
  return std::nullopt;
}

void InitialiseCurl() {
  static const CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);
  static_cast<void>(result);
}

struct CurlDeleter {
  void operator()(CURL* easy) const { curl_easy_cleanup(easy); }
};

int CancelCallback(void* clientp, curl_off_t download_total,
                   curl_off_t download_now, curl_off_t upload_total,
                   curl_off_t upload_now) {
  static_cast<void>(download_total);
  static_cast<void>(download_now);
  static_cast<void>(upload_total);
  static_cast<void>(upload_now);
  const auto* cancelled = static_cast<const std::atomic<bool>*>(clientp);
  return cancelled->load() ? 1 : 0;
}

bool IsTlsFailure(CURLcode code) {
  return code == CURLE_PEER_FAILED_VERIFICATION ||
         code == CURLE_SSL_CONNECT_ERROR || code == CURLE_SSL_CERTPROBLEM ||
         code == CURLE_SSL_CACERT_BADFILE || code == CURLE_SSL_CIPHER ||
         code == CURLE_SSL_ENGINE_NOTFOUND || code == CURLE_SSL_ISSUER_ERROR ||
         code == CURLE_SSL_PINNEDPUBKEYNOTMATCH ||
         code == CURLE_SSL_INVALIDCERTSTATUS;
}

class CurlConnection {
 public:
  static absl::StatusOr<std::unique_ptr<CurlConnection>> Open(
      const protocol::RtmpUrl& url,
      const std::optional<std::string>& ca_bundle_path, int64_t timeout_ms,
      const std::atomic<bool>& cancelled) {
    InitialiseCurl();
    std::unique_ptr<CURL, CurlDeleter> easy(curl_easy_init());
    if (easy == nullptr) {
      return absl::InternalError("cannot create a network handle");
    }
    const std::string host = url.host.find(':') != std::string::npos
                                 ? "[" + url.host + "]"
                                 : url.host;
    const std::string target = absl::StrCat(url.secure ? "https" : "http",
                                            "://", host, ":", url.port, "/");
    std::array<char, CURL_ERROR_SIZE> error_buffer{};
    CURL* handle = easy.get();
    curl_easy_setopt(handle, CURLOPT_URL, target.c_str());
    curl_easy_setopt(handle, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, error_buffer.data());
    curl_easy_setopt(handle, CURLOPT_PROXY, "");
    curl_easy_setopt(handle, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_HTTP_VERSION,
                     static_cast<long>(CURL_HTTP_VERSION_1_1));
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS,
                     static_cast<long>(timeout_ms));
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 2L);
    const std::optional<std::string> bundle =
        ca_bundle_path.has_value() ? ca_bundle_path : FindSystemCaBundle();
    if (bundle.has_value()) {
      curl_easy_setopt(handle, CURLOPT_CAINFO, bundle->c_str());
    }
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, &CancelCallback);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &cancelled);
    const CURLcode code = curl_easy_perform(handle);
    if (code != CURLE_OK) {
      return FailureStatus(code, error_buffer.data());
    }
    curl_socket_t socket = CURL_SOCKET_BAD;
    if (curl_easy_getinfo(handle, CURLINFO_ACTIVESOCKET, &socket) != CURLE_OK ||
        socket == CURL_SOCKET_BAD) {
      return absl::UnavailableError("cannot get the RTMP connection socket");
    }
    return std::unique_ptr<CurlConnection>(
        new CurlConnection(std::move(easy), socket));
  }

  [[nodiscard]] int Socket() const { return static_cast<int>(socket_); }

  IoResult Read(std::span<uint8_t> buffer) {
    std::size_t received = 0;
    const CURLcode code =
        curl_easy_recv(easy_.get(), buffer.data(), buffer.size(), &received);
    if (code == CURLE_OK) {
      if (received == 0) {
        return {.kind = IoResult::Kind::kClosed, .bytes = 0, .error = {}};
      }
      return {.kind = IoResult::Kind::kOk, .bytes = received, .error = {}};
    }
    if (code == CURLE_AGAIN) {
      return {.kind = IoResult::Kind::kWantRead, .bytes = 0, .error = {}};
    }
    if (code == CURLE_RECV_ERROR) {
      return {.kind = IoResult::Kind::kClosed, .bytes = 0, .error = {}};
    }
    return {.kind = IoResult::Kind::kError,
            .bytes = 0,
            .error = absl::StrCat("cannot receive from the RTMP server: ",
                                  curl_easy_strerror(code))};
  }

  IoResult Write(std::span<const uint8_t> data) {
    std::size_t sent = 0;
    const CURLcode code =
        curl_easy_send(easy_.get(), data.data(), data.size(), &sent);
    if (code == CURLE_OK) {
      return {.kind = IoResult::Kind::kOk, .bytes = sent, .error = {}};
    }
    if (code == CURLE_AGAIN) {
      return {.kind = IoResult::Kind::kWantWrite, .bytes = 0, .error = {}};
    }
    if (code == CURLE_SEND_ERROR) {
      return {.kind = IoResult::Kind::kClosed, .bytes = 0, .error = {}};
    }
    return {.kind = IoResult::Kind::kError,
            .bytes = 0,
            .error = absl::StrCat("cannot send to the RTMP server: ",
                                  curl_easy_strerror(code))};
  }

 private:
  CurlConnection(std::unique_ptr<CURL, CurlDeleter> easy, curl_socket_t socket)
      : easy_(std::move(easy)), socket_(socket) {}

  static absl::Status FailureStatus(CURLcode code, std::string_view detail) {
    const std::string text =
        detail.empty() ? curl_easy_strerror(code) : std::string(detail);
    if (code == CURLE_OPERATION_TIMEDOUT) {
      return absl::DeadlineExceededError(
          "the RTMP server did not accept the connection in time");
    }
    if (code == CURLE_ABORTED_BY_CALLBACK) {
      return absl::CancelledError("the stream was cancelled");
    }
    if (IsTlsFailure(code)) {
      return absl::UnavailableError(
          absl::StrCat("the TLS handshake failed: ", text));
    }
    return absl::UnavailableError(
        absl::StrCat("cannot connect to the RTMP server: ", text));
  }

  std::unique_ptr<CURL, CurlDeleter> easy_;
  curl_socket_t socket_;
};

enum class WaitResult {
  kReady,
  kTimeout,
  kCancelled,
  kError,
};

class RtmpStream final : public RtmpByteStream {
 public:
  RtmpStream(protocol::RtmpUrl url, RtmpProviderOptions options,
             FileDescriptor wake_read, FileDescriptor wake_write,
             std::shared_ptr<ByteStreamCallbacks> callbacks)
      : url_(std::move(url)),
        options_(std::move(options)),
        wake_read_(std::move(wake_read)),
        wake_write_(std::move(wake_write)),
        callbacks_(std::move(callbacks)),
        client_(MakeConfig(url_)) {
    worker_ = std::thread([this] { Run(); });
  }

  RtmpStream(const RtmpStream&) = delete;
  RtmpStream& operator=(const RtmpStream&) = delete;

  ~RtmpStream() override {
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

  [[nodiscard]] RtmpStreamStatistics Statistics() const override {
    const std::scoped_lock lock(mutex_);
    return statistics_;
  }

 private:
  static protocol::RtmpPlayConfig MakeConfig(const protocol::RtmpUrl& url) {
    protocol::RtmpPlayConfig config;
    config.app = url.app;
    config.stream = url.stream;
    config.tc_url = url.tc_url;
    std::random_device device;
    config.random_seed = (static_cast<uint64_t>(device()) << 32) | device();
    return config;
  }

  void Wake() const {
    const uint8_t byte = 1;
    static_cast<void>(send(wake_write_.get(), &byte, sizeof(byte), kSendFlags));
  }

  void DrainWake() const {
    std::array<uint8_t, 16> sink{};
    static_cast<void>(
        recv(wake_read_.get(), sink.data(), sink.size(), MSG_DONTWAIT));
  }

  void Fail(absl::Status error) {
    if (!cancelled_) {
      static_cast<void>(callbacks_->OnError(std::move(error)));
    }
    finished_ = true;
  }

  WaitResult Wait(int socket, int16_t events, absl::Duration deadline,
                  bool bounded) {
    while (true) {
      if (cancelled_) {
        return WaitResult::kCancelled;
      }
      int timeout = -1;
      if (bounded) {
        const int64_t remaining = absl::ToInt64Milliseconds(deadline - Now());
        if (remaining <= 0) {
          return WaitResult::kTimeout;
        }
        timeout = static_cast<int>(std::min<int64_t>(remaining, 1000));
      }
      std::array<pollfd, 2> descriptors{};
      descriptors[0] = {.fd = socket, .events = events, .revents = 0};
      descriptors[1] = {.fd = wake_read_.get(), .events = POLLIN, .revents = 0};
      const int ready = poll(descriptors.data(), descriptors.size(), timeout);
      if (ready < 0) {
        if (errno == EINTR) {
          continue;
        }
        return WaitResult::kError;
      }
      if ((descriptors[1].revents & POLLIN) != 0) {
        DrainWake();
        if (cancelled_) {
          return WaitResult::kCancelled;
        }
      }
      if (descriptors[0].revents != 0) {
        return WaitResult::kReady;
      }
    }
  }

  absl::Status Establish(absl::Duration deadline) {
    const int64_t remaining =
        std::max<int64_t>(1, absl::ToInt64Milliseconds(deadline - Now()));
    absl::StatusOr<std::unique_ptr<CurlConnection>> connected =
        CurlConnection::Open(url_, options_.ca_bundle_path, remaining,
                             cancelled_);
    if (!connected.ok()) {
      return connected.status();
    }
    connection_ = *std::move(connected);
    return absl::OkStatus();
  }

  absl::Status FailureStatus() const {
    const std::string& message = client_.FailureMessage();
    if (client_.Failure() == protocol::RtmpFailure::kProtocol) {
      return absl::DataLossError(
          absl::StrCat("the RTMP server sent invalid data: ", message));
    }
    if (absl::StrContains(message, "StreamNotFound") ||
        absl::StrContains(message, "BadName")) {
      return absl::NotFoundError(
          absl::StrCat("the RTMP server cannot find the stream: ", message));
    }
    if (absl::StrContains(message, "Rejected") ||
        absl::StrContains(message, "InvalidApp")) {
      return absl::PermissionDeniedError(
          absl::StrCat("the RTMP server refused the connection: ", message));
    }
    return absl::UnavailableError(
        absl::StrCat("the RTMP server rejected playback: ", message));
  }

  bool QueueClientOutput() {
    std::vector<uint8_t> output = client_.TakeOutput();
    pending_out_.insert(pending_out_.end(), output.begin(), output.end());
    return !output.empty();
  }

  bool FlushOutput() {
    while (!pending_out_.empty()) {
      const IoResult result = connection_->Write(pending_out_);
      if (result.kind == IoResult::Kind::kOk) {
        pending_out_.erase(
            pending_out_.begin(),
            pending_out_.begin() + static_cast<std::ptrdiff_t>(result.bytes));
        continue;
      }
      if (result.kind == IoResult::Kind::kWantRead ||
          result.kind == IoResult::Kind::kWantWrite) {
        break;
      }
      if (result.kind == IoResult::Kind::kClosed) {
        pending_out_.clear();
        return true;
      }
      return false;
    }
    return true;
  }

  bool Deliver() {
    std::vector<uint8_t> flv = client_.TakeFlv();
    if (flv.empty()) {
      return true;
    }
    {
      const std::scoped_lock lock(mutex_);
      statistics_.bytes_delivered += flv.size();
    }
    ByteStreamChunk chunk;
    chunk.data = SharedBytes::Copy(flv);
    chunk.arrival_time = Now();
    return callbacks_->OnData(std::move(chunk)).ok();
  }

  void PublishStatistics() {
    const std::scoped_lock lock(mutex_);
    statistics_.protocol = client_.Stats();
    statistics_.playing = client_.Played();
  }

  bool OpenIfPlaying() {
    if (opened_ || !client_.Played()) {
      return true;
    }
    opened_ = true;
    ByteStreamInfo info;
    info.seekable = false;
    info.content_type = std::string(kFlvContentType);
    return callbacks_->OnOpen(std::move(info)).ok();
  }

  bool Handle(std::span<const uint8_t> bytes) {
    const bool accepted = client_.Receive(bytes);
    QueueClientOutput();
    PublishStatistics();
    if (!accepted) {
      Fail(FailureStatus());
      return false;
    }
    if (!OpenIfPlaying()) {
      finished_ = true;
      return false;
    }
    if (!Deliver()) {
      finished_ = true;
      return false;
    }
    if (client_.State() == protocol::RtmpState::kEnded) {
      static_cast<void>(callbacks_->OnEnd());
      finished_ = true;
      return false;
    }
    return true;
  }

  bool ReadAvailable(std::vector<uint8_t>& buffer, bool& want_write) {
    more_to_read_ = false;
    for (int i = 0; i < kMaxReadsPerWake; ++i) {
      const IoResult result = connection_->Read(buffer);
      switch (result.kind) {
        case IoResult::Kind::kOk:
          if (!Handle(std::span<const uint8_t>(buffer.data(), result.bytes))) {
            return false;
          }
          continue;
        case IoResult::Kind::kWantRead:
          return true;
        case IoResult::Kind::kWantWrite:
          want_write = true;
          return true;
        case IoResult::Kind::kClosed:
          if (client_.Played()) {
            if (!Deliver()) {
              finished_ = true;
              return false;
            }
            static_cast<void>(callbacks_->OnEnd());
            finished_ = true;
          } else {
            Fail(absl::UnavailableError(
                "the RTMP server closed the connection before playback "
                "started"));
          }
          return false;
        case IoResult::Kind::kError:
          Fail(absl::UnavailableError(result.error));
          return false;
      }
    }
    more_to_read_ = true;
    return true;
  }

  void Run() {
    const absl::Duration deadline =
        Now() + absl::Milliseconds(options_.connect_timeout_ms);
    if (const absl::Status established = Establish(deadline);
        !established.ok()) {
      Fail(established);
      return;
    }
    client_.Start();
    QueueClientOutput();
    std::vector<uint8_t> buffer(kReadBufferBytes);
    while (!cancelled_ && !finished_) {
      bool want_write = false;
      if (!FlushOutput()) {
        Fail(absl::UnavailableError("cannot send to the RTMP server"));
        return;
      }
      want_write = !pending_out_.empty();
      const bool paused = paused_;
      const bool bounded = !client_.Played();
      int16_t events = paused ? 0 : POLLIN;
      if (want_write) {
        events = static_cast<int16_t>(events | POLLOUT);
      }
      const WaitResult waited =
          more_to_read_ && !paused
              ? WaitResult::kReady
              : Wait(connection_->Socket(), events, deadline, bounded);
      if (waited == WaitResult::kCancelled) {
        break;
      }
      if (waited == WaitResult::kTimeout) {
        Fail(absl::DeadlineExceededError(
            "the RTMP server did not start playback in time"));
        return;
      }
      if (waited == WaitResult::kError) {
        Fail(absl::UnavailableError("cannot wait for RTMP data"));
        return;
      }
      if (paused_) {
        continue;
      }
      if (!ReadAvailable(buffer, want_write)) {
        return;
      }
    }
    finished_ = true;
  }

  protocol::RtmpUrl url_;
  RtmpProviderOptions options_;
  FileDescriptor wake_read_;
  FileDescriptor wake_write_;
  std::shared_ptr<ByteStreamCallbacks> callbacks_;
  protocol::RtmpPlayClient client_;
  std::unique_ptr<CurlConnection> connection_;
  std::vector<uint8_t> pending_out_;
  bool opened_ = false;
  bool more_to_read_ = false;
  std::atomic<bool> cancelled_{false};
  std::atomic<bool> paused_{false};
  std::atomic<bool> finished_{false};
  mutable std::mutex mutex_;
  RtmpStreamStatistics statistics_;
  std::thread worker_;
};

}

absl::StatusOr<RtmpProviderOptions> ApplyRtmpOptions(
    RtmpProviderOptions defaults, const std::vector<ProtocolOption>& options) {
  for (const ProtocolOption& option : options) {
    if (option.key != "network.rtmp.connect_timeout_ms") {
      continue;
    }
    int64_t parsed = 0;
    if (!absl::SimpleAtoi(option.value, &parsed) ||
        parsed < kMinRtmpConnectTimeoutMs ||
        parsed > kMaxRtmpConnectTimeoutMs) {
      return absl::InvalidArgumentError(absl::StrCat(
          "the RTMP connection timeout must be between ",
          kMinRtmpConnectTimeoutMs, " and ", kMaxRtmpConnectTimeoutMs, " ms"));
    }
    defaults.connect_timeout_ms = parsed;
  }
  return defaults;
}

RtmpByteStreamProvider::RtmpByteStreamProvider(RtmpProviderOptions options)
    : options_(std::move(options)) {
  options_.connect_timeout_ms =
      std::clamp(options_.connect_timeout_ms, kMinRtmpConnectTimeoutMs,
                 kMaxRtmpConnectTimeoutMs);
}

std::vector<std::string> RtmpByteStreamProvider::Schemes() const {
  return {"rtmp", "rtmps"};
}

absl::StatusOr<std::unique_ptr<ByteStream>> RtmpByteStreamProvider::Open(
    ByteStreamRequest request, std::shared_ptr<ByteStreamCallbacks> callbacks) {
  if (callbacks == nullptr) {
    return absl::InvalidArgumentError("callbacks are required");
  }
  if (request.offset != 0 || request.length.has_value()) {
    return absl::InvalidArgumentError("an RTMP stream cannot be ranged");
  }
  if (request.credential.has_value()) {
    return absl::InvalidArgumentError(
        "RTMP authentication is not supported; remove the credentials");
  }
  std::optional<protocol::RtmpUrl> url = protocol::ParseRtmpUrl(request.url);
  if (!url.has_value()) {
    return absl::InvalidArgumentError(
        "an RTMP URL needs a host, an application and a stream name");
  }
  absl::StatusOr<RtmpProviderOptions> options =
      ApplyRtmpOptions(options_, request.options);
  if (!options.ok()) {
    return options.status();
  }
  std::array<int, 2> pipe_fds{-1, -1};
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, pipe_fds.data()) != 0) {
    return absl::UnavailableError("cannot create the wake-up channel");
  }
  FileDescriptor wake_read(pipe_fds[0]);
  FileDescriptor wake_write(pipe_fds[1]);
  return std::make_unique<RtmpStream>(
      *std::move(url), *std::move(options), std::move(wake_read),
      std::move(wake_write), std::move(callbacks));
}

}
