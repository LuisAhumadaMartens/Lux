#include "penumbra/android/android_port.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "penumbra/android/audio_decoder.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/audio_sink.h"
#include "penumbra/android/capability_provider.h"
#include "penumbra/android/caption_preference_provider.h"
#include "penumbra/android/media_codec_profiles.h"
#include "penumbra/android/pcm_audio_codec.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/android/thread_audio_pacer.h"
#include "penumbra/android/thread_codec_sequence.h"
#include "penumbra/android/video_decoder.h"
#include "penumbra/android/video_output.h"
#include "penumbra/android/video_sink.h"
#include "penumbra/file_stream/file_byte_stream_provider.h"
#include "penumbra/http_stream/http_byte_stream_provider.h"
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
#include "penumbra/reference_player/codec_string.h"
#include "penumbra/reference_player/player.h"
#include "penumbra/reference_player/portable_audio_converter.h"

namespace penumbra::android {
namespace {

constexpr std::array kVideoCodecs = {CodecId::kH264, CodecId::kHevc,
                                     CodecId::kVp8, CodecId::kVp9,
                                     CodecId::kAv1};
constexpr std::array kAudioCodecs = {
    CodecId::kAac, CodecId::kOpus, CodecId::kFlac, CodecId::kMp3,
    CodecId::kAc3, CodecId::kEac3, CodecId::kAlac, CodecId::kPcm};

std::span<const CodecId> ImplementedCodecs(StreamType type) {
  return type == StreamType::kVideo ? std::span<const CodecId>(kVideoCodecs)
                                    : std::span<const CodecId>(kAudioCodecs);
}

bool Implements(const StreamInfo& stream) {
  CodecId codec = stream.codec;
  if (codec == CodecId::kUnknown) {
    const std::optional<reference_player::ParsedCodec> parsed =
        reference_player::ParseCodecString(stream.codec_string);
    if (parsed.has_value()) {
      codec = parsed->codec;
    }
  }
  const std::span<const CodecId> codecs = ImplementedCodecs(stream.type());
  return std::ranges::find(codecs, codec) != codecs.end();
}

std::optional<CodecId> CodecOfMimeType(StreamType type,
                                       std::string_view mime_type) {
  for (const CodecId codec : ImplementedCodecs(type)) {
    const std::optional<std::string_view> mime = MimeTypeFor(codec);
    if (mime.has_value() && absl::EqualsIgnoreCase(*mime, mime_type)) {
      return codec;
    }
  }
  return std::nullopt;
}

void PunchOutVideo(std::vector<StreamConfig>& streams) {
  for (StreamConfig& stream : streams) {
    if (stream.info.type() == StreamType::kVideo) {
      stream.output_mode = OutputMode::kPunchOut;
    }
  }
}

class LeasedPlayer final : public Player {
 public:
  LeasedPlayer(std::unique_ptr<Player> player, std::shared_ptr<int> lease)
      : player_(std::move(player)), lease_(std::move(lease)) {}

  absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                            std::span<const EncodedSample> samples) override {
    return player_->WriteSamples(ticket, track_id, samples);
  }
  absl::Status WriteFragment(SeekTicket ticket, uint32_t requested_track,
                             const MediaFragment& fragment) override {
    return player_->WriteFragment(ticket, requested_track, fragment);
  }
  absl::Status TruncateTrack(SeekTicket ticket, uint32_t track_id,
                             MediaTime from) override {
    return player_->TruncateTrack(ticket, track_id, from);
  }
  absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) override {
    return player_->EndOfStream(ticket, track_id);
  }
  absl::Status Seek(SeekTicket ticket, MediaTime position) override {
    return player_->Seek(ticket, position);
  }
  absl::Status Flush(SeekTicket ticket) override {
    return player_->Flush(ticket);
  }
  absl::Status SetPlaybackRate(double rate) override {
    return player_->SetPlaybackRate(rate);
  }
  absl::Status SetPreservesPitch(bool preserves_pitch) override {
    return player_->SetPreservesPitch(preserves_pitch);
  }
  absl::Status SetTimeline(const Timeline& timeline) override {
    return player_->SetTimeline(timeline);
  }
  absl::Status SetDisplaySettings(const DisplaySettings& display) override {
    return player_->SetDisplaySettings(display);
  }
  absl::Status SetAudioSessionSettings(
      const AudioSessionSettings& settings) override {
    return player_->SetAudioSessionSettings(settings);
  }
  absl::Status SetVolume(double volume) override {
    return player_->SetVolume(volume);
  }
  absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) override {
    return player_->SetBounds(track_id, bounds);
  }
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override {
    return player_->GetSnapshot();
  }
  [[nodiscard]] absl::StatusOr<std::optional<DecodedVideoFrame>>
  GetCurrentFrame(uint32_t track_id) const override {
    return player_->GetCurrentFrame(track_id);
  }
  absl::Status Stop() override { return player_->Stop(); }

 private:
  std::unique_ptr<Player> player_;
  std::shared_ptr<int> lease_;
};

class AndroidPort final : public Port, public PortableAudioConverterProvider {
 public:
  explicit AndroidPort(AndroidPortDependencies dependencies)
      : dependencies_(std::move(dependencies)),
        capabilities_(dependencies_.probe, DecodePolicy{}),
        output_(std::make_shared<AndroidVideoOutput>(
            dependencies_.video_codecs, dependencies_.video_sequence)),
        http_provider_(std::make_shared<HttpByteStreamProvider>(
            dependencies_.transport, HttpByteStreamOptions{})) {
    if (dependencies_.caption_settings != nullptr) {
      caption_preferences_ = std::make_unique<AndroidCaptionPreferenceProvider>(
          std::move(dependencies_.caption_settings));
    }
  }

  AndroidPort(const AndroidPort&) = delete;
  AndroidPort& operator=(const AndroidPort&) = delete;

  ~AndroidPort() override {
    if (output_->HasWindow()) {
      static_cast<void>(output_->SetWindow(nullptr));
    }
  }

  [[nodiscard]] absl::StatusOr<PortLimits> GetLimits() const override {
    return PortLimits{.api_version = kApiVersion,
                      .max_players = 1,
                      .truncation_guard = std::nullopt,
                      .may_refuse_start = false,
                      .playback_rates = {}};
  }

  absl::StatusOr<std::unique_ptr<Player>> CreatePlayer(
      PlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    if (!active_player_.expired()) {
      return absl::ResourceExhaustedError("the Android port has one player");
    }
    if (control_runner_ == nullptr) {
      return absl::FailedPreconditionError(
          "set a control task runner before creating a player");
    }
    ClearAudioConverters();
    if (!config.output_mode.has_value()) {
      PunchOutVideo(config.streams);
    }
    ReferencePlayerOptions options;
    options.audio_converter = this;
    auto player =
        CreateReferencePlayer(std::move(config), std::move(callbacks), *this,
                              control_runner_, {}, std::move(options));
    if (!player.ok()) {
      return player.status();
    }
    auto lease = std::make_shared<int>(0);
    active_player_ = lease;
    return std::unique_ptr<Player>(
        std::make_unique<LeasedPlayer>(*std::move(player), std::move(lease)));
  }

  [[nodiscard]] absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override {
    auto answer = capabilities_.QueryDecoding(request);
    if (!answer.ok() || !answer->supported) {
      return answer;
    }
    if (!Implements(request.stream)) {
      return DecodingCapability{};
    }
    if (request.stream.type() == StreamType::kVideo) {
      answer->output_modes = OutputModes{.texture = false, .punch_out = true};
      answer->preferred_output_mode = OutputMode::kPunchOut;
    }
    return answer;
  }

  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const override {
    return capabilities_.CanChangeType(from, to);
  }

  [[nodiscard]] absl::StatusOr<std::vector<DecoderCandidate>>
  GetDecoderCandidates(StreamType type) const override {
    std::vector<DecoderCandidate> candidates;
    if (type == StreamType::kText) {
      return candidates;
    }
    auto decoders = dependencies_.probe->ListDecoders();
    if (!decoders.ok()) {
      return decoders.status();
    }
    for (const DecoderDescription& decoder : *decoders) {
      const std::optional<CodecId> codec =
          CodecOfMimeType(type, decoder.mime_type);
      if (!codec.has_value() || decoder.secure_only || decoder.tunneled_only) {
        continue;
      }
      const auto known =
          std::ranges::find(candidates, decoder.name, &DecoderCandidate::name);
      if (known != candidates.end()) {
        if (std::ranges::find(known->codecs, *codec) == known->codecs.end()) {
          known->codecs.push_back(*codec);
        }
        continue;
      }
      DecoderCandidate candidate;
      candidate.name = decoder.name;
      candidate.kind = decoder.hardware_accelerated
                           ? DecoderKind::kHardware
                           : DecoderKind::kPlatformSoftware;
      candidate.output = type == StreamType::kVideo ? DecoderOutput::kGpuSurface
                                                    : DecoderOutput::kCpuBuffer;
      candidate.codecs.push_back(*codec);
      candidates.push_back(std::move(candidate));
    }
    if (type == StreamType::kAudio) {
      DecoderCandidate candidate;
      candidate.name = kPcmDecoderName;
      candidate.kind = DecoderKind::kPlatformSoftware;
      candidate.output = DecoderOutput::kCpuBuffer;
      candidate.codecs.push_back(CodecId::kPcm);
      candidates.push_back(std::move(candidate));
    }
    std::ranges::stable_partition(
        candidates, [](const DecoderCandidate& candidate) {
          return candidate.kind == DecoderKind::kHardware;
        });
    return candidates;
  }

  absl::StatusOr<std::unique_ptr<Decoder>> CreateDecoder(
      const DecoderCandidate& candidate, StreamConfig config, SeekTicket ticket,
      std::shared_ptr<DecoderCallbacks> callbacks) override {
    if (config.encryption_scheme.has_value()) {
      return absl::FailedPreconditionError(
          "the Android port cannot decrypt a protected stream yet");
    }
    if (std::ranges::find(candidate.codecs, config.info.codec) ==
        candidate.codecs.end()) {
      return absl::InvalidArgumentError(
          "the decoder candidate does not take this codec");
    }
    if (config.info.type() == StreamType::kVideo) {
      return AndroidVideoDecoder::Create(output_, candidate.name, config,
                                         ticket, std::move(callbacks));
    }
    AudioCodecPlatform& codecs = config.info.codec == CodecId::kPcm
                                     ? pcm_codecs_
                                     : *dependencies_.audio_codecs;
    return AndroidAudioDecoder::Create(codecs, dependencies_.audio_sequence,
                                       candidate.name, config, ticket,
                                       std::move(callbacks));
  }

  absl::StatusOr<std::unique_ptr<VideoSink>> CreateVideoSink(
      OutputMode mode) override {
    if (mode != OutputMode::kPunchOut) {
      return absl::UnimplementedError(
          "the Android port draws into the application's window only");
    }
    auto vsync = dependencies_.vsync();
    if (!vsync.ok()) {
      return vsync.status();
    }
    return std::unique_ptr<VideoSink>(
        std::make_unique<AndroidVideoSink>(*std::move(vsync), output_));
  }

  absl::StatusOr<std::unique_ptr<AudioSink>> CreateAudioSink() override {
    return std::unique_ptr<AudioSink>(std::make_unique<AndroidAudioSink>(
        dependencies_.audio_tracks, dependencies_.audio_pacer()));
  }

  absl::StatusOr<std::shared_ptr<ControlTaskRunner>> CreateTaskRunner(
      TaskPriority priority, BlockingPolicy blocking) override {
    static_cast<void>(priority);
    static_cast<void>(blocking);
    if (control_runner_ == nullptr) {
      return absl::FailedPreconditionError(
          "the Android port runs on the embedder's control task runner");
    }
    return control_runner_;
  }

  absl::Status SetControlTaskRunner(
      const std::shared_ptr<ControlTaskRunner>& runner) override {
    if (runner == nullptr) {
      return absl::InvalidArgumentError("a control task runner is required");
    }
    control_runner_ = runner;
    return absl::OkStatus();
  }

  absl::StatusOr<std::shared_ptr<HttpTransport>> GetHttpTransport() override {
    return dependencies_.transport;
  }

  [[nodiscard]] std::vector<std::shared_ptr<ByteStreamProvider>>
  ByteStreamProviders() const override {
    return {http_provider_, file_provider_};
  }

  [[nodiscard]] std::vector<std::shared_ptr<ElementaryStreamProvider>>
  ElementaryStreamProviders() const override {
    return {};
  }

  [[nodiscard]] absl::StatusOr<FallbackProbe> ProbeFallbackDemuxer(
      std::span<const uint8_t> window,
      std::string_view name_hint) const override {
    static_cast<void>(window);
    static_cast<void>(name_hint);
    return absl::UnimplementedError("the Android port has no fallback demuxer");
  }

  absl::StatusOr<std::unique_ptr<FallbackDemuxer>> OpenFallbackDemuxer(
      FallbackDemuxerRequest request,
      std::shared_ptr<FallbackByteSource> source,
      std::shared_ptr<FallbackDemuxerCallbacks> callbacks) override {
    static_cast<void>(request);
    static_cast<void>(source);
    static_cast<void>(callbacks);
    return absl::UnimplementedError("the Android port has no fallback demuxer");
  }

  absl::Status Log(LogLevel level, std::string_view redacted_message) override {
    if (dependencies_.log) {
      dependencies_.log(level, redacted_message);
    }
    return absl::OkStatus();
  }

  [[nodiscard]] absl::StatusOr<CaptionPreferences> GetCaptionPreferences()
      const override {
    if (caption_preferences_ != nullptr) {
      return caption_preferences_->GetCaptionPreferences();
    }
    return CaptionPreferences{};
  }

  absl::Status SetCaptionPreferencesObserver(
      std::shared_ptr<CaptionPreferencesObserver> observer) override {
    if (caption_preferences_ != nullptr) {
      return caption_preferences_->SetCaptionPreferencesObserver(
          std::move(observer));
    }
    return absl::OkStatus();
  }

  absl::Status SetVideoOutput(void* native_window) override {
    return output_->SetWindow(native_window);
  }

  [[nodiscard]] BufferBudgets GetBufferBudgets() const override { return {}; }

  absl::Status SetMemoryPressureObserver(
      std::shared_ptr<MemoryPressureObserver> observer) override {
    memory_pressure_observer_ = std::move(observer);
    return absl::OkStatus();
  }

  [[nodiscard]] DeviceMemorySignals GetDeviceMemorySignals() const override {
    return dependencies_.memory;
  }

 private:
  AndroidPortDependencies dependencies_;
  AndroidCapabilityProvider capabilities_;
  std::shared_ptr<AndroidVideoOutput> output_;
  PcmAudioCodecPlatform pcm_codecs_;
  std::shared_ptr<HttpByteStreamProvider> http_provider_;
  std::shared_ptr<FileByteStreamProvider> file_provider_ =
      std::make_shared<FileByteStreamProvider>();
  std::shared_ptr<ControlTaskRunner> control_runner_;
  std::unique_ptr<AndroidCaptionPreferenceProvider> caption_preferences_;
  std::shared_ptr<MemoryPressureObserver> memory_pressure_observer_;
  std::weak_ptr<int> active_player_;
};

}

absl::StatusOr<std::unique_ptr<Port>> CreateAndroidPort(
    AndroidPortDependencies dependencies) {
  if (dependencies.probe == nullptr || dependencies.video_codecs == nullptr ||
      dependencies.audio_codecs == nullptr ||
      dependencies.audio_tracks == nullptr ||
      dependencies.transport == nullptr || !dependencies.vsync) {
    return absl::InvalidArgumentError(
        "the Android port needs its platform objects");
  }
  if (dependencies.video_sequence == nullptr) {
    dependencies.video_sequence = std::make_shared<ThreadCodecSequence>();
  }
  if (dependencies.audio_sequence == nullptr) {
    dependencies.audio_sequence = std::make_shared<ThreadCodecSequence>();
  }
  if (!dependencies.audio_pacer) {
    dependencies.audio_pacer = [] {
      return std::unique_ptr<AudioPacer>(std::make_unique<ThreadAudioPacer>());
    };
  }
  return std::unique_ptr<Port>(
      std::make_unique<AndroidPort>(std::move(dependencies)));
}

}
