#include "penumbra/desktop/rtsp_elementary_stream_provider.h"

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
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/desktop/crypto_digest_hasher.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtcp_receiver_report.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtp_track_receiver.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_client.h"
#include "penumbra/protocol/rtsp_message.h"
#include "umbra/codec/aac.h"
#include "umbra/codec/avc.h"
#include "umbra/codec/codec_string.h"
#include "umbra/codec/hevc.h"

namespace penumbra::desktop {
namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
constexpr int kSendFlags = MSG_DONTWAIT;
#endif

constexpr std::size_t kReadBufferBytes = 65536;
constexpr int kMaxReadsPerWake = 32;
constexpr std::string_view kScheme = "rtsp://";
constexpr std::string_view kUserAgent = "Lux";
constexpr std::string_view kRtcpCname = "lux";
constexpr std::array<uint8_t, 4> kStartCode = {0, 0, 0, 1};

using Clock = std::chrono::steady_clock;

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      Clock::now().time_since_epoch()));
}

int64_t NowUs() { return absl::ToInt64Microseconds(Now()); }

uint32_t RandomWord() {
  std::random_device device;
  return device();
}

uint64_t RandomSeed() {
  std::random_device device;
  return (static_cast<uint64_t>(device()) << 32U) | device();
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

std::optional<int> HexValue(char digit) {
  if (digit >= '0' && digit <= '9') {
    return digit - '0';
  }
  const char lower = absl::ascii_tolower(static_cast<unsigned char>(digit));
  if (lower >= 'a' && lower <= 'f') {
    return lower - 'a' + 10;
  }
  return std::nullopt;
}

std::optional<std::string> PercentDecode(std::string_view text) {
  std::string decoded;
  decoded.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '%') {
      decoded.push_back(text[i]);
      continue;
    }
    if (i + 2 >= text.size()) {
      return std::nullopt;
    }
    const std::optional<int> high = HexValue(text[i + 1]);
    const std::optional<int> low = HexValue(text[i + 2]);
    if (!high.has_value() || !low.has_value()) {
      return std::nullopt;
    }
    decoded.push_back(static_cast<char>((*high * 16) + *low));
    i += 2;
  }
  return decoded;
}

std::vector<uint8_t> AnnexB(const std::vector<std::vector<uint8_t>>& units) {
  std::vector<uint8_t> data;
  for (const std::vector<uint8_t>& unit : units) {
    data.insert(data.end(), kStartCode.begin(), kStartCode.end());
    data.insert(data.end(), unit.begin(), unit.end());
  }
  return data;
}

StreamInfo BaseInfo(const protocol::RtspTrack& track) {
  StreamInfo info;
  info.track_id = track.index + 1;
  info.time_base = kMicrosecondTimeBase;
  return info;
}

StreamInfo InBandVideo(StreamInfo info, CodecId codec) {
  info.codec = codec;
  info.nal_unit_framing = NalUnitFraming::kAnnexB;
  info.format = VideoInfo{};
  return info;
}

absl::StatusOr<StreamInfo> H264Info(const protocol::RtspTrack& track) {
  StreamInfo info = InBandVideo(BaseInfo(track), CodecId::kH264);
  if (track.format.parameter_sets.empty()) {
    return info;
  }
  const std::vector<uint8_t> sets = AnnexB(track.format.parameter_sets);
  const absl::StatusOr<umbra::codec::AvcConfig> config =
      umbra::codec::AvcConfigFromAnnexB(sets);
  if (!config.ok() || config->sps.empty()) {
    return info;
  }
  const absl::StatusOr<umbra::codec::H264Sps> sps =
      umbra::codec::ParseH264Sps(config->sps.front());
  const absl::StatusOr<std::vector<uint8_t>> record =
      umbra::codec::SerializeAvcC(*config);
  if (!sps.ok() || !record.ok()) {
    return info;
  }
  const umbra::codec::CodecDescription description =
      umbra::codec::ToCodec(*config);
  info.codec_string = umbra::codec::FormatCodecString(description);
  info.codec_config = SharedBytes::Copy(*record);
  info.nal_length_size = config->nal_length_size;
  info.format = umbra::codec::ToVideoInfo(*sps);
  return info;
}

absl::StatusOr<StreamInfo> HevcInfo(const protocol::RtspTrack& track) {
  StreamInfo info = InBandVideo(BaseInfo(track), CodecId::kHevc);
  if (track.format.parameter_sets.empty()) {
    return info;
  }
  const std::vector<uint8_t> sets = AnnexB(track.format.parameter_sets);
  const absl::StatusOr<umbra::codec::HevcConfig> config =
      umbra::codec::HevcConfigFromAnnexB(sets);
  if (!config.ok()) {
    return info;
  }
  const umbra::codec::HevcNalArray* sps_array = nullptr;
  for (const umbra::codec::HevcNalArray& array : config->arrays) {
    if (array.nal_unit_type == umbra::codec::kHevcSpsNalType &&
        !array.units.empty()) {
      sps_array = &array;
      break;
    }
  }
  if (sps_array == nullptr) {
    return info;
  }
  const absl::StatusOr<umbra::codec::HevcSps> sps =
      umbra::codec::ParseHevcSps(sps_array->units.front());
  const absl::StatusOr<std::vector<uint8_t>> record =
      umbra::codec::SerializeHvcC(*config);
  if (!sps.ok() || !record.ok()) {
    return info;
  }
  const umbra::codec::CodecDescription description =
      umbra::codec::ToCodec(*config);
  info.codec_string = umbra::codec::FormatCodecString(description);
  info.codec_config = SharedBytes::Copy(*record);
  info.nal_length_size = config->nal_length_size;
  info.format = umbra::codec::ToVideoInfo(*sps);
  return info;
}

absl::StatusOr<StreamInfo> AacInfo(const protocol::RtspTrack& track) {
  if (track.format.audio_config.empty()) {
    return absl::UnimplementedError(
        "an RTSP AAC track without an AudioSpecificConfig cannot be decoded");
  }
  const absl::StatusOr<umbra::codec::AacConfig> config =
      umbra::codec::ParseAudioSpecificConfig(track.format.audio_config);
  if (!config.ok()) {
    return absl::DataLossError(
        "the RTSP AAC track has an invalid AudioSpecificConfig");
  }
  StreamInfo info = BaseInfo(track);
  info.codec = CodecId::kAac;
  info.aac_framing = AacFraming::kRaw;
  info.codec_config = SharedBytes::Copy(track.format.audio_config);
  info.codec_string =
      umbra::codec::FormatCodecString(umbra::codec::ToCodec(*config));
  info.format = umbra::codec::ToAudioInfo(*config);
  return info;
}

absl::Status ParseUserInfo(std::string_view user_info, RtspUrl& parsed) {
  const std::size_t colon = user_info.find(':');
  std::optional<std::string> username =
      PercentDecode(user_info.substr(0, colon));
  std::optional<std::string> password =
      colon == std::string_view::npos
          ? std::optional<std::string>(std::string())
          : PercentDecode(user_info.substr(colon + 1));
  if (!username.has_value() || !password.has_value()) {
    return absl::InvalidArgumentError(
        "the RTSP URL has invalid user information");
  }
  if (!username->empty() || !password->empty()) {
    parsed.credential = Credential{.username = *std::move(username),
                                   .password = *std::move(password)};
  }
  return absl::OkStatus();
}

absl::StatusOr<std::string_view> SplitHost(std::string_view authority,
                                           RtspUrl& parsed) {
  if (!authority.starts_with('[')) {
    const std::size_t colon = authority.rfind(':');
    parsed.host = std::string(authority.substr(0, colon));
    return colon == std::string_view::npos ? std::string_view()
                                           : authority.substr(colon + 1);
  }
  const std::size_t close = authority.find(']');
  if (close == std::string_view::npos || close == 1) {
    return absl::InvalidArgumentError("the RTSP URL has an invalid host");
  }
  parsed.host = std::string(authority.substr(1, close - 1));
  const std::string_view after = authority.substr(close + 1);
  if (after.empty()) {
    return std::string_view();
  }
  if (!after.starts_with(':')) {
    return absl::InvalidArgumentError("the RTSP URL has an invalid host");
  }
  return after.substr(1);
}

absl::Status ParseHostPort(std::string_view authority, RtspUrl& parsed) {
  const absl::StatusOr<std::string_view> port_text =
      SplitHost(authority, parsed);
  if (!port_text.ok()) {
    return port_text.status();
  }
  if (parsed.host.empty()) {
    return absl::InvalidArgumentError("an RTSP URL needs a host");
  }
  if (port_text->empty()) {
    return absl::OkStatus();
  }
  uint32_t port = 0;
  if (!absl::SimpleAtoi(*port_text, &port) || port == 0 || port > 65535) {
    return absl::InvalidArgumentError("the RTSP URL has an invalid port");
  }
  parsed.port = static_cast<uint16_t>(port);
  return absl::OkStatus();
}

struct IoResult {
  enum class Kind {
    kOk,
    kWantIo,
    kClosed,
    kError,
  };

  Kind kind = Kind::kOk;
  std::size_t bytes = 0;
  std::string error;
};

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

class CurlConnection {
 public:
  static absl::StatusOr<std::unique_ptr<CurlConnection>> Open(
      const RtspUrl& url, int64_t timeout_ms,
      const std::atomic<bool>& cancelled) {
    InitialiseCurl();
    std::unique_ptr<CURL, CurlDeleter> easy(curl_easy_init());
    if (easy == nullptr) {
      return absl::InternalError("cannot create a network handle");
    }
    const std::string host = url.host.find(':') != std::string::npos
                                 ? "[" + url.host + "]"
                                 : url.host;
    const std::string target =
        absl::StrCat("rtsp://", host, ":", url.port, "/");
    std::array<char, CURL_ERROR_SIZE> error_buffer{};
    CURL* handle = easy.get();
    curl_easy_setopt(handle, CURLOPT_URL, target.c_str());
    curl_easy_setopt(handle, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, error_buffer.data());
    curl_easy_setopt(handle, CURLOPT_PROXY, "");
    curl_easy_setopt(handle, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    if (curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "rtsp") != CURLE_OK) {
      return absl::UnimplementedError(
          "the network library was built without RTSP");
    }
    curl_easy_setopt(handle, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS,
                     static_cast<long>(timeout_ms));
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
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
      return absl::UnavailableError("cannot get the RTSP connection socket");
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
      return {.kind = IoResult::Kind::kWantIo, .bytes = 0, .error = {}};
    }
    if (code == CURLE_RECV_ERROR) {
      return {.kind = IoResult::Kind::kClosed, .bytes = 0, .error = {}};
    }
    return {.kind = IoResult::Kind::kError,
            .bytes = 0,
            .error = absl::StrCat("cannot receive from the RTSP server: ",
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
      return {.kind = IoResult::Kind::kWantIo, .bytes = 0, .error = {}};
    }
    return {.kind = IoResult::Kind::kError,
            .bytes = 0,
            .error = absl::StrCat("cannot send to the RTSP server: ",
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
          "the RTSP server did not accept the connection in time");
    }
    if (code == CURLE_ABORTED_BY_CALLBACK) {
      return absl::CancelledError("the stream was cancelled");
    }
    return absl::UnavailableError(
        absl::StrCat("cannot connect to the RTSP server: ", text));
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

class RtspStream final : public RtspElementaryStream {
 public:
  RtspStream(RtspUrl url, RtspProviderOptions options, FileDescriptor wake_read,
             FileDescriptor wake_write,
             std::shared_ptr<ElementaryStreamCallbacks> callbacks)
      : url_(std::move(url)),
        options_(std::move(options)),
        wake_read_(std::move(wake_read)),
        wake_write_(std::move(wake_write)),
        callbacks_(std::move(callbacks)),
        client_(MakeConfig(url_, options_)) {
    worker_ = std::thread([this] { Run(); });
  }

  RtspStream(const RtspStream&) = delete;
  RtspStream& operator=(const RtspStream&) = delete;

  ~RtspStream() override {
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

  [[nodiscard]] RtspStreamStatistics Statistics() const override {
    const std::scoped_lock lock(mutex_);
    return statistics_;
  }

 private:
  struct Track {
    uint32_t index = 0;
    uint8_t rtcp_channel = 1;
    std::shared_ptr<const StreamInfo> info;
    std::unique_ptr<protocol::RtpTrackReceiver> receiver;
    bool discontinuity = false;
    int64_t next_report_us = 0;
  };

  static protocol::RtspClientConfig MakeConfig(
      const RtspUrl& url, const RtspProviderOptions& options) {
    protocol::RtspClientConfig config;
    config.url = url.url;
    if (url.credential.has_value()) {
      config.credentials = protocol::RtspCredentials(url.credential->username,
                                                     url.credential->password);
    }
    config.transport = protocol::RtspTransportMode::kTcp;
    config.request_timeout_us = options.connect_timeout_ms * 1000;
    config.user_agent = std::string(kUserAgent);
    config.digest_hasher = std::make_shared<CryptoDigestHasher>(options.crypto);
    std::random_device device;
    config.client_nonce = absl::StrCat(absl::Hex(device(), absl::kZeroPad8),
                                       absl::Hex(device(), absl::kZeroPad8));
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
    if (!cancelled_ && !finished_) {
      static_cast<void>(callbacks_->OnError(std::move(error)));
    }
    finished_ = true;
  }

  void Finish() {
    if (!cancelled_ && !finished_) {
      static_cast<void>(callbacks_->OnEnd());
    }
    finished_ = true;
  }

  absl::Status Connect(absl::Duration deadline) {
    const int64_t remaining =
        std::max<int64_t>(1, absl::ToInt64Milliseconds(deadline - Now()));
    absl::StatusOr<std::unique_ptr<CurlConnection>> connected =
        CurlConnection::Open(url_, remaining, cancelled_);
    if (!connected.ok()) {
      return connected.status();
    }
    connection_ = *std::move(connected);
    return absl::OkStatus();
  }

  WaitResult Wait(int socket, int16_t events, absl::Duration deadline,
                  bool bounded) {
    while (true) {
      if (cancelled_) {
        return WaitResult::kCancelled;
      }
      int timeout = -1;
      if (bounded) {
        const int64_t remaining_us =
            absl::ToInt64Microseconds(deadline - Now());
        if (remaining_us <= 0) {
          return WaitResult::kTimeout;
        }
        timeout = static_cast<int>(
            std::min<int64_t>((remaining_us + 999) / 1000, 1000));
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
        return WaitResult::kReady;
      }
      if (descriptors[0].revents != 0) {
        return WaitResult::kReady;
      }
      if (bounded && Now() >= deadline) {
        return WaitResult::kTimeout;
      }
    }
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
      return result.kind == IoResult::Kind::kWantIo;
    }
    return true;
  }

  void StartTracks(const std::vector<protocol::RtspTrack>& tracks) {
    std::vector<StreamInfo> streams;
    tracks_.clear();
    protocol::JitterBufferConfig jitter;
    jitter.reorder_window_us = options_.jitter_buffer_ms * 1000;
    const int64_t now_us = NowUs();
    absl::Status first_error = absl::OkStatus();
    for (const protocol::RtspTrack& track : tracks) {
      absl::StatusOr<StreamInfo> info = RtspTrackStreamInfo(track);
      if (!info.ok()) {
        if (first_error.ok()) {
          first_error = info.status();
        }
        continue;
      }
      Track entry;
      entry.index = track.index;
      entry.rtcp_channel = track.rtcp_channel;
      entry.info = std::make_shared<const StreamInfo>(*info);
      entry.receiver =
          std::make_unique<protocol::RtpTrackReceiver>(track.format, jitter);
      entry.next_report_us = now_us + ReportIntervalUs(true);
      streams.push_back(*std::move(info));
      tracks_.push_back(std::move(entry));
    }
    if (tracks_.empty()) {
      client_.Stop(now_us);
      QueueControl();
      Fail(first_error.ok() ? absl::UnimplementedError(
                                  "the RTSP session has no playable track")
                            : first_error);
      return;
    }
    {
      const std::scoped_lock lock(mutex_);
      statistics_.playing = true;
    }
    if (!callbacks_->OnStreams(std::move(streams)).ok()) {
      finished_ = true;
    }
  }

  int64_t ReportIntervalUs(bool initial) {
    protocol::RtcpIntervalInputs inputs;
    inputs.initial = initial;
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    return protocol::RtcpReceiverIntervalUs(inputs, unit(random_));
  }

  Track* FindTrack(uint32_t index) {
    for (Track& track : tracks_) {
      if (track.index == index) {
        return &track;
      }
    }
    return nullptr;
  }

  void QueueControl() {
    for (protocol::RtspAction& action : client_.TakeActions()) {
      if (action.kind == protocol::RtspAction::Kind::kSendControl) {
        pending_out_.insert(pending_out_.end(), action.control_bytes.begin(),
                            action.control_bytes.end());
      }
    }
  }

  void HandleActions(int64_t now_us) {
    for (protocol::RtspAction& action : client_.TakeActions()) {
      if (finished_) {
        return;
      }
      switch (action.kind) {
        case protocol::RtspAction::Kind::kSendControl:
          pending_out_.insert(pending_out_.end(), action.control_bytes.begin(),
                              action.control_bytes.end());
          break;
        case protocol::RtspAction::Kind::kPlaying:
          StartTracks(action.tracks);
          break;
        case protocol::RtspAction::Kind::kMedia:
          if (Track* track = FindTrack(action.track)) {
            if (action.rtcp) {
              track->receiver->OnRtcp(action.payload, now_us);
            } else {
              track->receiver->OnRtp(action.payload, now_us);
            }
          }
          break;
        case protocol::RtspAction::Kind::kFailed:
          Fail(RtspFailureStatus(action.error, action.status));
          break;
        case protocol::RtspAction::Kind::kClosed:
          Finish();
          break;
        case protocol::RtspAction::Kind::kBindUdp:
          client_.OnUdpBindFailed(action.track, now_us);
          break;
        case protocol::RtspAction::Kind::kTracksReady:
        case protocol::RtspAction::Kind::kUnbindUdp:
        case protocol::RtspAction::Kind::kTransportFallback:
          break;
      }
    }
  }

  bool Deliver(Track& track, const std::vector<protocol::ReceivedUnit>& units) {
    for (const protocol::ReceivedUnit& received : units) {
      if (received.unit.damaged) {
        track.discontinuity = true;
        continue;
      }
      EncodedSample sample =
          RtspTrackSample(*track.info, received.unit, received.track_time_us);
      sample.discontinuity = sample.discontinuity || track.discontinuity;
      track.discontinuity = false;
      const std::size_t bytes = sample.data.size();
      if (!callbacks_->OnSample(std::move(sample), Now()).ok()) {
        finished_ = true;
        return false;
      }
      const std::scoped_lock lock(mutex_);
      ++statistics_.samples_delivered;
      statistics_.bytes_delivered += bytes;
    }
    return true;
  }

  bool PollTracks(int64_t now_us, bool flush) {
    for (Track& track : tracks_) {
      const std::vector<protocol::ReceivedUnit> units =
          flush ? track.receiver->Flush() : track.receiver->Poll(now_us);
      if (!Deliver(track, units)) {
        return false;
      }
    }
    return true;
  }

  void SendReports(int64_t now_us) {
    for (Track& track : tracks_) {
      if (now_us < track.next_report_us) {
        continue;
      }
      track.next_report_us = now_us + ReportIntervalUs(false);
      const std::optional<protocol::RtcpReportBlock> block =
          track.receiver->ReceiverReportBlock(now_us);
      if (!block.has_value()) {
        continue;
      }
      const std::vector<uint8_t> report = protocol::SerialiseReceiverReport(
          reporter_ssrc_,
          std::span<const protocol::RtcpReportBlock>(&*block, 1), kRtcpCname);
      const std::vector<uint8_t> frame =
          protocol::FrameInterleaved(track.rtcp_channel, report);
      pending_out_.insert(pending_out_.end(), frame.begin(), frame.end());
    }
  }

  void PublishStatistics() {
    RtspStreamStatistics totals;
    for (const Track& track : tracks_) {
      const protocol::TrackReceiverStats stats = track.receiver->Stats();
      totals.rtp_packets += stats.rtp_packets;
      totals.rtcp_packets += stats.rtcp_packets;
      totals.packets_lost += stats.jitter.lost;
      totals.damaged_units += stats.depacketiser.damaged_units;
    }
    const std::scoped_lock lock(mutex_);
    statistics_.rtp_packets = totals.rtp_packets;
    statistics_.rtcp_packets = totals.rtcp_packets;
    statistics_.packets_lost = totals.packets_lost;
    statistics_.damaged_units = totals.damaged_units;
  }

  std::optional<int64_t> NextDeadlineUs() const {
    std::optional<int64_t> deadline = client_.NextDeadlineUs();
    const auto consider = [&deadline](int64_t value) {
      if (!deadline.has_value() || value < *deadline) {
        deadline = value;
      }
    };
    for (const Track& track : tracks_) {
      if (const std::optional<int64_t> due = track.receiver->NextDeadlineUs()) {
        consider(*due);
      }
      consider(track.next_report_us);
    }
    return deadline;
  }

  bool HandleControl(std::span<const uint8_t> bytes) {
    const int64_t now_us = NowUs();
    client_.OnControlBytes(bytes, now_us);
    HandleActions(now_us);
    return !finished_ && PollTracks(now_us, false);
  }

  void HandleClosed() {
    if (client_.State() == protocol::RtspClientState::kPlaying) {
      if (PollTracks(NowUs(), true)) {
        Finish();
      }
      return;
    }
    Fail(absl::UnavailableError(
        "the RTSP server closed the connection before playback started"));
  }

  bool ReadAvailable(std::vector<uint8_t>& buffer) {
    more_to_read_ = false;
    for (int i = 0; i < kMaxReadsPerWake; ++i) {
      const IoResult result = connection_->Read(buffer);
      switch (result.kind) {
        case IoResult::Kind::kOk:
          if (!HandleControl(
                  std::span<const uint8_t>(buffer.data(), result.bytes))) {
            return false;
          }
          continue;
        case IoResult::Kind::kWantIo:
          return true;
        case IoResult::Kind::kClosed:
          HandleClosed();
          return false;
        case IoResult::Kind::kError:
          Fail(absl::UnavailableError(result.error));
          return false;
      }
    }
    more_to_read_ = true;
    return true;
  }

  void Teardown() {
    client_.Stop(NowUs());
    QueueControl();
    static_cast<void>(FlushOutput());
  }

  bool Step(std::vector<uint8_t>& buffer) {
    if (!FlushOutput()) {
      Fail(absl::UnavailableError("cannot send to the RTSP server"));
      return false;
    }
    const bool paused = paused_;
    int16_t events = paused ? 0 : POLLIN;
    if (!pending_out_.empty()) {
      events = static_cast<int16_t>(events | POLLOUT);
    }
    const std::optional<int64_t> next = NextDeadlineUs();
    const absl::Duration wake_at =
        next.has_value() ? absl::Microseconds(*next) : absl::InfiniteDuration();
    const WaitResult waited =
        more_to_read_ && !paused
            ? WaitResult::kReady
            : Wait(connection_->Socket(), events, wake_at, next.has_value());
    if (waited == WaitResult::kCancelled) {
      return false;
    }
    if (waited == WaitResult::kError) {
      Fail(absl::UnavailableError("cannot wait for RTSP data"));
      return false;
    }
    if (!paused_ && waited == WaitResult::kReady && !ReadAvailable(buffer)) {
      return false;
    }
    const int64_t now_us = NowUs();
    client_.OnTick(now_us);
    HandleActions(now_us);
    if (finished_ || !PollTracks(now_us, false)) {
      return false;
    }
    SendReports(now_us);
    PublishStatistics();
    return true;
  }

  void Run() {
    const absl::Duration deadline =
        Now() + absl::Milliseconds(options_.connect_timeout_ms);
    if (const absl::Status connected = Connect(deadline); !connected.ok()) {
      if (connected.code() != absl::StatusCode::kCancelled) {
        Fail(connected);
      }
      finished_ = true;
      return;
    }
    client_.Start(NowUs());
    HandleActions(NowUs());
    std::vector<uint8_t> buffer(kReadBufferBytes);
    while (!cancelled_ && !finished_ && Step(buffer)) {
    }
    PublishStatistics();
    if (cancelled_ || !finished_) {
      Teardown();
    }
    finished_ = true;
  }

  RtspUrl url_;
  RtspProviderOptions options_;
  FileDescriptor wake_read_;
  FileDescriptor wake_write_;
  std::unique_ptr<CurlConnection> connection_;
  std::shared_ptr<ElementaryStreamCallbacks> callbacks_;
  protocol::RtspClient client_;
  std::vector<Track> tracks_;
  std::vector<uint8_t> pending_out_;
  std::mt19937_64 random_{RandomSeed()};
  uint32_t reporter_ssrc_ = RandomWord();
  bool more_to_read_ = false;
  std::atomic<bool> cancelled_{false};
  std::atomic<bool> paused_{false};
  std::atomic<bool> finished_{false};
  mutable std::mutex mutex_;
  RtspStreamStatistics statistics_;
  std::thread worker_;
};

}

absl::StatusOr<RtspUrl> ParseRtspUrl(std::string_view url) {
  if (url.size() < kScheme.size() ||
      !absl::EqualsIgnoreCase(url.substr(0, kScheme.size()), kScheme)) {
    return absl::InvalidArgumentError("an RTSP URL starts with rtsp://");
  }
  const std::string_view rest = url.substr(kScheme.size());
  const std::size_t authority_end = rest.find_first_of("/?#");
  std::string_view authority = rest.substr(0, authority_end);
  const std::string_view path = authority_end == std::string_view::npos
                                    ? std::string_view()
                                    : rest.substr(authority_end);
  RtspUrl parsed;
  const std::size_t at = authority.rfind('@');
  if (at != std::string_view::npos) {
    if (absl::Status status = ParseUserInfo(authority.substr(0, at), parsed);
        !status.ok()) {
      return status;
    }
    authority = authority.substr(at + 1);
  }
  if (absl::Status status = ParseHostPort(authority, parsed); !status.ok()) {
    return status;
  }
  parsed.url = absl::StrCat(kScheme, authority, path);
  return parsed;
}

absl::StatusOr<StreamInfo> RtspTrackStreamInfo(
    const protocol::RtspTrack& track) {
  switch (track.format.codec) {
    case protocol::PayloadCodec::kH264:
      return H264Info(track);
    case protocol::PayloadCodec::kH265:
      return HevcInfo(track);
    case protocol::PayloadCodec::kAac:
      return AacInfo(track);
    case protocol::PayloadCodec::kMpegTs:
      break;
  }
  return absl::UnimplementedError(
      "MPEG-TS over RTSP is not supported by the elementary-stream provider");
}

EncodedSample RtspTrackSample(const StreamInfo& stream,
                              const protocol::DepacketisedUnit& unit,
                              int64_t track_time_us) {
  EncodedSample sample;
  sample.track_id = stream.track_id;
  sample.pts = Timestamp{.value = track_time_us, .time_base = stream.time_base};
  sample.discontinuity = unit.discontinuity;
  if (stream.type() == StreamType::kVideo) {
    sample.data = SharedBytes::Adopt(AnnexB(unit.parts));
    sample.key_frame = unit.key_frame;
    return sample;
  }
  std::vector<uint8_t> data;
  for (const std::vector<uint8_t>& part : unit.parts) {
    data.insert(data.end(), part.begin(), part.end());
  }
  sample.data = SharedBytes::Adopt(std::move(data));
  sample.dts = sample.pts;
  sample.key_frame = true;
  return sample;
}

absl::Status RtspFailureStatus(protocol::RtspErrorKind error, int status) {
  switch (error) {
    case protocol::RtspErrorKind::kUnauthorized:
      return absl::UnauthenticatedError(
          "the RTSP server did not accept the credentials");
    case protocol::RtspErrorKind::kForbidden:
      return absl::PermissionDeniedError("the RTSP server refused access");
    case protocol::RtspErrorKind::kNotFound:
      return absl::NotFoundError("the RTSP server cannot find the stream");
    case protocol::RtspErrorKind::kServer:
      return absl::UnavailableError(
          absl::StrCat("the RTSP server failed with status ", status));
    case protocol::RtspErrorKind::kUnsupportedMedia:
      return absl::UnimplementedError(
          "the RTSP session has no track that Lux can play");
    case protocol::RtspErrorKind::kUnsupportedTransport:
      return absl::UnimplementedError(
          "the RTSP server does not offer RTP over TCP");
    case protocol::RtspErrorKind::kTimeout:
      return absl::DeadlineExceededError(
          "the RTSP server did not answer in time");
    case protocol::RtspErrorKind::kProtocol:
      if (status != 0) {
        return absl::UnavailableError(absl::StrCat(
            "the RTSP server refused the request with status ", status));
      }
      return absl::DataLossError("the RTSP server sent invalid data");
    case protocol::RtspErrorKind::kNone:
      break;
  }
  return absl::UnknownError("the RTSP session failed");
}

RtspElementaryStreamProvider::RtspElementaryStreamProvider(
    RtspProviderOptions options)
    : options_(std::move(options)) {
  options_.connect_timeout_ms =
      std::clamp(options_.connect_timeout_ms, kMinRtspConnectTimeoutMs,
                 kMaxRtspConnectTimeoutMs);
  options_.jitter_buffer_ms =
      std::clamp<int64_t>(options_.jitter_buffer_ms, 0, kMaxRtspJitterBufferMs);
}

absl::StatusOr<RtspProviderOptions> ApplyRtspOptions(
    RtspProviderOptions defaults, const std::vector<ProtocolOption>& options) {
  for (const ProtocolOption& option : options) {
    if (option.key == "network.rtsp.transport") {
      if (option.value == "udp") {
        return absl::UnimplementedError(
            "network.rtsp.transport udp is not supported on this platform; "
            "use tcp or auto");
      }
      if (option.value != "tcp" && option.value != "auto") {
        return absl::InvalidArgumentError(
            "network.rtsp.transport must be auto, udp or tcp");
      }
    } else if (option.key == "network.protocol.jitter_buffer_ms") {
      int64_t parsed = 0;
      if (!absl::SimpleAtoi(option.value, &parsed) || parsed < 0 ||
          parsed > kMaxRtspJitterBufferMs) {
        return absl::InvalidArgumentError(
            absl::StrCat("the RTSP jitter buffer must be between 0 and ",
                         kMaxRtspJitterBufferMs, " ms"));
      }
      defaults.jitter_buffer_ms = parsed;
    }
  }
  return defaults;
}

std::vector<std::string> RtspElementaryStreamProvider::Schemes() const {
  return {"rtsp"};
}

absl::StatusOr<std::unique_ptr<ElementaryStream>>
RtspElementaryStreamProvider::Open(
    ElementaryStreamRequest request,
    std::shared_ptr<ElementaryStreamCallbacks> callbacks) {
  if (callbacks == nullptr) {
    return absl::InvalidArgumentError("callbacks are required");
  }
  absl::StatusOr<RtspUrl> url = ParseRtspUrl(request.url);
  if (!url.ok()) {
    return url.status();
  }
  if (request.credential.has_value()) {
    url->credential = std::move(request.credential);
  }
  absl::StatusOr<RtspProviderOptions> options =
      ApplyRtspOptions(options_, request.options);
  if (!options.ok()) {
    return options.status();
  }
  std::array<int, 2> pipe_fds{-1, -1};
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, pipe_fds.data()) != 0) {
    return absl::UnavailableError("cannot create the wake-up channel");
  }
  FileDescriptor wake_read(pipe_fds[0]);
  FileDescriptor wake_write(pipe_fds[1]);
  return std::make_unique<RtspStream>(
      *std::move(url), *std::move(options), std::move(wake_read),
      std::move(wake_write), std::move(callbacks));
}

}
