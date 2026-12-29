#include "penumbra/apple/apple_port.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/apple/audio_session_attachment.h"
#include "penumbra/apple/audio_session_controller.h"
#include "penumbra/apple/capability_provider.h"
#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/default_port.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::IsEmpty;
using ::testing::IsNull;
using ::testing::Not;

constexpr uint32_t kVideo = 1;
constexpr uint32_t kAudio = 2;

StreamInfo LoadStream(const std::string& name, StreamType type,
                      uint32_t track_id) {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name,
                     std::ios::binary);
  EXPECT_TRUE(file.is_open()) << name;
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  for (StreamInfo stream : output.streams) {
    if (stream.type() == type) {
      stream.track_id = track_id;
      return stream;
    }
  }
  ADD_FAILURE() << "no stream in " << name;
  return {};
}

class ManualRunner final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    static_cast<void>(delay);
    tasks_.push_back(std::move(task));
    return absl::OkStatus();
  }
  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }
  void RunPending() {
    while (!tasks_.empty()) {
      Task task = std::move(tasks_.front());
      tasks_.pop_front();
      std::move(task)();
    }
  }

 private:
  std::deque<Task> tasks_;
};

class Recorder final : public PlayerCallbacks {
 public:
  absl::Status OnEvent(PlayerEvent event) override {
    events.push_back(std::move(event));
    return absl::OkStatus();
  }
  std::vector<PlayerEvent> events;
};

class FakeUrlPlayerProvider final : public UrlPlayerProvider {
 public:
  absl::StatusOr<UrlPlayerCapabilities> GetUrlPlayerCapabilities()
      const override {
    ++capability_queries;
    return UrlPlayerCapabilities{};
  }
  absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    static_cast<void>(config);
    static_cast<void>(callbacks);
    ++creations;
    return absl::AbortedError("fake provider");
  }
  mutable int capability_queries = 0;
  int creations = 0;
};

class FakeTransport final : public HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request,
      std::shared_ptr<HttpTransportCallbacks> callbacks) override {
    static_cast<void>(request);
    static_cast<void>(callbacks);
    return absl::UnavailableError("offline");
  }
  absl::Status Stop() override { return absl::OkStatus(); }
};

struct SessionCalls {
  int count = 0;
  bool has_video = false;
  bool has_audio = false;
};

struct AudioSessionCalls {
  class Attachment final : public AudioSessionAttachment {
   public:
    explicit Attachment(AudioSessionCalls& calls) : calls_(calls) {}
    Attachment(const Attachment&) = delete;
    Attachment& operator=(const Attachment&) = delete;
    ~Attachment() override { ++calls_.released; }
    void SetPolicy(bool resume_after_interruption,
                   bool pause_on_route_loss) override {
      calls_.policies.emplace_back(resume_after_interruption,
                                   pause_on_route_loss);
    }

   private:
    AudioSessionCalls& calls_;
  };

  int count = 0;
  int released = 0;
  AudioSessionConfig config;
  absl::Status failure;
  std::vector<std::pair<bool, bool>> policies;
};

struct Harness {
  Harness() {
    ApplePortOptions options;
    options.audio_session_factory = [this](const AudioSessionConfig& config,
                                           PlaybackControl& playback)
        -> absl::StatusOr<std::unique_ptr<AudioSessionAttachment>> {
      static_cast<void>(playback);
      ++audio_calls.count;
      audio_calls.config = config;
      if (!audio_calls.failure.ok()) {
        return audio_calls.failure;
      }
      return std::unique_ptr<AudioSessionAttachment>(
          std::make_unique<AudioSessionCalls::Attachment>(audio_calls));
    };
    options.session_factory = [this](bool has_video, bool has_audio) {
      ++calls.count;
      calls.has_video = has_video;
      calls.has_audio = has_audio;
      return CreateSystemSampleBufferSession(has_video, has_audio);
    };
    options.transport = transport;
    options.url_player_provider = url_provider;
    options.log = [this](LogLevel level, std::string_view message) {
      logged.emplace_back(level, std::string(message));
    };
    auto created = CreateApplePort(std::move(options));
    EXPECT_TRUE(created.ok()) << created.status();
    port = *std::move(created);
  }

  [[nodiscard]] static PlayerConfig VideoConfig() {
    PlayerConfig config;
    config.streams.push_back({.info = LoadStream("h264_high_bframes.mp4",
                                                 StreamType::kVideo, kVideo),
                              .encryption_scheme = std::nullopt,
                              .output_mode = OutputMode::kPunchOut});
    return config;
  }

  [[nodiscard]] static PlayerConfig AudioVideoConfig() {
    PlayerConfig config = VideoConfig();
    config.streams.push_back(
        {.info = LoadStream("aac_lc.m4a", StreamType::kAudio, kAudio),
         .encryption_scheme = std::nullopt,
         .output_mode = OutputMode::kTexture});
    return config;
  }

  std::shared_ptr<FakeTransport> transport = std::make_shared<FakeTransport>();
  std::shared_ptr<FakeUrlPlayerProvider> url_provider =
      std::make_shared<FakeUrlPlayerProvider>();
  std::shared_ptr<ManualRunner> runner = std::make_shared<ManualRunner>();
  std::shared_ptr<Recorder> recorder = std::make_shared<Recorder>();
  SessionCalls calls;
  AudioSessionCalls audio_calls;
  std::vector<std::pair<LogLevel, std::string>> logged;
  std::unique_ptr<Port> port;
};

TEST(ApplePortTest, ReportsOneVersionedPlayer) {
  Harness harness;
  const auto limits = harness.port->GetLimits();
  ASSERT_TRUE(limits.ok());
  EXPECT_EQ(limits->api_version, kApiVersion);
  EXPECT_EQ(limits->max_players, 1U);
  EXPECT_FALSE(limits->may_refuse_start);
  EXPECT_FALSE(limits->truncation_guard.has_value());
}

TEST(ApplePortTest, ComponentsAreThePlatformRenderers) {
  Harness harness;
  const auto candidates =
      harness.port->GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(candidates.ok());
  EXPECT_THAT(*candidates, IsEmpty());
  EXPECT_EQ(
      harness.port->CreateVideoSink(OutputMode::kPunchOut).status().code(),
      absl::StatusCode::kUnimplemented);
  EXPECT_EQ(harness.port->CreateAudioSink().status().code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_EQ(harness.port
                ->CreateDecoder(DecoderCandidate{}, StreamConfig{}, 1, nullptr)
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
}

TEST(ApplePortTest, DeclaresNoFallbackDemuxerAndNoElementaryProviders) {
  Harness harness;
  const auto probe = harness.port->ProbeFallbackDemuxer({}, "clip.mkv");
  EXPECT_EQ(probe.status().code(), absl::StatusCode::kUnimplemented);
  EXPECT_EQ(
      harness.port
          ->OpenFallbackDemuxer(FallbackDemuxerRequest{}, nullptr, nullptr)
          .status()
          .code(),
      absl::StatusCode::kUnimplemented);
  EXPECT_THAT(harness.port->ElementaryStreamProviders(), IsEmpty());
}

TEST(ApplePortTest, ServesHttpThroughTheTransportAndAByteStreamProvider) {
  Harness harness;
  const auto transport = harness.port->GetHttpTransport();
  ASSERT_TRUE(transport.ok());
  EXPECT_EQ(transport->get(), harness.transport.get());
  const auto providers = harness.port->ByteStreamProviders();
  ASSERT_EQ(providers.size(), 1U);
  EXPECT_THAT(providers[0]->Schemes(), Contains("https"));
  EXPECT_THAT(providers[0]->Schemes(), Contains("http"));
}

TEST(ApplePortTest, StoresTheControlRunnerAndRejectsNull) {
  Harness harness;
  EXPECT_EQ(harness.port->SetControlTaskRunner(nullptr).code(),
            absl::StatusCode::kInvalidArgument);
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  const auto runner = harness.port->CreateTaskRunner(
      TaskPriority::kControl, BlockingPolicy::kNonBlocking);
  ASSERT_TRUE(runner.ok());
  EXPECT_EQ(runner->get(), harness.runner.get());
}

TEST(ApplePortTest, CreatesADispatchRunnerWhenTheEmbedderGivesNone) {
  Harness harness;
  const auto runner = harness.port->CreateTaskRunner(
      TaskPriority::kControl, BlockingPolicy::kNonBlocking);
  ASSERT_TRUE(runner.ok());
  const auto again = harness.port->CreateTaskRunner(TaskPriority::kBackground,
                                                    BlockingPolicy::kMayBlock);
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(runner->get(), again->get());
  EXPECT_FALSE((*runner)->RunsTasksInCurrentSequence());

  std::mutex mutex;
  std::condition_variable done;
  std::vector<int> order;
  std::optional<bool> on_sequence;
  ASSERT_TRUE((*runner)
                  ->PostTask(
                      [&] {
                        const std::scoped_lock lock(mutex);
                        on_sequence = (*runner)->RunsTasksInCurrentSequence();
                        order.push_back(1);
                        done.notify_all();
                      },
                      absl::ZeroDuration())
                  .ok());
  ASSERT_TRUE((*runner)
                  ->PostTask(
                      [&] {
                        const std::scoped_lock lock(mutex);
                        order.push_back(2);
                        done.notify_all();
                      },
                      absl::Milliseconds(2))
                  .ok());
  std::unique_lock lock(mutex);
  done.wait(lock, [&] { return order.size() == 2; });
  EXPECT_THAT(order, ElementsAre(1, 2));
  EXPECT_THAT(on_sequence, Eq(true));
}

TEST(ApplePortTest, RejectsAnEmptyTask) {
  Harness harness;
  const auto runner = harness.port->CreateTaskRunner(
      TaskPriority::kControl, BlockingPolicy::kNonBlocking);
  ASSERT_TRUE(runner.ok());
  EXPECT_EQ((*runner)->PostTask(nullptr, absl::ZeroDuration()).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(ApplePortTest, AnswersVideoWithPunchOutOnly) {
  Harness harness;
  CapabilityRequest request;
  request.stream =
      LoadStream("h264_high_bframes.mp4", StreamType::kVideo, kVideo);
  const auto answer = harness.port->QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  ASSERT_TRUE(answer->supported);
  EXPECT_EQ(answer->preferred_output_mode, OutputMode::kPunchOut);
  EXPECT_FALSE(answer->output_modes.texture);
  EXPECT_TRUE(answer->output_modes.punch_out);
  EXPECT_FALSE(answer->accepts_fragments);
}

TEST(ApplePortTest, AnswersAudioFromTheCapabilityProvider) {
  Harness harness;
  CapabilityRequest request;
  request.stream = LoadStream("aac_lc.m4a", StreamType::kAudio, kAudio);
  const auto answer = harness.port->QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  EXPECT_TRUE(answer->supported);
}

TEST(ApplePortTest, RefusesEncryptedStreamsInCapabilityAnswers) {
  Harness harness;
  CapabilityRequest request;
  request.stream =
      LoadStream("h264_high_bframes.mp4", StreamType::kVideo, kVideo);
  request.key_system = "com.apple.fps";
  const auto answer = harness.port->QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  EXPECT_FALSE(answer->supported);
}

class SwitchableDisplayProbe final : public PlatformProbe {
 public:
  [[nodiscard]] bool IsHardwareDecodeSupported(CodecId codec) const override {
    static_cast<void>(codec);
    return true;
  }
  [[nodiscard]] DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override {
    static_cast<void>(stream);
    return DecodeSessionKind::kHardware;
  }
  [[nodiscard]] int32_t MaximumOutputChannels() const override { return 2; }
  [[nodiscard]] bool EligibleForHdrPlayback() const override { return hdr; }

  bool hdr = false;
};

struct OutputChangeHarness {
  OutputChangeHarness() {
    ApplePortOptions options;
    options.probe = probe;
    options.transport = std::make_shared<FakeTransport>();
    options.output_change_observer_factory =
        [this](std::function<void()> callback) -> std::shared_ptr<void> {
      changed = std::move(callback);
      return registration;
    };
    auto created = CreateApplePort(std::move(options));
    EXPECT_TRUE(created.ok()) << created.status();
    port = *std::move(created);
    request.stream =
        LoadStream("h264_high_bframes.mp4", StreamType::kVideo, kVideo);
    request.stream.codec = CodecId::kHevc;
    request.stream.codec_string.clear();
    request.hdr_format = "pq";
  }

  [[nodiscard]] bool Supported() const {
    const auto answer = port->QueryDecoding(request);
    EXPECT_TRUE(answer.ok()) << answer.status();
    return answer.ok() && answer->supported;
  }

  std::shared_ptr<SwitchableDisplayProbe> probe =
      std::make_shared<SwitchableDisplayProbe>();
  std::shared_ptr<int> registration = std::make_shared<int>(0);
  std::function<void()> changed;
  CapabilityRequest request;
  std::unique_ptr<Port> port;
};

TEST(ApplePortTest, AnswersAgainAfterTheOutputChanges) {
  const OutputChangeHarness harness;
  ASSERT_TRUE(harness.changed);
  EXPECT_FALSE(harness.Supported());
  harness.probe->hdr = true;
  EXPECT_FALSE(harness.Supported());
  harness.changed();
  EXPECT_TRUE(harness.Supported());
  harness.probe->hdr = false;
  harness.changed();
  EXPECT_FALSE(harness.Supported());
}

TEST(ApplePortTest, StopsObservingOutputChangesWithThePort) {
  OutputChangeHarness harness;
  ASSERT_EQ(harness.registration.use_count(), 2);
  harness.port.reset();
  EXPECT_EQ(harness.registration.use_count(), 1);
  ASSERT_TRUE(harness.changed);
  harness.changed();
}

bool ChangesInPlace(const Port& port, const StreamConfig& from,
                    const StreamConfig& to) {
  const auto change = port.CanChangeType(from, to);
  EXPECT_TRUE(change.ok()) << change.status();
  return change.ok() && *change;
}

TEST(ApplePortTest, ChangesPunchOutVideoBetweenH264AndHevcInPlace) {
  const Harness harness;
  const StreamConfig h264{
      .info = LoadStream("h264_high_bframes.mp4", StreamType::kVideo, kVideo),
      .encryption_scheme = std::nullopt,
      .output_mode = OutputMode::kPunchOut};
  const StreamConfig hevc{
      .info = LoadStream("hevc_main_bframes.mp4", StreamType::kVideo, kVideo),
      .encryption_scheme = std::nullopt,
      .output_mode = OutputMode::kPunchOut};
  EXPECT_TRUE(ChangesInPlace(*harness.port, h264, h264));
  EXPECT_TRUE(ChangesInPlace(*harness.port, h264, hevc));
  EXPECT_TRUE(ChangesInPlace(*harness.port, hevc, h264));
  StreamConfig unrecorded = hevc;
  unrecorded.info.codec_config = {};
  StreamConfig encrypted = hevc;
  encrypted.encryption_scheme = EncryptionScheme::kCbcs;
  StreamConfig other = hevc;
  other.info.codec = CodecId::kAv1;
  EXPECT_FALSE(ChangesInPlace(*harness.port, h264, unrecorded));
  EXPECT_FALSE(ChangesInPlace(*harness.port, h264, encrypted));
  EXPECT_FALSE(ChangesInPlace(*harness.port, h264, other));
}

TEST(ApplePortTest, ChangesTheTypeOfAudioLikeTheCapabilityProvider) {
  Harness harness;
  const StreamConfig stream{
      .info = LoadStream("aac_lc.m4a", StreamType::kAudio, kAudio),
      .encryption_scheme = std::nullopt,
      .output_mode = OutputMode::kTexture};
  const auto change = harness.port->CanChangeType(stream, stream);
  ASSERT_TRUE(change.ok());
  EXPECT_TRUE(*change);
}

TEST(ApplePortTest, NeedsAControlRunnerBeforeCreatingAPlayer) {
  Harness harness;
  const auto player =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  EXPECT_EQ(player.status().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(harness.calls.count, 0);
}

TEST(ApplePortTest, CreatesAVideoPlayerWithItsDisplayLayer) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  auto player =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  EXPECT_EQ(harness.calls.count, 1);
  EXPECT_TRUE(harness.calls.has_video);
  EXPECT_FALSE(harness.calls.has_audio);
  EXPECT_THAT(GetApplePlayerDisplayLayer(**player), Not(IsNull()));
  const auto snapshot = (*player)->GetSnapshot();
  ASSERT_TRUE(snapshot.ok());
  EXPECT_EQ((*player)->GetCurrentFrame(kVideo).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE((*player)->Stop().ok());
  harness.runner->RunPending();
}

TEST(ApplePortTest, CreatesAnAudioVideoPlayerOnOneSession) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  auto player =
      harness.port->CreatePlayer(Harness::AudioVideoConfig(), harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  EXPECT_EQ(harness.calls.count, 1);
  EXPECT_TRUE(harness.calls.has_video);
  EXPECT_TRUE(harness.calls.has_audio);
  EXPECT_TRUE((*player)->SetVolume(0.5).ok());
  EXPECT_TRUE((*player)->SetPlaybackRate(1.0).ok());
  EXPECT_TRUE((*player)->Seek(2, MediaTime::Zero()).ok());
  EXPECT_TRUE((*player)->Stop().ok());
  harness.runner->RunPending();
}

TEST(ApplePortTest, CreatesAnAudioOnlyPlayerInTheModeItsAudioAnswers) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  CapabilityRequest request;
  request.stream = LoadStream("aac_lc.m4a", StreamType::kAudio, kAudio);
  const auto answer = harness.port->QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  ASSERT_TRUE(answer->supported);
  PlayerConfig config;
  config.streams.push_back({.info = request.stream,
                            .encryption_scheme = std::nullopt,
                            .output_mode = OutputMode::kTexture});
  config.output_mode = answer->preferred_output_mode;
  auto player = harness.port->CreatePlayer(config, harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  EXPECT_FALSE(harness.calls.has_video);
  EXPECT_TRUE(harness.calls.has_audio);
  EXPECT_THAT(GetApplePlayerDisplayLayer(**player), IsNull());
  EXPECT_TRUE((*player)->Stop().ok());
  harness.runner->RunPending();
}

TEST(ApplePortTest, AttachesTheAudioSessionWithTheConfiguredSettings) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  PlayerConfig config = Harness::AudioVideoConfig();
  config.audio_session = {.manage = false,
                          .category = AudioSessionCategory::kAmbient,
                          .mode = AudioSessionMode::kDefault,
                          .route_sharing_policy = RouteSharingPolicy::kDefault,
                          .resume_after_interruption = false,
                          .pause_on_route_loss = true};
  {
    auto player = harness.port->CreatePlayer(config, harness.recorder);
    ASSERT_TRUE(player.ok()) << player.status();
    EXPECT_EQ(harness.audio_calls.count, 1);
    EXPECT_EQ(harness.audio_calls.config, config.audio_session);
    EXPECT_EQ(harness.audio_calls.released, 0);
    AudioSessionSettings live = config.audio_session;
    live.resume_after_interruption = true;
    live.pause_on_route_loss = false;
    EXPECT_TRUE((*player)->SetAudioSessionSettings(live).ok());
    EXPECT_EQ(harness.audio_calls.policies,
              (std::vector<std::pair<bool, bool>>{{true, false}}));
  }
  EXPECT_EQ(harness.audio_calls.released, 1);
  harness.runner->RunPending();
}

TEST(ApplePortTest, AttachesNoAudioSessionToAVideoOnlyPlayer) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  auto player =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  EXPECT_EQ(harness.audio_calls.count, 0);
  EXPECT_TRUE((*player)->SetAudioSessionSettings({}).ok());
}

TEST(ApplePortTest, LogsAFailedAudioSessionAndStillCreatesThePlayer) {
  Harness harness;
  harness.audio_calls.failure = absl::UnavailableError("another app holds it");
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  auto player =
      harness.port->CreatePlayer(Harness::AudioVideoConfig(), harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  ASSERT_EQ(harness.logged.size(), 1U);
  EXPECT_EQ(harness.logged[0].first, LogLevel::kWarning);
  EXPECT_NE(harness.logged[0].second.find("another app holds it"),
            std::string::npos);
  EXPECT_TRUE((*player)->SetAudioSessionSettings({}).ok());
}

TEST(ApplePortTest, HoldsOnePlayerUntilItIsReleased) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  auto first =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  ASSERT_TRUE(first.ok()) << first.status();
  const auto second =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  EXPECT_EQ(second.status().code(), absl::StatusCode::kResourceExhausted);
  EXPECT_EQ(harness.calls.count, 1);
  first->reset();
  harness.runner->RunPending();
  const auto third =
      harness.port->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  EXPECT_TRUE(third.ok()) << third.status();
  EXPECT_EQ(harness.calls.count, 2);
}

TEST(ApplePortTest, ReportsWhatThePlayerCannotPresent) {
  Harness harness;
  ASSERT_TRUE(harness.port->SetControlTaskRunner(harness.runner).ok());
  PlayerConfig config = Harness::VideoConfig();
  config.output_mode = OutputMode::kTexture;
  const auto player = harness.port->CreatePlayer(config, harness.recorder);
  EXPECT_EQ(player.status().code(), absl::StatusCode::kUnimplemented);
}

TEST(ApplePortTest, ReportsASessionFactoryFailure) {
  ApplePortOptions options;
  options.session_factory = [](bool, bool) {
    return absl::StatusOr<std::unique_ptr<SampleBufferSession>>(
        absl::UnavailableError("no renderers"));
  };
  options.transport = std::make_shared<FakeTransport>();
  auto port = CreateApplePort(std::move(options));
  ASSERT_TRUE(port.ok());
  const auto runner = std::make_shared<ManualRunner>();
  ASSERT_TRUE((*port)->SetControlTaskRunner(runner).ok());
  const Harness harness;
  const auto player =
      (*port)->CreatePlayer(Harness::VideoConfig(), harness.recorder);
  EXPECT_EQ(player.status().code(), absl::StatusCode::kUnavailable);
}

TEST(ApplePortTest, DelegatesTheUrlPlayerToItsProvider) {
  Harness harness;
  EXPECT_TRUE(harness.port->GetUrlPlayerCapabilities().ok());
  EXPECT_EQ(harness.url_provider->capability_queries, 1);
  const auto player = harness.port->CreateUrlPlayer(UrlPlayerConfig{}, nullptr);
  EXPECT_EQ(player.status().code(), absl::StatusCode::kAborted);
  EXPECT_EQ(harness.url_provider->creations, 1);
}

class FixedCaptionDisplay final : public CaptionDisplaySource {
 public:
  [[nodiscard]] CaptionDisplay Read() const override { return display; }
  void Observe(std::function<void()> callback) override {
    changed = std::move(callback);
  }

  CaptionDisplay display = CaptionDisplay::kUnknown;
  std::function<void()> changed;
};

class RecordingCaptionObserver final : public CaptionPreferencesObserver {
 public:
  void OnCaptionPreferencesChanged(
      const CaptionPreferences& preferences) override {
    received.push_back(preferences);
  }

  std::vector<CaptionPreferences> received;
};

TEST(ApplePortTest, ReportsTheSystemCaptionPreference) {
  const auto display = std::make_shared<FixedCaptionDisplay>();
  ApplePortOptions options;
  options.caption_display = display;
  options.transport = std::make_shared<FakeTransport>();
  auto port = CreateApplePort(std::move(options));
  ASSERT_TRUE(port.ok());
  const auto observer = std::make_shared<RecordingCaptionObserver>();
  ASSERT_TRUE((*port)->SetCaptionPreferencesObserver(observer).ok());
  const auto before = (*port)->GetCaptionPreferences();
  ASSERT_TRUE(before.ok());
  EXPECT_FALSE(before->enabled);
  display->display = CaptionDisplay::kAlwaysOn;
  display->changed();
  ASSERT_EQ(observer->received.size(), 1U);
  EXPECT_EQ(observer->received[0].enabled, std::optional<bool>(true));
  const auto after = (*port)->GetCaptionPreferences();
  ASSERT_TRUE(after.ok());
  EXPECT_EQ(after->enabled, std::optional<bool>(true));
}

TEST(ApplePortTest, ForwardsLogsAndStoresObservers) {
  Harness harness;
  EXPECT_TRUE(harness.port->Log(LogLevel::kWarning, "slow start").ok());
  ASSERT_EQ(harness.logged.size(), 1U);
  EXPECT_EQ(harness.logged[0].first, LogLevel::kWarning);
  EXPECT_EQ(harness.logged[0].second, "slow start");
  EXPECT_TRUE(harness.port->SetCaptionPreferencesObserver(nullptr).ok());
  EXPECT_TRUE(harness.port->SetMemoryPressureObserver(nullptr).ok());
  EXPECT_TRUE(harness.port->GetCaptionPreferences().ok());
}

TEST(ApplePortTest, ReportsBudgetsAndPhysicalMemory) {
  ApplePortOptions options;
  options.transport = std::make_shared<FakeTransport>();
  options.buffer_budgets =
      BufferBudgets{.video_max_bytes = 1000, .audio_max_bytes = 200};
  auto port = CreateApplePort(std::move(options));
  ASSERT_TRUE(port.ok());
  EXPECT_EQ((*port)->GetBufferBudgets().video_max_bytes, 1000U);
  EXPECT_EQ((*port)->GetBufferBudgets().audio_max_bytes, 200U);
  const DeviceMemorySignals signals = (*port)->GetDeviceMemorySignals();
  ASSERT_TRUE(signals.total_memory_bytes.has_value());
  EXPECT_GT(signals.total_memory_bytes.value_or(0), 0U);
}

TEST(ApplePortTest, BuildsWithSystemDefaults) {
  auto port = CreateApplePort();
  ASSERT_TRUE(port.ok()) << port.status();
  EXPECT_TRUE((*port)->GetHttpTransport().ok());
  EXPECT_TRUE((*port)->GetUrlPlayerCapabilities().ok());
  EXPECT_TRUE((*port)->Log(LogLevel::kDebug, "system log").ok());
}

class AppTransport final : public HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request,
      std::shared_ptr<HttpTransportCallbacks> callbacks) override {
    static_cast<void>(request);
    static_cast<void>(callbacks);
    return absl::UnavailableError("not serving");
  }
  absl::Status Stop() override { return absl::OkStatus(); }
};

TEST(ApplePortTest, ARegisteredTransportReplacesUrlSessionAndTheUrlPlayer) {
  const auto transport = std::make_shared<AppTransport>();
  const auto port = CreateDefaultPort(false, std::nullopt, DisplayBox{},
                                      {.http_transport = transport});
  ASSERT_TRUE(port.ok()) << port.status();
  const auto used = (*port)->GetHttpTransport();
  ASSERT_TRUE(used.ok());
  EXPECT_EQ(*used, transport);
  const auto url_player = (*port)->GetUrlPlayerCapabilities();
  ASSERT_TRUE(url_player.ok());
  EXPECT_FALSE(url_player->supported);
}

TEST(ApplePortTest, TheDefaultPortUsesTheSystemCertificateStore) {
  const auto port = CreateDefaultPort(false, std::nullopt);
  EXPECT_TRUE(port.ok()) << port.status();
  const auto refused = CreateDefaultPort(false, std::string("/tmp/ca.pem"));
  EXPECT_EQ(refused.status().code(), absl::StatusCode::kInvalidArgument);
}

class SelectableProbe final : public PlatformProbe {
 public:
  [[nodiscard]] bool IsHardwareDecodeSupported(CodecId codec) const override {
    return codec != CodecId::kAv1 || av1_hardware;
  }
  [[nodiscard]] DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override {
    if (stream.codec == CodecId::kHevc && !hevc_available) {
      return DecodeSessionKind::kNone;
    }
    return DecodeSessionKind::kUnknown;
  }
  [[nodiscard]] int32_t MaximumOutputChannels() const override { return 2; }
  [[nodiscard]] bool EligibleForHdrPlayback() const override { return false; }

  bool av1_hardware = false;
  bool hevc_available = true;
};

class IdleDecoder final : public Decoder {
 public:
  absl::Status WriteSamples(SeekTicket ticket,
                            std::span<const EncodedSample> samples) override {
    static_cast<void>(ticket);
    static_cast<void>(samples);
    return absl::OkStatus();
  }
  absl::Status EndOfStream(SeekTicket ticket) override {
    static_cast<void>(ticket);
    return absl::OkStatus();
  }
  absl::Status Flush(SeekTicket ticket) override {
    static_cast<void>(ticket);
    return absl::OkStatus();
  }
  absl::Status Stop() override { return absl::OkStatus(); }
};

struct SoftwareHarness {
  explicit SoftwareHarness(std::optional<CodecId> bundled = CodecId::kAv1) {
    ApplePortOptions options;
    options.probe = probe;
    options.transport = std::make_shared<FakeTransport>();
    if (bundled.has_value()) {
      options.software_video = {
          .codecs = {*bundled},
          .factory = [this](const StreamConfig& config, SeekTicket ticket,
                            const std::shared_ptr<DecoderCallbacks>& callbacks)
              -> absl::StatusOr<std::unique_ptr<Decoder>> {
            static_cast<void>(ticket);
            static_cast<void>(callbacks);
            decoded.push_back(config.info.codec);
            return std::unique_ptr<Decoder>(std::make_unique<IdleDecoder>());
          }};
    }
    auto created = CreateApplePort(std::move(options));
    EXPECT_TRUE(created.ok()) << created.status();
    port = *std::move(created);
    EXPECT_TRUE(port->SetControlTaskRunner(runner).ok());
  }

  [[nodiscard]] static PlayerConfig Config(const std::string& clip) {
    PlayerConfig config;
    config.streams.push_back(
        {.info = LoadStream(clip, StreamType::kVideo, kVideo),
         .encryption_scheme = std::nullopt,
         .output_mode = OutputMode::kPunchOut});
    return config;
  }

  [[nodiscard]] bool Creates(const PlayerConfig& config) const {
    auto player = port->CreatePlayer(config, recorder);
    EXPECT_TRUE(player.ok()) << player.status();
    if (!player.ok()) {
      return false;
    }
    EXPECT_THAT(GetApplePlayerDisplayLayer(**player), Not(IsNull()));
    EXPECT_TRUE((*player)->Stop().ok());
    runner->RunPending();
    return true;
  }

  std::shared_ptr<SelectableProbe> probe = std::make_shared<SelectableProbe>();
  std::shared_ptr<ManualRunner> runner = std::make_shared<ManualRunner>();
  std::shared_ptr<Recorder> recorder = std::make_shared<Recorder>();
  std::vector<CodecId> decoded;
  std::unique_ptr<Port> port;
};

TEST(ApplePortSoftwareVideoTest, AnswersForTheBundledDecoder) {
  CapabilityRequest request;
  request.stream = LoadStream("av1_main.mp4", StreamType::kVideo, kVideo);
  const SoftwareHarness bundled;
  const auto answer = bundled.port->QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  EXPECT_TRUE(answer->supported);
  EXPECT_FALSE(answer->power_efficient);
  EXPECT_EQ(answer->preferred_output_mode, OutputMode::kPunchOut);
  EXPECT_FALSE(answer->output_modes.texture);
  EXPECT_TRUE(answer->output_modes.punch_out);
  const SoftwareHarness plain(std::nullopt);
  const auto refused = plain.port->QueryDecoding(request);
  ASSERT_TRUE(refused.ok());
  EXPECT_FALSE(refused->supported);
}

TEST(ApplePortSoftwareVideoTest, DecodesWhatTheSystemCannot) {
  const SoftwareHarness harness;
  ASSERT_TRUE(harness.Creates(SoftwareHarness::Config("av1_main.mp4")));
  EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kAv1));
  ASSERT_TRUE(
      harness.Creates(SoftwareHarness::Config("h264_high_bframes.mp4")));
  EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kAv1));
}

TEST(ApplePortSoftwareVideoTest, RefusesInPlaceChangesAcrossDecoderPaths) {
  SoftwareHarness harness(CodecId::kHevc);
  harness.probe->hevc_available = false;
  const PlayerConfig h264 = SoftwareHarness::Config("h264_high_bframes.mp4");
  const PlayerConfig hevc = SoftwareHarness::Config("hevc_main_bframes.mp4");
  const StreamConfig& from = h264.streams.front();
  const StreamConfig& to = hevc.streams.front();
  EXPECT_FALSE(ChangesInPlace(*harness.port, from, to));
  EXPECT_FALSE(ChangesInPlace(*harness.port, to, from));
  {
    const auto player = harness.port->CreatePlayer(h264, harness.recorder);
    ASSERT_TRUE(player.ok()) << player.status();
    EXPECT_THAT(harness.decoded, IsEmpty());
    EXPECT_FALSE(ChangesInPlace(*harness.port, from, to));
  }
  {
    const auto player = harness.port->CreatePlayer(hevc, harness.recorder);
    ASSERT_TRUE(player.ok()) << player.status();
    EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kHevc));
    EXPECT_FALSE(ChangesInPlace(*harness.port, to, from));
    EXPECT_TRUE(ChangesInPlace(*harness.port, to, to));
    harness.probe->hevc_available = true;
    EXPECT_FALSE(ChangesInPlace(*harness.port, to, from));
  }
}

TEST(ApplePortSoftwareVideoTest,
     RefusesAnInPlaceShapeChangeOnlyForTheBundledDecoder) {
  SoftwareHarness harness;
  const PlayerConfig av1 = SoftwareHarness::Config("av1_main.mp4");
  const PlayerConfig h264 = SoftwareHarness::Config("h264_high_bframes.mp4");
  for (const PlayerConfig* config : {&av1, &h264}) {
    const StreamConfig& from = config->streams.front();
    StreamConfig wide = from;
    std::get<VideoInfo>(wide.info.format).sample_aspect_ratio =
        Rational::Of(2, 1);
    const bool system = config == &h264;
    EXPECT_EQ(ChangesInPlace(*harness.port, from, wide), system);
    const auto player = harness.port->CreatePlayer(*config, harness.recorder);
    ASSERT_TRUE(player.ok()) << player.status();
    EXPECT_EQ(ChangesInPlace(*harness.port, from, wide), system);
    EXPECT_TRUE(ChangesInPlace(*harness.port, from, from));
  }
}

TEST(ApplePortSoftwareVideoTest, UsesTheLivePlayersHardwarePreference) {
  SoftwareHarness harness(CodecId::kHevc);
  const PlayerConfig h264 = SoftwareHarness::Config("h264_high_bframes.mp4");
  PlayerConfig hevc = SoftwareHarness::Config("hevc_main_bframes.mp4");
  hevc.decoder.prefer_hardware = HardwarePreference::kNever;
  const StreamConfig& from = hevc.streams.front();
  const StreamConfig& to = h264.streams.front();
  EXPECT_TRUE(ChangesInPlace(*harness.port, from, to));
  {
    const auto player = harness.port->CreatePlayer(hevc, harness.recorder);
    ASSERT_TRUE(player.ok()) << player.status();
    EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kHevc));
    EXPECT_FALSE(ChangesInPlace(*harness.port, from, to));
    EXPECT_TRUE(ChangesInPlace(*harness.port, from, from));
  }
  EXPECT_TRUE(ChangesInPlace(*harness.port, from, to));
}

void ExpectRefusedCrossPathWrite(const SoftwareHarness& harness,
                                 const PlayerConfig& source,
                                 const PlayerConfig& target) {
  const auto player = harness.port->CreatePlayer(source, harness.recorder);
  ASSERT_TRUE(player.ok()) << player.status();
  ASSERT_TRUE((*player)->SetPlaybackRate(1.0).ok());
  EncodedSample sample;
  sample.track_id = kVideo;
  sample.config_change =
      std::make_shared<const StreamInfo>(target.streams.front().info);
  sample.data = sample.config_change->codec == CodecId::kHevc
                    ? SharedBytes::Adopt({0, 0, 0, 2, 0x26, 0x01})
                    : SharedBytes::Adopt({0, 0, 0, 1, 0x65});
  sample.pts = {.value = 0, .time_base = Rational::Of(1, 30)};
  sample.dts = sample.pts;
  sample.duration = {.value = 1, .time_base = Rational::Of(1, 30)};
  sample.key_frame = true;
  EXPECT_EQ((*player)
                ->WriteSamples(source.initial_ticket, kVideo,
                               std::span<const EncodedSample>(&sample, 1))
                .code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_TRUE((*player)->EndOfStream(source.initial_ticket, kVideo).ok());
}

TEST(ApplePortSoftwareVideoTest,
     RefusesCrossPathWritesWithoutConsumingTheGrant) {
  const SoftwareHarness harness(CodecId::kHevc);
  harness.probe->hevc_available = false;
  const PlayerConfig h264 = SoftwareHarness::Config("h264_high_bframes.mp4");
  const PlayerConfig hevc = SoftwareHarness::Config("hevc_main_bframes.mp4");
  ExpectRefusedCrossPathWrite(harness, h264, hevc);
  ExpectRefusedCrossPathWrite(harness, hevc, h264);
}

TEST(ApplePortSoftwareVideoTest, LeavesAStreamTheSystemDecodesToTheSystem) {
  const SoftwareHarness harness;
  harness.probe->av1_hardware = true;
  ASSERT_TRUE(harness.Creates(SoftwareHarness::Config("av1_main.mp4")));
  EXPECT_THAT(harness.decoded, IsEmpty());
  PlayerConfig software = SoftwareHarness::Config("av1_main.mp4");
  software.decoder.prefer_hardware = HardwarePreference::kNever;
  ASSERT_TRUE(harness.Creates(software));
  EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kAv1));
  PlayerConfig h264 = SoftwareHarness::Config("h264_high_bframes.mp4");
  h264.decoder.prefer_hardware = HardwarePreference::kNever;
  ASSERT_TRUE(harness.Creates(h264));
  EXPECT_THAT(harness.decoded, ElementsAre(CodecId::kAv1));
}

TEST(ApplePortSoftwareVideoTest, ReportsADecoderThatCannotBeCreated) {
  ApplePortOptions options;
  options.probe = std::make_shared<SelectableProbe>();
  options.transport = std::make_shared<FakeTransport>();
  options.software_video = {
      .codecs = {CodecId::kAv1},
      .factory = [](const StreamConfig&, SeekTicket,
                    const std::shared_ptr<DecoderCallbacks>&)
          -> absl::StatusOr<std::unique_ptr<Decoder>> {
        return absl::ResourceExhaustedError("no decoder threads");
      }};
  auto port = CreateApplePort(std::move(options));
  ASSERT_TRUE(port.ok());
  ASSERT_TRUE(
      (*port)->SetControlTaskRunner(std::make_shared<ManualRunner>()).ok());
  const auto player = (*port)->CreatePlayer(
      SoftwareHarness::Config("av1_main.mp4"), std::make_shared<Recorder>());
  EXPECT_EQ(player.status().code(), absl::StatusCode::kResourceExhausted);
  const auto next =
      (*port)->CreatePlayer(SoftwareHarness::Config("h264_high_bframes.mp4"),
                            std::make_shared<Recorder>());
  EXPECT_TRUE(next.ok()) << next.status();
}

}
}
