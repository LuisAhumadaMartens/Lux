#include "penumbra/apple/apple_port.h"

#include <CoreFoundation/CFBase.h>
#include <dispatch/dispatch.h>
#include <os/log.h>
#include <sys/sysctl.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/apple/audio_session_attachment.h"
#include "penumbra/apple/audio_session_controller.h"
#include "penumbra/apple/avplayer_url_player.h"
#include "penumbra/apple/capability_provider.h"
#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/notification_observer.h"
#include "penumbra/apple/sample_buffer_player.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/apple/system_platform_probe.h"
#include "penumbra/apple/url_session_http_transport.h"
#include "penumbra/apple/video_output.h"
#include "penumbra/http_stream/http_byte_stream_provider.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra::apple {
namespace {

const char kControlQueueKey = 0;

class DispatchTaskRunner final : public ControlTaskRunner {
 public:
  DispatchTaskRunner()
      : queue_(dispatch_queue_create("lux.penumbra.apple.control",
                                     DISPATCH_QUEUE_SERIAL)) {
    dispatch_queue_set_specific(queue_, &kControlQueueKey, this, nullptr);
  }

  DispatchTaskRunner(const DispatchTaskRunner&) = delete;
  DispatchTaskRunner& operator=(const DispatchTaskRunner&) = delete;

  ~DispatchTaskRunner() override { dispatch_release(queue_); }

  absl::Status PostTask(Task task, absl::Duration delay) override {
    if (task == nullptr) {
      return absl::InvalidArgumentError("a task is required");
    }
    auto pending = std::make_unique<Pending>(Pending{std::move(task)});
    if (delay <= absl::ZeroDuration()) {
      dispatch_async_f(queue_, pending.release(), &DispatchTaskRunner::Run);
    } else {
      const int64_t nanoseconds = absl::ToInt64Nanoseconds(delay);
      dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, nanoseconds), queue_,
                       pending.release(), &DispatchTaskRunner::Run);
    }
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return dispatch_get_specific(&kControlQueueKey) == this;
  }

 private:
  struct Pending {
    Task task;
  };

  static void Run(void* context) {
    const std::unique_ptr<Pending> pending(static_cast<Pending*>(context));
    std::move(pending->task)();
  }

  dispatch_queue_t queue_;
};

class OsLogSink {
 public:
  static void Write(LogLevel level, std::string_view message) {
    const std::string text(message);
    os_log_type_t type = OS_LOG_TYPE_DEFAULT;
    switch (level) {
      case LogLevel::kVerbose:
      case LogLevel::kDebug:
        type = OS_LOG_TYPE_DEBUG;
        break;
      case LogLevel::kInfo:
        type = OS_LOG_TYPE_INFO;
        break;
      case LogLevel::kWarning:
        type = OS_LOG_TYPE_DEFAULT;
        break;
      case LogLevel::kError:
        type = OS_LOG_TYPE_ERROR;
        break;
    }
    os_log_with_type(OS_LOG_DEFAULT, type, "%{public}s", text.c_str());
  }
};

std::optional<uint64_t> ReadPhysicalMemory() {
  uint64_t bytes = 0;
  size_t size = sizeof(bytes);
  if (sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) != 0 ||
      bytes == 0) {
    return std::nullopt;
  }
  return bytes;
}

class LayerHandle {
 public:
  explicit LayerHandle(CFTypeRef layer)
      : layer_(layer != nullptr ? CFRetain(layer) : nullptr) {}
  LayerHandle(const LayerHandle&) = delete;
  LayerHandle& operator=(const LayerHandle&) = delete;
  ~LayerHandle() {
    if (layer_ != nullptr) {
      CFRelease(layer_);
    }
  }

  [[nodiscard]] CFTypeRef Get() const { return layer_; }

 private:
  CFTypeRef layer_;
};

struct PlayerLease {
  std::optional<uint32_t> video_track_id;
  HardwarePreference hardware_preference = HardwarePreference::kAuto;
  VideoDecodePath video_path = VideoDecodePath::kSystem;
  CodecId video_codec = CodecId::kUnknown;
};

bool CanKeepVideoPath(const AppleCapabilityProvider& capabilities,
                      const PlayerLease& selection, const StreamInfo& next) {
  const VideoDecodePath next_path =
      capabilities.SelectVideoPath(next, selection.hardware_preference);
  return next_path != VideoDecodePath::kNone &&
         selection.video_path == next_path &&
         (next_path == VideoDecodePath::kSystem ||
          selection.video_codec == next.codec);
}

class LeasedPlayer final : public Player {
 public:
  LeasedPlayer(std::unique_ptr<Player> player,
               std::shared_ptr<const PlayerLease> lease, CFTypeRef layer)
      : player_(std::move(player)), lease_(std::move(lease)), layer_(layer) {}

  LeasedPlayer(const LeasedPlayer&) = delete;
  LeasedPlayer& operator=(const LeasedPlayer&) = delete;

  ~LeasedPlayer() override {
    static_cast<void>(player_->Stop());
    player_.reset();
  }

  [[nodiscard]] CFTypeRef DisplayLayer() const { return layer_.Get(); }
  [[nodiscard]] Player& Wrapped() { return *player_; }

  absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                            std::span<const EncodedSample> samples) override {
    return player_->WriteSamples(ticket, track_id, samples);
  }
  absl::Status WriteFragment(SeekTicket ticket, uint32_t requested_track,
                             const MediaFragment& fragment) override {
    return player_->WriteFragment(ticket, requested_track, fragment);
  }
  absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) override {
    return player_->EndOfStream(ticket, track_id);
  }
  absl::Status Flush(SeekTicket ticket) override {
    return player_->Flush(ticket);
  }
  absl::Status TruncateTrack(SeekTicket ticket, uint32_t track_id,
                             MediaTime from) override {
    return player_->TruncateTrack(ticket, track_id, from);
  }
  absl::Status SetTimeline(const Timeline& timeline) override {
    return player_->SetTimeline(timeline);
  }
  absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) override {
    return player_->SetBounds(track_id, bounds);
  }
  [[nodiscard]] absl::StatusOr<std::optional<DecodedVideoFrame>>
  GetCurrentFrame(uint32_t track_id) const override {
    return player_->GetCurrentFrame(track_id);
  }
  absl::Status Seek(SeekTicket ticket, MediaTime position) override {
    return player_->Seek(ticket, position);
  }
  absl::Status SetDisplaySettings(const DisplaySettings& display) override {
    return player_->SetDisplaySettings(display);
  }
  absl::Status SetAudioSessionSettings(
      const AudioSessionSettings& settings) override {
    return player_->SetAudioSessionSettings(settings);
  }
  absl::Status SetPlaybackRate(double rate) override {
    return player_->SetPlaybackRate(rate);
  }
  absl::Status SetPreservesPitch(bool preserves_pitch) override {
    return player_->SetPreservesPitch(preserves_pitch);
  }
  absl::Status SetVolume(double volume) override {
    return player_->SetVolume(volume);
  }
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override {
    return player_->GetSnapshot();
  }
  absl::Status Stop() override { return player_->Stop(); }

 private:
  std::unique_ptr<Player> player_;
  std::shared_ptr<const PlayerLease> lease_;
  LayerHandle layer_;
};

class ApplePort final : public Port {
 public:
  explicit ApplePort(ApplePortOptions options,
                     std::shared_ptr<HttpTransport> transport)
      : options_(std::move(options)),
        transport_(std::move(transport)),
        capabilities_(std::make_shared<AppleCapabilityProvider>(
            options_.probe, options_.software_video.factory
                                ? options_.software_video.codecs
                                : std::vector<CodecId>{})),
        http_provider_(std::make_shared<HttpByteStreamProvider>(transport_,
                                                                options_.http)),
        caption_preferences_(options_.caption_display),
        output_change_observer_(options_.output_change_observer_factory(
            [capabilities = std::weak_ptr(capabilities_)] {
              if (const auto live = capabilities.lock()) {
                live->Invalidate();
              }
            })) {}

  absl::StatusOr<PortLimits> GetLimits() const override {
    const PortCallScope scope;
    return PortLimits{.api_version = kApiVersion,
                      .max_players = 1,
                      .truncation_guard = std::nullopt,
                      .may_refuse_start = false,
                      .playback_rates = {}};
  }

  absl::StatusOr<std::unique_ptr<Player>> CreatePlayer(
      PlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    const PortCallScope scope;
    if (!lease_.expired()) {
      return absl::ResourceExhaustedError("the Apple port has one player");
    }
    if (control_runner_ == nullptr) {
      return absl::FailedPreconditionError(
          "set a control task runner before creating a player");
    }
    bool has_audio = false;
    PlayerLease selection{.video_track_id = std::nullopt,
                          .hardware_preference = config.decoder.prefer_hardware,
                          .video_path = VideoDecodePath::kSystem,
                          .video_codec = CodecId::kUnknown};
    for (const StreamConfig& stream : config.streams) {
      has_audio = has_audio || stream.info.type() == StreamType::kAudio;
      if (stream.info.type() == StreamType::kVideo) {
        selection.video_track_id = stream.info.track_id;
        selection.video_codec = stream.info.codec;
        if (capabilities_->SelectVideoPath(stream.info,
                                           selection.hardware_preference) ==
            VideoDecodePath::kSoftware) {
          selection.video_path = VideoDecodePath::kSoftware;
        }
      }
    }
    auto session = options_.session_factory(
        selection.video_track_id.has_value(), has_audio);
    if (!session.ok()) {
      return session.status();
    }
    const LayerHandle probe((*session)->DisplayLayer());
    video_output_.Show(probe.Get());
    SampleBufferPlayerDependencies dependencies{
        .session = *std::move(session),
        .control = control_runner_,
        .options = options_.player_options,
        .audio_session = LoggedAudioSessionFactory(),
        .software_video_decoder =
            selection.video_path == VideoDecodePath::kSoftware
                ? options_.software_video.factory
                : SoftwareVideoDecoderFactory{},
        .accepts_video_configuration = {}};
    if (selection.video_track_id.has_value() &&
        options_.software_video.factory &&
        !options_.software_video.codecs.empty()) {
      dependencies.accepts_video_configuration =
          [capabilities = capabilities_, selection](const StreamInfo& next) {
            return CanKeepVideoPath(*capabilities, selection, next);
          };
    }
    auto player = CreateSampleBufferPlayer(config, std::move(callbacks),
                                           std::move(dependencies));
    if (!player.ok()) {
      return player.status();
    }
    auto lease = std::make_shared<const PlayerLease>(selection);
    lease_ = lease;
    return std::unique_ptr<Player>(std::make_unique<LeasedPlayer>(
        *std::move(player), std::move(lease), probe.Get()));
  }

  absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override {
    const PortCallScope scope;
    auto answer = capabilities_->QueryDecoding(request);
    if (answer.ok() && answer->supported &&
        request.stream.type() == StreamType::kVideo) {
      answer->output_modes = OutputModes{.texture = false, .punch_out = true};
      answer->preferred_output_mode = OutputMode::kPunchOut;
    }
    return answer;
  }

  absl::StatusOr<bool> CanChangeType(const StreamConfig& from,
                                     const StreamConfig& to) const override {
    const PortCallScope scope;
    if (from.info.type() != StreamType::kVideo ||
        from.output_mode != OutputMode::kPunchOut) {
      return capabilities_->CanChangeType(from, to);
    }
    if (to.output_mode != OutputMode::kPunchOut ||
        from.info.track_id != to.info.track_id ||
        from.encryption_scheme.has_value() ||
        to.encryption_scheme.has_value() || to.info.codec_config.empty() ||
        !SampleBufferPlayerChangesInPlace(from.info, to.info)) {
      return false;
    }
    CapabilityRequest request;
    request.stream = to.info;
    absl::StatusOr<DecodingCapability> capability =
        capabilities_->QueryDecoding(request);
    if (!capability.ok()) {
      return capability.status();
    }
    if (!capability->supported) {
      return false;
    }
    if (!options_.software_video.factory ||
        options_.software_video.codecs.empty()) {
      return true;
    }
    const auto lease = lease_.lock();
    const PlayerLease selection =
        lease && lease->video_track_id == from.info.track_id
            ? *lease
            : PlayerLease{.video_track_id = from.info.track_id,
                          .hardware_preference = HardwarePreference::kAuto,
                          .video_path = capabilities_->SelectVideoPath(
                              from.info, HardwarePreference::kAuto),
                          .video_codec = from.info.codec};
    if (selection.video_path == VideoDecodePath::kSoftware &&
        !SampleBufferPlayerKeepsPictureShape(from.info, to.info)) {
      return false;
    }
    return CanKeepVideoPath(*capabilities_, selection, to.info);
  }

  absl::StatusOr<std::vector<DecoderCandidate>> GetDecoderCandidates(
      StreamType type) const override {
    static_cast<void>(type);
    return std::vector<DecoderCandidate>{};
  }

  absl::StatusOr<std::unique_ptr<Decoder>> CreateDecoder(
      const DecoderCandidate& candidate, StreamConfig config, SeekTicket ticket,
      std::shared_ptr<DecoderCallbacks> callbacks) override {
    static_cast<void>(candidate);
    static_cast<void>(config);
    static_cast<void>(ticket);
    static_cast<void>(callbacks);
    return absl::UnimplementedError(
        "the Apple port decodes in the system sample-buffer renderers");
  }

  absl::StatusOr<std::unique_ptr<VideoSink>> CreateVideoSink(
      OutputMode mode) override {
    static_cast<void>(mode);
    return absl::UnimplementedError(
        "the display layer is the video output of the Apple port");
  }

  absl::StatusOr<std::unique_ptr<AudioSink>> CreateAudioSink() override {
    return absl::UnimplementedError(
        "the audio renderer is the audio output of the Apple port");
  }

  absl::StatusOr<std::shared_ptr<ControlTaskRunner>> CreateTaskRunner(
      TaskPriority priority, BlockingPolicy blocking) override {
    const PortCallScope scope;
    static_cast<void>(priority);
    static_cast<void>(blocking);
    if (control_runner_ == nullptr) {
      control_runner_ = std::make_shared<DispatchTaskRunner>();
    }
    return control_runner_;
  }

  absl::StatusOr<std::shared_ptr<HttpTransport>> GetHttpTransport() override {
    const PortCallScope scope;
    return transport_;
  }

  [[nodiscard]] std::vector<std::shared_ptr<ByteStreamProvider>>
  ByteStreamProviders() const override {
    const PortCallScope scope;
    return {http_provider_};
  }

  [[nodiscard]] std::vector<std::shared_ptr<ElementaryStreamProvider>>
  ElementaryStreamProviders() const override {
    return {};
  }

  absl::StatusOr<FallbackProbe> ProbeFallbackDemuxer(
      std::span<const uint8_t> window,
      std::string_view name_hint) const override {
    static_cast<void>(window);
    static_cast<void>(name_hint);
    return absl::UnimplementedError("the Apple port has no fallback demuxer");
  }

  absl::StatusOr<std::unique_ptr<FallbackDemuxer>> OpenFallbackDemuxer(
      FallbackDemuxerRequest request,
      std::shared_ptr<FallbackByteSource> source,
      std::shared_ptr<FallbackDemuxerCallbacks> callbacks) override {
    static_cast<void>(request);
    static_cast<void>(source);
    static_cast<void>(callbacks);
    return absl::UnimplementedError("the Apple port has no fallback demuxer");
  }

  absl::Status Log(LogLevel level, std::string_view redacted_message) override {
    const PortCallScope scope;
    if (options_.log) {
      options_.log(level, redacted_message);
    }
    return absl::OkStatus();
  }

  [[nodiscard]] absl::StatusOr<CaptionPreferences> GetCaptionPreferences()
      const override {
    return caption_preferences_.Get();
  }

  absl::Status SetCaptionPreferencesObserver(
      std::shared_ptr<CaptionPreferencesObserver> observer) override {
    caption_preferences_.SetObserver(std::move(observer));
    return absl::OkStatus();
  }

  [[nodiscard]] absl::StatusOr<UrlPlayerCapabilities> GetUrlPlayerCapabilities()
      const override {
    return options_.url_player_provider->GetUrlPlayerCapabilities();
  }

  absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    const PortCallScope scope;
    auto player = options_.url_player_provider->CreateUrlPlayer(
        std::move(config), std::move(callbacks));
    if (player.ok()) {
      if (const auto* system =
              dynamic_cast<const AvPlayerUrlPlayer*>(player->get())) {
        video_output_.Show(system->VideoLayer());
      }
    }
    return player;
  }

  absl::Status SetVideoOutput(void* native_window) override {
    const PortCallScope scope;
    return video_output_.SetHost(native_window);
  }

  [[nodiscard]] BufferBudgets GetBufferBudgets() const override {
    return options_.buffer_budgets;
  }

  absl::Status SetControlTaskRunner(
      const std::shared_ptr<ControlTaskRunner>& runner) override {
    if (runner == nullptr) {
      return absl::InvalidArgumentError("a control task runner is required");
    }
    control_runner_ = runner;
    return absl::OkStatus();
  }

  absl::Status SetMemoryPressureObserver(
      std::shared_ptr<MemoryPressureObserver> observer) override {
    memory_pressure_observer_ = std::move(observer);
    return absl::OkStatus();
  }

  [[nodiscard]] DeviceMemorySignals GetDeviceMemorySignals() const override {
    return DeviceMemorySignals{.low_ram_device = false,
                               .total_memory_bytes = ReadPhysicalMemory(),
                               .device_memory_gib = std::nullopt};
  }

 private:
  [[nodiscard]] AudioSessionFactory LoggedAudioSessionFactory() const {
    if (!options_.audio_session_factory) {
      return nullptr;
    }
    return [inner = options_.audio_session_factory, log = options_.log](
               const AudioSessionConfig& config, PlaybackControl& playback)
               -> absl::StatusOr<std::unique_ptr<AudioSessionAttachment>> {
      auto attached = inner(config, playback);
      if (!attached.ok() && log) {
        log(LogLevel::kWarning,
            absl::StrCat("the audio session was not attached: ",
                         attached.status().message()));
      }
      return attached;
    };
  }

  ApplePortOptions options_;
  std::shared_ptr<HttpTransport> transport_;
  std::shared_ptr<AppleCapabilityProvider> capabilities_;
  std::shared_ptr<HttpByteStreamProvider> http_provider_;
  std::shared_ptr<ControlTaskRunner> control_runner_;
  std::weak_ptr<const PlayerLease> lease_;
  AppleCaptionPreferences caption_preferences_;
  VideoOutput video_output_;
  std::shared_ptr<MemoryPressureObserver> memory_pressure_observer_;
  std::shared_ptr<void> output_change_observer_;
};

}

absl::StatusOr<std::unique_ptr<Port>> CreateApplePort(
    ApplePortOptions options) {
  if (!options.session_factory) {
    options.session_factory = &CreateSystemSampleBufferSession;
  }
  if (!options.audio_session_factory) {
    options.audio_session_factory = &CreateSystemAudioSession;
  }
  if (!options.probe) {
    options.probe = MakeSystemPlatformProbe();
  }
  if (!options.caption_display) {
    options.caption_display = MakeSystemCaptionDisplaySource();
  }
  if (!options.output_change_observer_factory) {
    options.output_change_observer_factory =
        [](std::function<void()> changed) -> std::shared_ptr<void> {
      return NotificationObserver::CreateForOutputChanges(std::move(changed));
    };
  }
  if (!options.url_player_provider) {
    options.url_player_provider = std::make_shared<AvPlayerUrlPlayerProvider>();
  }
  if (!options.log) {
    options.log = &OsLogSink::Write;
  }
  std::shared_ptr<HttpTransport> transport = options.transport;
  if (transport == nullptr) {
    auto created = UrlSessionHttpTransport::Create();
    if (!created.ok()) {
      return created.status();
    }
    transport = *std::move(created);
  }
  return std::unique_ptr<Port>(
      std::make_unique<ApplePort>(std::move(options), std::move(transport)));
}

CFTypeRef GetApplePlayerDisplayLayer(const Player& player) {
  const auto* leased = dynamic_cast<const LeasedPlayer*>(&player);
  return leased != nullptr ? leased->DisplayLayer() : nullptr;
}

absl::Status InjectApplePlayerErrorForTesting(Player& player, PortError error) {
  auto* const leased = dynamic_cast<LeasedPlayer*>(&player);
  if (leased == nullptr) {
    return absl::InvalidArgumentError("not a player of the Apple port");
  }
  return InjectSampleBufferPlayerErrorForTesting(leased->Wrapped(),
                                                 std::move(error));
}

}
