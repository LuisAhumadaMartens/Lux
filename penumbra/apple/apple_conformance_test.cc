#include <CoreFoundation/CFBase.h>
#include <CoreMedia/CMSampleBuffer.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "loopback_http_server.h"
#include "penumbra/apple/apple_port.h"
#include "penumbra/apple/capability_provider.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra_conformance/conformance.h"
#include "penumbra_conformance/port_harness.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

constexpr uint32_t kVideoTrackId = 1;
constexpr uint32_t kAudioTrackId = 2;
constexpr size_t kVideoPrerollSamples = 3;
constexpr size_t kAudioPrerollSamples = 12;

struct Clip {
  StreamInfo info;
  std::vector<EncodedSample> samples;
};

Clip LoadClip(const std::string& name, StreamType type, uint32_t track_id) {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name,
                     std::ios::binary);
  EXPECT_TRUE(file.is_open()) << name;
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  Clip clip;
  for (const StreamInfo& stream : output.streams) {
    if (stream.type() == type) {
      clip.info = stream;
      clip.info.track_id = track_id;
      clip.samples = output.SamplesOf(stream.track_id);
      break;
    }
  }
  EXPECT_FALSE(clip.samples.empty()) << name;
  for (EncodedSample& sample : clip.samples) {
    sample.track_id = track_id;
  }
  return clip;
}

MediaTime EndOf(const EncodedSample& sample) {
  const MediaTime start = ToMediaTime(sample.pts, Rounding::kNearest)
                              .value_or(MediaTime::Unknown());
  return start + ToTimeDelta(sample.duration, Rounding::kNearest)
                     .value_or(TimeDelta::Zero());
}

MediaTime LastEnd(const Clip& clip) {
  MediaTime last = MediaTime::Zero();
  for (const EncodedSample& sample : clip.samples) {
    last = std::max(last, EndOf(sample));
  }
  return last;
}

class HoldingRunner final : public ControlTaskRunner {
 public:
  explicit HoldingRunner(std::shared_ptr<ControlTaskRunner> inner)
      : inner_(std::move(inner)) {}

  absl::Status PostTask(Task task, absl::Duration delay) override {
    if (delay <= absl::ZeroDuration()) {
      return inner_->PostTask(std::move(task), delay);
    }
    const std::scoped_lock lock(mutex_);
    held_.push_back(std::move(task));
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return inner_->RunsTasksInCurrentSequence();
  }

  absl::Status ReleaseDelayed() {
    std::vector<Task> due;
    {
      const std::scoped_lock lock(mutex_);
      due.swap(held_);
    }
    for (Task& task : due) {
      const absl::Status status =
          inner_->PostTask(std::move(task), absl::ZeroDuration());
      if (!status.ok()) {
        return status;
      }
    }
    return absl::OkStatus();
  }

 private:
  std::shared_ptr<ControlTaskRunner> inner_;
  std::mutex mutex_;
  std::vector<Task> held_;
};

class DiscardingVideo final : public SampleBufferVideoRenderer {
 public:
  void Enqueue(CMSampleBufferRef buffer) override { static_cast<void>(buffer); }
  [[nodiscard]] bool ReadyForMoreMediaData() const override { return true; }
  [[nodiscard]] absl::Status Status() const override {
    return absl::OkStatus();
  }
  [[nodiscard]] bool RequiresFlushToResumeDecoding() const override {
    return false;
  }
  [[nodiscard]] bool CanResumeDecoding() const override { return true; }
  void Flush() override {}
};

class DiscardingAudio final : public SampleBufferAudioRenderer {
 public:
  absl::Status Enqueue(CMSampleBufferRef buffer) override {
    static_cast<void>(buffer);
    return absl::OkStatus();
  }
  [[nodiscard]] bool ReadyForMoreMediaData() const override { return true; }
  [[nodiscard]] absl::Status Status() const override {
    return absl::OkStatus();
  }
  void Flush() override {}
  void SetVolume(double volume) override { static_cast<void>(volume); }
  void SetMuted(bool muted) override { static_cast<void>(muted); }
};

class SteppedSession final : public SampleBufferSession {
 public:
  SteppedSession(bool has_video, bool has_audio)
      : has_video_(has_video), has_audio_(has_audio) {}

  SampleBufferVideoRenderer* Video() override {
    return has_video_ ? &video_ : nullptr;
  }
  SampleBufferAudioRenderer* Audio() override {
    return has_audio_ ? &audio_ : nullptr;
  }

  absl::Status Start(MediaTime at, double rate, bool preserve_pitch) override {
    static_cast<void>(preserve_pitch);
    running_ = true;
    now_ = at;
    rate_ = rate;
    return absl::OkStatus();
  }

  absl::Status SetRate(double rate, bool preserve_pitch) override {
    static_cast<void>(preserve_pitch);
    rate_ = rate;
    return absl::OkStatus();
  }

  void Hold(MediaTime at) override {
    running_ = false;
    now_ = at;
    rate_ = 0.0;
  }

  [[nodiscard]] MediaTime Now() const override { return now_; }

  void WakeWhenReady(StreamType type, std::function<void()> wake) override {
    static_cast<void>(type);
    static_cast<void>(wake);
  }

  void WakeAt(MediaTime time, std::function<void()> wake) override {
    end_time_ = time;
    end_wake_ = std::move(wake);
  }

  void CancelWakes() override { end_wake_ = nullptr; }

  void WatchDecodingResumption(std::function<void()> wake) override {
    static_cast<void>(wake);
  }

  [[nodiscard]] CFTypeRef DisplayLayer() const override { return nullptr; }

  void Advance(absl::Duration elapsed) {
    if (running_) {
      const double micros =
          static_cast<double>(absl::ToInt64Microseconds(elapsed)) * rate_;
      now_ = now_ + TimeDelta::FromMicroseconds(static_cast<int64_t>(micros));
    }
    if (end_wake_ && end_time_.is_finite() && now_ >= end_time_) {
      const std::function<void()> wake = std::move(end_wake_);
      end_wake_ = nullptr;
      wake();
    }
  }

 private:
  bool has_video_;
  bool has_audio_;
  DiscardingVideo video_;
  DiscardingAudio audio_;
  MediaTime now_ = MediaTime::Zero();
  double rate_ = 0.0;
  bool running_ = false;
  MediaTime end_time_ = MediaTime::Unknown();
  std::function<void()> end_wake_;
};

struct SessionRegistry {
  std::mutex mutex;
  SteppedSession* current = nullptr;
};

class RegisteredSession final : public SampleBufferSession {
 public:
  RegisteredSession(std::shared_ptr<SessionRegistry> registry, bool has_video,
                    bool has_audio)
      : registry_(std::move(registry)), session_(has_video, has_audio) {
    const std::scoped_lock lock(registry_->mutex);
    registry_->current = &session_;
  }

  RegisteredSession(const RegisteredSession&) = delete;
  RegisteredSession& operator=(const RegisteredSession&) = delete;

  ~RegisteredSession() override {
    const std::scoped_lock lock(registry_->mutex);
    if (registry_->current == &session_) {
      registry_->current = nullptr;
    }
  }

  SampleBufferVideoRenderer* Video() override { return session_.Video(); }
  SampleBufferAudioRenderer* Audio() override { return session_.Audio(); }
  absl::Status Start(MediaTime at, double rate, bool preserve_pitch) override {
    return session_.Start(at, rate, preserve_pitch);
  }
  absl::Status SetRate(double rate, bool preserve_pitch) override {
    return session_.SetRate(rate, preserve_pitch);
  }
  void Hold(MediaTime at) override { session_.Hold(at); }
  [[nodiscard]] MediaTime Now() const override { return session_.Now(); }
  void WakeWhenReady(StreamType type, std::function<void()> wake) override {
    session_.WakeWhenReady(type, std::move(wake));
  }
  void WakeAt(MediaTime time, std::function<void()> wake) override {
    session_.WakeAt(time, std::move(wake));
  }
  void CancelWakes() override { session_.CancelWakes(); }
  void WatchDecodingResumption(std::function<void()> wake) override {
    session_.WatchDecodingResumption(std::move(wake));
  }
  [[nodiscard]] CFTypeRef DisplayLayer() const override {
    return session_.DisplayLayer();
  }

 private:
  std::shared_ptr<SessionRegistry> registry_;
  SteppedSession session_;
};

std::string Response(int status, std::string_view headers,
                     std::string_view body) {
  return absl::StrCat("HTTP/1.1 ", status, " Fixture\r\n",
                      "Content-Type: video/mp4\r\n", headers,
                      "Content-Length: ", body.size(),
                      "\r\nConnection: close\r\n\r\n", body);
}

std::string RangeResponse(std::string_view content, std::string_view head) {
  const std::string lowered = absl::AsciiStrToLower(head);
  const size_t range = lowered.find("\r\nrange: bytes=");
  if (range == std::string::npos) {
    return Response(200, "Accept-Ranges: bytes\r\n", content);
  }
  std::string_view spec = std::string_view(lowered).substr(range + 15);
  spec = spec.substr(0, spec.find("\r\n"));
  const size_t dash = spec.find('-');
  size_t first = 0;
  size_t last = content.size() - 1;
  if (dash == std::string_view::npos ||
      !absl::SimpleAtoi(spec.substr(0, dash), &first) ||
      (dash + 1 < spec.size() &&
       !absl::SimpleAtoi(spec.substr(dash + 1), &last)) ||
      first >= content.size() || last < first) {
    return Response(
        416, absl::StrCat("Content-Range: bytes */", content.size(), "\r\n"),
        "");
  }
  last = std::min(last, content.size() - 1);
  return Response(206,
                  absl::StrCat("Accept-Ranges: bytes\r\nContent-Range: bytes ",
                               first, "-", last, "/", content.size(), "\r\n"),
                  content.substr(first, last - first + 1));
}

constexpr int32_t kPictureSide = 16;

DecodedVideoFrame PictureFor(const EncodedSample& sample) {
  constexpr size_t kLuma = size_t{kPictureSide} * kPictureSide;
  static const auto pixels =
      std::make_shared<const std::vector<uint8_t>>(kLuma + (kLuma / 2), 128);
  const std::span<const uint8_t> bytes(*pixels);
  DecodedVideoFrame frame;
  frame.presentation_time = ToMediaTime(sample.pts, Rounding::kNearest)
                                .value_or(MediaTime::Unknown());
  frame.duration = ToTimeDelta(sample.duration, Rounding::kNearest)
                       .value_or(TimeDelta::Unknown());
  frame.width = kPictureSide;
  frame.height = kPictureSide;
  frame.format = PixelFormat::kI420;
  frame.planes = {
      {{.data = bytes.data(), .stride = kPictureSide},
       {.data = bytes.subspan(kLuma).data(), .stride = kPictureSide / 2},
       {.data = bytes.subspan(kLuma + (kLuma / 4)).data(),
        .stride = kPictureSide / 2}}};
  frame.storage = pixels;
  return frame;
}

class EchoDecoder final : public Decoder {
 public:
  EchoDecoder(uint32_t track_id, SeekTicket ticket,
              std::shared_ptr<DecoderCallbacks> callbacks)
      : track_id_(track_id), ticket_(ticket), callbacks_(std::move(callbacks)) {
    Ask();
  }

  absl::Status WriteSamples(SeekTicket ticket,
                            std::span<const EncodedSample> samples) override {
    for (const EncodedSample& sample : samples) {
      static_cast<void>(callbacks_->OnDecoded(
          {.ticket = ticket, .detail = PictureFor(sample)}));
    }
    Ask();
    return absl::OkStatus();
  }
  absl::Status EndOfStream(SeekTicket ticket) override {
    return callbacks_->OnDecoded(
        {.ticket = ticket,
         .detail = StateChanged{.state = PlayerState::kEndOfStream,
                                .track_id = track_id_}});
  }
  absl::Status Flush(SeekTicket ticket) override {
    ticket_ = ticket;
    Ask();
    return absl::OkStatus();
  }
  absl::Status Stop() override { return absl::OkStatus(); }

 private:
  void Ask() {
    static_cast<void>(callbacks_->OnDecoded(
        {.ticket = ticket_,
         .detail = NeedsData{.track_id = track_id_, .max_samples = 8}}));
  }

  uint32_t track_id_;
  SeekTicket ticket_;
  std::shared_ptr<DecoderCallbacks> callbacks_;
};

class NoSystemVideoProbe final : public PlatformProbe {
 public:
  [[nodiscard]] bool IsHardwareDecodeSupported(CodecId codec) const override {
    static_cast<void>(codec);
    return false;
  }
  [[nodiscard]] DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override {
    return stream.type() == StreamType::kVideo ? DecodeSessionKind::kNone
                                               : DecodeSessionKind::kUnknown;
  }
  [[nodiscard]] int32_t MaximumOutputChannels() const override { return 2; }
  [[nodiscard]] bool EligibleForHdrPlayback() const override { return false; }
};

class AppleHarness final : public conformance::PortHarness {
 public:
  AppleHarness(std::shared_ptr<HoldingRunner> runner,
               std::shared_ptr<SessionRegistry> registry,
               std::unique_ptr<Port> port)
      : runner_(std::move(runner)),
        registry_(std::move(registry)),
        port_(std::move(port)) {}

  Port& UnderTest() override { return *port_; }

  absl::Status InjectError(Player& player, const PortError& error) override {
    return InjectApplePlayerErrorForTesting(player, error);
  }

  absl::StatusOr<std::string> ServeHttp(
      const conformance::HttpFixture& fixture) override {
    std::string body;
    for (const std::string& chunk : fixture.chunks) {
      body += chunk;
    }
    absl::StatusOr<std::string> url =
        Serve("/fixture", [response = Response(fixture.status, "", body)](
                              std::string_view) { return response; });
    if (url.ok() && fixture.unreachable) {
      servers_.back()->Stop();
    }
    return url;
  }

  absl::StatusOr<conformance::ByteStreamFixture> LoadByteStreamFixture()
      override {
    const std::string body = "conformance byte stream";
    absl::StatusOr<std::string> url = Serve(
        "/stream", [response = Response(200, "Accept-Ranges: none\r\n", body)](
                       std::string_view) { return response; });
    if (!url.ok()) {
      return url.status();
    }
    return conformance::ByteStreamFixture{.url = *std::move(url),
                                          .bytes = {body.begin(), body.end()},
                                          .seekable = false};
  }

  absl::StatusOr<conformance::ByteStreamFixture>
  LoadByteStreamHttpRangeFixture() override {
    const std::string content = "0123456789abcdefghijklmnopqrstuvwxyz";
    absl::StatusOr<std::string> url = Serve(
        "/range", [content = std::string(content)](std::string_view head) {
          return RangeResponse(content, head);
        });
    if (!url.ok()) {
      return url.status();
    }
    return conformance::ByteStreamFixture{
        .url = *std::move(url),
        .bytes = {content.begin(), content.end()},
        .seekable = true};
  }

  absl::StatusOr<std::string> LoadByteStreamErrorFixture() override {
    conformance::HttpFixture response;
    response.status = 404;
    response.chunks = {"not found"};
    return ServeHttp(response);
  }

  void AdaptPlayerConfig(PlayerConfig& config) override {
    for (StreamConfig& stream : config.streams) {
      const Clip& source =
          stream.info.type() == StreamType::kVideo ? video_clip_ : audio_clip_;
      stream.info.codec_config = source.info.codec_config;
      stream.info.nal_unit_framing = source.info.nal_unit_framing;
      stream.info.nal_length_size = source.info.nal_length_size;
      stream.info.aac_framing = source.info.aac_framing;
      if (stream.info.type() == StreamType::kVideo) {
        stream.output_mode = OutputMode::kPunchOut;
      }
    }
  }

  absl::Status AdvancePlayback([[maybe_unused]] Player& player,
                               absl::Duration elapsed) override {
    {
      const std::scoped_lock lock(registry_->mutex);
      if (registry_->current != nullptr) {
        registry_->current->Advance(elapsed);
      }
    }
    return runner_->ReleaseDelayed();
  }

  absl::StatusOr<conformance::PresentationFixture> LoadPresentationFixture()
      override {
    const Clip video =
        LoadClip("h264_high_bframes.mp4", StreamType::kVideo, kVideoTrackId);
    const Clip audio =
        LoadClip("aac_lc.m4a", StreamType::kAudio, kAudioTrackId);
    conformance::PresentationFixture fixture;
    fixture.video = {.info = video.info,
                     .encryption_scheme = std::nullopt,
                     .output_mode = OutputMode::kPunchOut};
    fixture.audio = {.info = audio.info,
                     .encryption_scheme = std::nullopt,
                     .output_mode = OutputMode::kPunchOut};
    fixture.video_samples = video.samples;
    fixture.audio_samples = audio.samples;
    fixture.video_preroll_samples = kVideoPrerollSamples;
    fixture.audio_preroll_samples = kAudioPrerollSamples;
    for (size_t i = 0; i < video.samples.size(); ++i) {
      if (video.samples[i].key_frame) {
        fixture.video_access_points.push_back(i);
      }
    }
    fixture.video_end = LastEnd(video);
    fixture.audio_end = LastEnd(audio);
    fixture.steppable_clock = true;
    return fixture;
  }

 private:
  absl::StatusOr<std::string> Serve(std::string_view path,
                                    test::LoopbackHttpServer::Handler handler) {
    absl::StatusOr<std::unique_ptr<test::LoopbackHttpServer>> server =
        test::LoopbackHttpServer::Start(std::move(handler));
    if (!server.ok()) {
      return server.status();
    }
    std::string url = (*server)->Url(path);
    servers_.push_back(*std::move(server));
    return url;
  }

  std::shared_ptr<HoldingRunner> runner_;
  std::shared_ptr<SessionRegistry> registry_;
  std::vector<std::unique_ptr<test::LoopbackHttpServer>> servers_;
  std::unique_ptr<Port> port_;
  Clip video_clip_ =
      LoadClip("h264_high_bframes.mp4", StreamType::kVideo, kVideoTrackId);
  Clip audio_clip_ = LoadClip("aac_lc.m4a", StreamType::kAudio, kAudioTrackId);
};

std::unique_ptr<conformance::PortHarness> CreateHarnessFor(
    const std::shared_ptr<ControlTaskRunner>& control, bool software_video) {
  auto runner = std::make_shared<HoldingRunner>(control);
  auto registry = std::make_shared<SessionRegistry>();
  ApplePortOptions options;
  options.player_options.enqueue_ahead = TimeDelta::FromSeconds(5);
  if (software_video) {
    options.probe = std::make_shared<NoSystemVideoProbe>();
    options.software_video = {
        .codecs = {CodecId::kH264},
        .factory = [](const StreamConfig& config, SeekTicket ticket,
                      std::shared_ptr<DecoderCallbacks> callbacks)
            -> absl::StatusOr<std::unique_ptr<Decoder>> {
          return std::unique_ptr<Decoder>(std::make_unique<EchoDecoder>(
              config.info.track_id, ticket, std::move(callbacks)));
        }};
  }
  options.session_factory = [registry](bool has_video, bool has_audio)
      -> absl::StatusOr<std::unique_ptr<SampleBufferSession>> {
    return std::make_unique<RegisteredSession>(registry, has_video, has_audio);
  };
  auto port = CreateApplePort(std::move(options));
  if (!port.ok()) {
    ADD_FAILURE() << port.status();
    return nullptr;
  }
  const absl::Status bound = (*port)->SetControlTaskRunner(runner);
  if (!bound.ok()) {
    ADD_FAILURE() << bound;
    return nullptr;
  }
  return std::make_unique<AppleHarness>(std::move(runner), std::move(registry),
                                        *std::move(port));
}

std::unique_ptr<conformance::PortHarness> CreateHarness(
    const std::shared_ptr<ControlTaskRunner>& control) {
  return CreateHarnessFor(control, false);
}

std::unique_ptr<conformance::PortHarness> CreateSoftwareVideoHarness(
    const std::shared_ptr<ControlTaskRunner>& control) {
  return CreateHarnessFor(control, true);
}

const std::vector<conformance::PortCase>& Cases() {
  using conformance::Capability;
  static const std::set<Capability> capabilities = {
      Capability::kAsyncGrants,
      Capability::kPunchOutOutput,
      Capability::kPresentationFixture,
      Capability::kErrorInjection,
      Capability::kHttpFixture,
      Capability::kByteStreamFixture,
      Capability::kByteStreamErrorFixture,
      Capability::kByteStreamHttpRangeFixture};
  static const std::vector<conformance::PortCase> cases = {
      {.name = "AppleSampleBuffer",
       .factory = CreateHarness,
       .capabilities = capabilities,
       .capability_query_budget = absl::Milliseconds(1)},
      {.name = "AppleSoftwareVideo",
       .factory = CreateSoftwareVideoHarness,
       .capabilities = capabilities,
       .capability_query_budget = absl::Milliseconds(1)}};
  return cases;
}

}
}

namespace penumbra::conformance {

#define LUX_APPLE_INSTANTIATE_SUITE(suite, ...)                  \
  LUX_PORT_CONFORMANCE_INSTANTIATE_ONE(suite, AppleSampleBuffer, \
                                       penumbra::apple::Cases());

LUX_APPLE_INSTANTIATE_SUITE(LifecycleConformance)
LUX_APPLE_INSTANTIATE_SUITE(FlowControlConformance)
LUX_APPLE_INSTANTIATE_SUITE(SeekTicketConformance)
LUX_APPLE_INSTANTIATE_SUITE(ClockConformance)
LUX_APPLE_INSTANTIATE_SUITE(CallbackThreadingConformance)
LUX_APPLE_INSTANTIATE_SUITE(ErrorReportingConformance)
LUX_APPLE_INSTANTIATE_SUITE(CapabilityConformance)
LUX_APPLE_INSTANTIATE_SUITE(OutputConformance)
LUX_APPLE_INSTANTIATE_SUITE(ComponentConformance)
LUX_APPLE_INSTANTIATE_SUITE(TransportConformance)
LUX_APPLE_INSTANTIATE_SUITE(StreamProviderConformance)
LUX_APPLE_INSTANTIATE_SUITE(FallbackDemuxerConformance)
LUX_APPLE_INSTANTIATE_SUITE(PresentationConformance)
LUX_APPLE_INSTANTIATE_SUITE(TruncationConformance)
LUX_APPLE_INSTANTIATE_SUITE(EvidenceConformance)

#undef LUX_APPLE_INSTANTIATE_SUITE

GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(UrlPlayerConformance);

}
