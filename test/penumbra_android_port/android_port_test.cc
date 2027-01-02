#include "penumbra/android/android_port.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../penumbra_android_audio/fake_audio.h"
#include "../penumbra_android_video/fake_codec.h"
#include "../penumbra_android_video/test_streams.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/android/video_sink.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/reference_player/decoder_blocklist.h"

namespace penumbra::android {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr uint32_t kAudioTrack = 9;

class QueueRunner final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    if (delay == absl::ZeroDuration()) {
      tasks_.push_back(std::move(task));
    }
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

  void Drain() {
    while (!tasks_.empty()) {
      Task task = std::move(tasks_.front());
      tasks_.pop_front();
      std::move(task)();
    }
  }

 private:
  std::deque<Task> tasks_;
};

class FakeCaptionSettings final : public CaptionSettingsSource {
 public:
  [[nodiscard]] absl::StatusOr<CaptionSettings> Read() const override {
    return settings;
  }

  void SetChangeListener(std::function<void()> callback) override {
    listener = std::move(callback);
  }

  CaptionSettings settings;
  std::function<void()> listener;
};

class MockCaptionObserver : public CaptionPreferencesObserver {
 public:
  MOCK_METHOD(void, OnCaptionPreferencesChanged, (const CaptionPreferences&),
              (override));
};

class ListedProbe final : public PlatformProbe {
 public:
  [[nodiscard]] absl::StatusOr<std::vector<DecoderDescription>> ListDecoders()
      const override {
    if (!list_status.ok()) {
      return list_status;
    }
    return decoders;
  }

  [[nodiscard]] absl::StatusOr<DeviceProfile> DescribeDevice() const override {
    return DeviceProfile{};
  }

  [[nodiscard]] absl::StatusOr<VideoSupport> QueryVideoSupport(
      const VideoFormatQuery& query) const override {
    static_cast<void>(query);
    return VideoSupport{.size_supported = true,
                        .rate_supported = true,
                        .covered_by_performance_point = std::nullopt};
  }

  [[nodiscard]] absl::StatusOr<DisplayDescription> DescribeDisplay()
      const override {
    return DisplayDescription{};
  }

  [[nodiscard]] absl::StatusOr<AudioOutputDescription> DescribeAudioOutput()
      const override {
    return AudioOutputDescription{};
  }

  void SetPlatformChangeListener(std::function<void()> listener) override {
    static_cast<void>(listener);
  }

  absl::Status list_status;
  std::vector<DecoderDescription> decoders;
};

struct TransportLog {
  std::vector<std::string> urls;
  int stops = 0;
};

class IdleHandle final : public HttpRequestHandle {
 public:
  void Cancel() override {}
  absl::Status Pause() override { return absl::OkStatus(); }
  absl::Status Resume() override { return absl::OkStatus(); }
};

class RecordingTransport final : public HttpTransport {
 public:
  explicit RecordingTransport(std::shared_ptr<TransportLog> log)
      : log_(std::move(log)) {}

  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request,
      std::shared_ptr<HttpTransportCallbacks> callbacks) override {
    static_cast<void>(callbacks);
    if (log_->stops > 0) {
      return absl::FailedPreconditionError("transport has stopped");
    }
    log_->urls.push_back(request.url);
    return std::make_unique<IdleHandle>();
  }

  absl::Status Stop() override {
    ++log_->stops;
    return absl::OkStatus();
  }

 private:
  std::shared_ptr<TransportLog> log_;
};

class IdleVsync final : public VsyncSource {
 public:
  explicit IdleVsync(std::shared_ptr<bool> running)
      : running_(std::move(running)) {}

  absl::Status Start(Callback callback) override {
    static_cast<void>(callback);
    *running_ = true;
    return absl::OkStatus();
  }
  void Stop() override { *running_ = false; }
  [[nodiscard]] int64_t NowNanoseconds() const override { return 0; }

 private:
  std::shared_ptr<bool> running_;
};

class SilentPlayerCallbacks final : public PlayerCallbacks {
 public:
  absl::Status OnEvent(PlayerEvent event) override {
    static_cast<void>(event);
    return absl::OkStatus();
  }
};

class IgnoringDecoderCallbacks final : public DecoderCallbacks {
 public:
  absl::Status OnDecoded(DecoderEvent event) override {
    static_cast<void>(event);
    return absl::OkStatus();
  }
};

class NullStreamCallbacks final : public ByteStreamCallbacks {
 public:
  absl::Status OnOpen(ByteStreamInfo info) override {
    static_cast<void>(info);
    return absl::OkStatus();
  }
  absl::Status OnData(ByteStreamChunk chunk) override {
    static_cast<void>(chunk);
    return absl::OkStatus();
  }
  absl::Status OnEnd() override { return absl::OkStatus(); }
  absl::Status OnError(absl::Status error) override {
    static_cast<void>(error);
    return absl::OkStatus();
  }
};

DecoderDescription Described(std::string name, std::string mime,
                             bool hardware) {
  DecoderDescription decoder;
  decoder.name = std::move(name);
  decoder.mime_type = std::move(mime);
  decoder.hardware_accelerated = hardware;
  decoder.software_only = !hardware;
  return decoder;
}

StreamConfig AacStream() {
  StreamConfig config;
  config.info.track_id = kAudioTrack;
  config.info.codec = CodecId::kAac;
  config.info.codec_config = SharedBytes::Adopt({0x12, 0x10});
  config.info.aac_framing = AacFraming::kRaw;
  AudioInfo audio;
  audio.sample_rate = 44100;
  audio.channel_count = 2;
  audio.sample_format = SampleFormat::kF32;
  config.info.format = audio;
  return config;
}

PlayerConfig Config(std::vector<StreamConfig> streams) {
  PlayerConfig config;
  config.streams = std::move(streams);
  return config;
}

class AndroidPortTest : public ::testing::Test {
 protected:
  AndroidPortTest() {
    probe_->decoders = {
        Described("c2.android.avc.decoder", "video/avc", false),
        Described("c2.vendor.avc.decoder", "video/avc", true),
        Described("c2.android.aac.decoder", "audio/mp4a-latm", false)};
  }

  void Provide(AndroidPortDependencies& dependencies) {
    dependencies.probe = probe_;
    dependencies.video_codecs = video_;
    dependencies.audio_codecs =
        std::make_shared<FakeAudioCodecPlatform>(audio_);
    dependencies.audio_tracks = std::make_shared<FakeTrackPlatform>(tracks_);
    dependencies.transport = std::make_shared<RecordingTransport>(transport_);
    dependencies.vsync = [running = vsync_running_] {
      return absl::StatusOr<std::unique_ptr<VsyncSource>>(
          std::make_unique<IdleVsync>(running));
    };
    dependencies.video_sequence = sequence_;
    dependencies.audio_sequence = sequence_;
    dependencies.audio_pacer = [state = pacer_] {
      return std::unique_ptr<AudioPacer>(std::make_unique<ManualPacer>(state));
    };
  }

  void Create(
      std::shared_ptr<CaptionSettingsSource> caption_settings = nullptr) {
    AndroidPortDependencies dependencies;
    Provide(dependencies);
    dependencies.caption_settings = std::move(caption_settings);
    auto port = CreateAndroidPort(std::move(dependencies));
    ASSERT_TRUE(port.ok()) << port.status();
    port_ = *std::move(port);
    ASSERT_TRUE(port_->SetControlTaskRunner(control_).ok());
  }

  std::unique_ptr<Player> CreatePlayer(std::vector<StreamConfig> streams) {
    auto player = port_->CreatePlayer(
        Config(std::move(streams)), std::make_shared<SilentPlayerCallbacks>());
    EXPECT_TRUE(player.ok()) << player.status();
    Drain();
    return player.ok() ? *std::move(player) : nullptr;
  }

  void Drain() {
    for (int round = 0; round < 8; ++round) {
      sequence_->Drain();
      control_->Drain();
    }
  }

  std::shared_ptr<ListedProbe> probe_ = std::make_shared<ListedProbe>();
  std::shared_ptr<FakePlatform> video_ = std::make_shared<FakePlatform>();
  std::shared_ptr<AudioCodecScript> audio_ =
      std::make_shared<AudioCodecScript>();
  std::shared_ptr<TrackScript> tracks_ = std::make_shared<TrackScript>();
  std::shared_ptr<PacerState> pacer_ = std::make_shared<PacerState>();
  std::shared_ptr<TransportLog> transport_ = std::make_shared<TransportLog>();
  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::shared_ptr<QueueRunner> control_ = std::make_shared<QueueRunner>();
  std::shared_ptr<bool> vsync_running_ = std::make_shared<bool>(false);
  std::unique_ptr<Port> port_;
};

TEST_F(AndroidPortTest, ReadsAndObservesSystemCaptionPreferences) {
  auto source = std::make_shared<FakeCaptionSettings>();
  source->settings.enabled = true;
  source->settings.font_scale = 1.5F;
  ASSERT_NO_FATAL_FAILURE(Create(source));

  const auto initial = port_->GetCaptionPreferences();
  ASSERT_TRUE(initial.ok()) << initial.status();
  EXPECT_EQ(initial->enabled, true);
  EXPECT_EQ(initial->font_size_scale, 1.5);

  auto observer = std::make_shared<testing::StrictMock<MockCaptionObserver>>();
  ASSERT_TRUE(port_->SetCaptionPreferencesObserver(observer).ok());
  EXPECT_CALL(*observer, OnCaptionPreferencesChanged(testing::_))
      .WillOnce([](const CaptionPreferences& preferences) {
        EXPECT_FALSE(preferences.enabled.has_value());
        EXPECT_FALSE(preferences.font_size_scale.has_value());
      });
  ASSERT_TRUE(source->listener);
  source->settings.enabled = false;
  source->listener();

  ASSERT_TRUE(port_->SetCaptionPreferencesObserver(nullptr).ok());
  source->listener();
  port_.reset();
  EXPECT_FALSE(source->listener);
}

TEST_F(AndroidPortTest, MissingCaptionServiceLeavesPreferencesUnset) {
  ASSERT_NO_FATAL_FAILURE(Create());

  const auto preferences = port_->GetCaptionPreferences();
  ASSERT_TRUE(preferences.ok()) << preferences.status();
  EXPECT_FALSE(preferences->enabled.has_value());
  EXPECT_TRUE(port_->SetCaptionPreferencesObserver(nullptr).ok());
}

TEST_F(AndroidPortTest, RefusesMissingPlatformObjects) {
  EXPECT_EQ(CreateAndroidPort({}).status().code(),
            absl::StatusCode::kInvalidArgument);
  AndroidPortDependencies dependencies;
  Provide(dependencies);
  dependencies.vsync = nullptr;
  EXPECT_EQ(CreateAndroidPort(std::move(dependencies)).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_F(AndroidPortTest, OffersOnePlayerAtTheContractVersion) {
  Create();
  const auto limits = port_->GetLimits();
  ASSERT_TRUE(limits.ok());
  EXPECT_EQ(limits->api_version, kApiVersion);
  EXPECT_EQ(limits->max_players, 1);
}

TEST_F(AndroidPortTest, ListsTheDeviceDecodersHardwareFirst) {
  probe_->decoders.push_back(
      Described("c2.vendor.avc.decoder", "video/hevc", true));
  DecoderDescription secure =
      Described("c2.vendor.avc.secure", "video/avc", true);
  secure.secure_only = true;
  probe_->decoders.push_back(secure);
  probe_->decoders.push_back(
      Described("c2.android.vorbis.decoder", "audio/vorbis", false));
  Create();

  const auto video = port_->GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(video.ok()) << video.status();
  ASSERT_EQ(video->size(), 2U);
  EXPECT_EQ((*video)[0].name, "c2.vendor.avc.decoder");
  EXPECT_EQ((*video)[0].kind, DecoderKind::kHardware);
  EXPECT_EQ((*video)[0].output, DecoderOutput::kGpuSurface);
  EXPECT_THAT((*video)[0].codecs, ElementsAre(CodecId::kH264, CodecId::kHevc));
  EXPECT_EQ((*video)[1].name, "c2.android.avc.decoder");
  EXPECT_EQ((*video)[1].kind, DecoderKind::kPlatformSoftware);

  const auto audio = port_->GetDecoderCandidates(StreamType::kAudio);
  ASSERT_TRUE(audio.ok()) << audio.status();
  ASSERT_EQ(audio->size(), 2U);
  EXPECT_EQ((*audio)[0].name, "c2.android.aac.decoder");
  EXPECT_EQ((*audio)[0].output, DecoderOutput::kCpuBuffer);
  EXPECT_EQ((*audio)[1].name, "lux.pcm");
  EXPECT_EQ((*audio)[1].codecs, std::vector<CodecId>{CodecId::kPcm});

  const auto text = port_->GetDecoderCandidates(StreamType::kText);
  ASSERT_TRUE(text.ok());
  EXPECT_THAT(*text, IsEmpty());
}

TEST_F(AndroidPortTest, PassesOnAFailureToListDecoders) {
  probe_->list_status = absl::UnavailableError("no codec list");
  Create();
  EXPECT_EQ(port_->GetDecoderCandidates(StreamType::kVideo).status().code(),
            absl::StatusCode::kUnavailable);
}

TEST_F(AndroidPortTest, AnswersThatVideoIsPunchedOut) {
  Create();
  CapabilityRequest request;
  request.mime_type = "video/mp4";
  request.stream = H264Info(640, 360);
  request.stream.codec_string = "avc1.42001e";
  const auto answer = port_->QueryDecoding(request);
  ASSERT_TRUE(answer.ok()) << answer.status();
  ASSERT_TRUE(answer->supported);
  EXPECT_FALSE(answer->output_modes.texture);
  EXPECT_TRUE(answer->output_modes.punch_out);
  EXPECT_EQ(answer->preferred_output_mode, OutputMode::kPunchOut);
}

TEST_F(AndroidPortTest, RefusesADecodableCodecThatItCannotPlay) {
  DecoderDescription vorbis;
  vorbis.name = "c2.android.vorbis.decoder";
  vorbis.mime_type = "audio/vorbis";
  vorbis.input_channels = {{.minimum = 1, .maximum = 8}};
  probe_->decoders.push_back(vorbis);
  Create();
  AudioInfo audio;
  audio.sample_rate = 48000;
  audio.channel_count = 2;
  CapabilityRequest request;
  request.mime_type = "audio/webm";
  request.stream.codec = CodecId::kVorbis;
  request.stream.format = audio;
  const auto by_codec = port_->QueryDecoding(request);
  ASSERT_TRUE(by_codec.ok()) << by_codec.status();
  EXPECT_FALSE(by_codec->supported);
  request.stream.codec = CodecId::kUnknown;
  request.stream.codec_string = "vorbis";
  const auto by_codec_string = port_->QueryDecoding(request);
  ASSERT_TRUE(by_codec_string.ok()) << by_codec_string.status();
  EXPECT_FALSE(by_codec_string->supported);
}

TEST_F(AndroidPortTest, PlaysPcmWithoutADeviceDecoder) {
  Create();
  CapabilityRequest request;
  request.mime_type = "video/mp4";
  request.stream.codec_string = "pcm-s16";
  request.stream.format = AudioInfo{.sample_rate = 48000,
                                    .channel_count = 2,
                                    .channel_mask = 0,
                                    .sample_format = SampleFormat::kS16};
  const auto capability = port_->QueryDecoding(request);
  ASSERT_TRUE(capability.ok()) << capability.status();
  EXPECT_TRUE(capability->supported);

  const auto candidates = port_->GetDecoderCandidates(StreamType::kAudio);
  ASSERT_TRUE(candidates.ok()) << candidates.status();
  const DecoderCandidate& pcm = candidates->back();
  StreamConfig config = AacStream();
  config.info.codec = CodecId::kPcm;
  config.info.codec_config = SharedBytes();
  std::get<AudioInfo>(config.info.format).sample_format = SampleFormat::kS16;
  const auto decoder = port_->CreateDecoder(
      pcm, config, 1, std::make_shared<IgnoringDecoderCallbacks>());
  ASSERT_TRUE(decoder.ok()) << decoder.status();
  EXPECT_EQ(audio_->created, 0);
}

TEST_F(AndroidPortTest, PlaysAlacOnlyWhereTheDeviceListsADecoder) {
  Create();
  CapabilityRequest request;
  request.mime_type = "audio/mp4";
  request.stream.codec = CodecId::kAlac;
  request.stream.format = AudioInfo{.sample_rate = 48000,
                                    .channel_count = 2,
                                    .channel_mask = 0,
                                    .sample_format = SampleFormat::kUnknown};
  const auto without = port_->QueryDecoding(request);
  ASSERT_TRUE(without.ok()) << without.status();
  EXPECT_FALSE(without->supported);

  DecoderDescription alac;
  alac.name = "c2.vendor.alac.decoder";
  alac.mime_type = "audio/alac";
  alac.input_channels = {{.minimum = 1, .maximum = 8}};
  probe_->decoders.push_back(alac);
  port_.reset();
  Create();
  const auto with = port_->QueryDecoding(request);
  ASSERT_TRUE(with.ok()) << with.status();
  EXPECT_TRUE(with->supported);
  const auto candidates = port_->GetDecoderCandidates(StreamType::kAudio);
  ASSERT_TRUE(candidates.ok()) << candidates.status();
  EXPECT_TRUE(std::ranges::any_of(*candidates, [](const auto& candidate) {
    return candidate.name == "c2.vendor.alac.decoder";
  }));
}

TEST_F(AndroidPortTest, NeedsAControlRunnerBeforeAPlayer) {
  AndroidPortDependencies dependencies;
  Provide(dependencies);
  auto port = CreateAndroidPort(std::move(dependencies));
  ASSERT_TRUE(port.ok());
  const auto player = (*port)->CreatePlayer(
      Config({H264Stream()}), std::make_shared<SilentPlayerCallbacks>());
  EXPECT_EQ(player.status().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ((*port)->SetControlTaskRunner(nullptr).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_F(AndroidPortTest, BuildsAPlayerFromTheDeviceDecodersAndSinks) {
  Create();
  auto player = CreatePlayer({H264Stream(), AacStream()});
  ASSERT_NE(player, nullptr);
  ASSERT_EQ(video_->codecs.size(), 1U);
  EXPECT_EQ(video_->codecs[0]->setup.decoder_name, "c2.vendor.avc.decoder");
  EXPECT_EQ(video_->codecs[0]->surface, "placeholder");
  EXPECT_EQ(audio_->setup.decoder_name, "c2.android.aac.decoder");
  EXPECT_TRUE(*vsync_running_);
  EXPECT_TRUE(pacer_->running);

  EXPECT_TRUE(player->Stop().ok());
  player.reset();
  Drain();
  EXPECT_FALSE(*vsync_running_);
  EXPECT_FALSE(pacer_->running);
}

TEST_F(AndroidPortTest, KeepsTheWindowForThePlayersItMakes) {
  Create();
  std::string window = "window";
  ASSERT_TRUE(port_->SetVideoOutput(window.data()).ok());
  auto player = CreatePlayer({H264Stream()});
  ASSERT_NE(player, nullptr);
  ASSERT_EQ(video_->codecs.size(), 1U);
  EXPECT_EQ(video_->codecs[0]->surface, "window");
  ASSERT_TRUE(port_->SetVideoOutput(nullptr).ok());
  Drain();
  EXPECT_EQ(video_->codecs[0]->surface, "placeholder");
}

TEST_F(AndroidPortTest, PunchesOutVideoWhenNoOutputModeIsCommitted) {
  Create();
  StreamConfig video = H264Stream();
  video.output_mode = OutputMode::kTexture;
  EXPECT_NE(CreatePlayer({video}), nullptr);
  EXPECT_EQ(video_->codecs.size(), 1U);
}

TEST_F(AndroidPortTest, RefusesACommittedTextureOutput) {
  Create();
  PlayerConfig config = Config({H264Stream()});
  config.streams.front().output_mode = OutputMode::kTexture;
  config.output_mode = OutputMode::kTexture;
  const auto player = port_->CreatePlayer(
      std::move(config), std::make_shared<SilentPlayerCallbacks>());
  EXPECT_EQ(player.status().code(), absl::StatusCode::kUnimplemented);
}

TEST_F(AndroidPortTest, AllowsOnePlayerAtATime) {
  Create();
  auto first = CreatePlayer({H264Stream()});
  ASSERT_NE(first, nullptr);
  const auto second = port_->CreatePlayer(
      Config({H264Stream()}), std::make_shared<SilentPlayerCallbacks>());
  EXPECT_EQ(second.status().code(), absl::StatusCode::kResourceExhausted);
  EXPECT_TRUE(first->Stop().ok());
  first.reset();
  Drain();
  EXPECT_NE(CreatePlayer({H264Stream()}), nullptr);
}

TEST_F(AndroidPortTest, RefusesWhatItCannotDecodeOrDraw) {
  Create();
  const auto candidates = port_->GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(candidates.ok());
  StreamConfig encrypted = H264Stream();
  encrypted.encryption_scheme = EncryptionScheme::kCenc;
  EXPECT_EQ(port_->CreateDecoder((*candidates)[0], encrypted, 1, nullptr)
                .status()
                .code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(port_->CreateDecoder((*candidates)[0], AacStream(), 1, nullptr)
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(port_->CreateVideoSink(OutputMode::kTexture).status().code(),
            absl::StatusCode::kUnimplemented);
}

TEST_F(AndroidPortTest, ReadsHttpThroughTheTransport) {
  Create();
  const auto providers = port_->ByteStreamProviders();
  ASSERT_EQ(providers.size(), 2U);
  EXPECT_THAT(providers[0]->Schemes(), ElementsAre("http", "https"));
  ByteStreamRequest request;
  request.url = "https://media.test/clip.mp4";
  auto stream = providers[0]->Open(std::move(request),
                                   std::make_shared<NullStreamCallbacks>());
  ASSERT_TRUE(stream.ok()) << stream.status();
  EXPECT_THAT(transport_->urls, ElementsAre("https://media.test/clip.mp4"));
}

TEST_F(AndroidPortTest, ReadsLocalFilesWithoutTheTransport) {
  Create();
  const auto providers = port_->ByteStreamProviders();
  ASSERT_EQ(providers.size(), 2U);
  EXPECT_THAT(providers[1]->Schemes(), ElementsAre("file"));
  ByteStreamRequest request;
  request.url = "file:///lux-android-port-test/missing.mp4";
  auto stream = providers[1]->Open(std::move(request),
                                   std::make_shared<NullStreamCallbacks>());
  ASSERT_TRUE(stream.ok()) << stream.status();
  EXPECT_THAT(transport_->urls, IsEmpty());
}

TEST_F(AndroidPortTest, LeavesTheSharedTransportUsableWhenDestroyed) {
  Create();
  const auto providers = port_->ByteStreamProviders();
  ASSERT_EQ(providers.size(), 2U);
  port_.reset();

  ByteStreamRequest request;
  request.url = "https://media.test/clip.mp4";
  auto stream = providers[0]->Open(std::move(request),
                                   std::make_shared<NullStreamCallbacks>());
  ASSERT_TRUE(stream.ok()) << stream.status();
  EXPECT_THAT(transport_->urls, ElementsAre("https://media.test/clip.mp4"));
}

}
}
