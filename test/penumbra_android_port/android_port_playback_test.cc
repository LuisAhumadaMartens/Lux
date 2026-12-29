#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../penumbra_android_audio/fake_audio.h"
#include "../penumbra_android_video/fake_codec.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/android/android_port.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/android/video_sink.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/reference_player/decoder_blocklist.h"
#include "umbra/player/media_state.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings.h"
#include "umbra/player/text_track.h"

namespace penumbra::android {
namespace {

constexpr std::string_view kOrigin = "https://media.test/";
constexpr std::string_view kMediaPlaylist = "hls-fmp4.m3u8";
constexpr std::string_view kVariantPlaylist = "variant.m3u8";
constexpr std::string_view kAudioManifest = "audio.mpd";
constexpr std::string_view kVariantBody =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=200000,RESOLUTION=160x90,"
    "CODECS=\"avc1.4d400b,mp4a.40.2\"\n"
    "hls-fmp4.m3u8\n";
constexpr std::string_view kSubtitledManifest = "master.m3u8";
constexpr int kRounds = 200;

class PlaybackProbe final : public PlatformProbe {
 public:
  [[nodiscard]] absl::StatusOr<std::vector<DecoderDescription>> ListDecoders()
      const override {
    DecoderDescription video;
    video.name = "c2.android.avc.decoder";
    video.mime_type = "video/avc";
    video.software_only = true;
    DecoderDescription audio;
    audio.name = "c2.android.aac.decoder";
    audio.mime_type = "audio/mp4a-latm";
    audio.software_only = true;
    return std::vector<DecoderDescription>{video, audio};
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
};

class SystemCaptionSettings final : public CaptionSettingsSource {
 public:
  [[nodiscard]] absl::StatusOr<CaptionSettings> Read() const override {
    return settings;
  }

  void SetChangeListener(std::function<void()> listener) override {
    static_cast<void>(listener);
  }

  CaptionSettings settings;
};

class FixtureHandle final : public HttpRequestHandle {
 public:
  void Cancel() override {}
  absl::Status Pause() override { return absl::OkStatus(); }
  absl::Status Resume() override { return absl::OkStatus(); }
};

class FixtureTransport final : public HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request,
      std::shared_ptr<HttpTransportCallbacks> callbacks) override {
    pending_.push_back({.url = std::move(request.url),
                        .range = request.range,
                        .callbacks = std::move(callbacks)});
    return std::make_unique<FixtureHandle>();
  }

  absl::Status Stop() override { return absl::OkStatus(); }

  void ServeOne() {
    if (pending_.empty()) {
      return;
    }
    const Pending next = std::move(pending_.front());
    pending_.pop_front();
    std::vector<uint8_t> body = Read(next.url);
    const uint64_t total = body.size();
    HttpResponseHead head;
    head.status = total == 0 ? 404 : 200;
    head.final_url = next.url;
    if (next.range.has_value() && next.range->offset < total) {
      const uint64_t available = total - next.range->offset;
      const uint64_t length =
          std::min(next.range->length.value_or(available), available);
      const auto begin =
          body.begin() + static_cast<std::ptrdiff_t>(next.range->offset);
      body = {begin, begin + static_cast<std::ptrdiff_t>(length)};
      head.status = 206;
      head.headers.push_back(
          {.name = "Content-Range",
           .value = "bytes " + std::to_string(next.range->offset) + "-" +
                    std::to_string(next.range->offset + length - 1) + "/" +
                    std::to_string(total)});
    }
    const uint64_t size = body.size();
    head.headers.push_back(
        {.name = "Content-Length", .value = std::to_string(size)});
    static_cast<void>(next.callbacks->OnResponse(head));
    static_cast<void>(next.callbacks->OnChunk(
        {.data = SharedBytes::Adopt(std::move(body)), .arrival_time = {}}));
    HttpMetrics metrics;
    metrics.status = head.status;
    metrics.final_url = next.url;
    metrics.body_bytes = size;
    static_cast<void>(next.callbacks->OnComplete(metrics));
  }

 private:
  struct Pending {
    std::string url;
    std::optional<ByteRange> range;
    std::shared_ptr<HttpTransportCallbacks> callbacks;
  };

  static std::vector<uint8_t> Read(const std::string& url) {
    const std::string name = url.substr(url.rfind('/') + 1);
    if (name == kVariantPlaylist) {
      return {kVariantBody.begin(), kVariantBody.end()};
    }
    if (name == kAudioManifest) {
      std::string manifest = ReadText("dash.mpd");
      const size_t video = manifest.find("<AdaptationSet");
      const size_t audio = manifest.find("<AdaptationSet", video + 1);
      manifest.erase(video, audio - video);
      return {manifest.begin(), manifest.end()};
    }
    const std::string body = ReadText(name);
    return {body.begin(), body.end()};
  }

  static std::string ReadText(const std::string& name) {
    for (const std::string_view directory :
         {std::string_view(LUX_WEB_HLS_FIXTURE_DIR),
          std::string_view(LUX_APPLE_SAMPLE_FIXTURE_DIR)}) {
      std::ifstream file(std::string(directory) + "/" + name, std::ios::binary);
      if (file) {
        return {std::istreambuf_iterator<char>(file),
                std::istreambuf_iterator<char>()};
      }
    }
    return {};
  }

  std::deque<Pending> pending_;
};

class StoppedVsync final : public VsyncSource {
 public:
  absl::Status Start(Callback callback) override {
    static_cast<void>(callback);
    return absl::OkStatus();
  }
  void Stop() override {}
  [[nodiscard]] int64_t NowNanoseconds() const override { return 0; }
};

class AndroidPortPlaybackTest : public ::testing::Test {
 protected:
  void SetUp() override {
    AndroidPortDependencies dependencies;
    dependencies.probe = std::make_shared<PlaybackProbe>();
    dependencies.video_codecs = video_;
    dependencies.audio_codecs =
        std::make_shared<FakeAudioCodecPlatform>(audio_);
    dependencies.audio_tracks = std::make_shared<FakeTrackPlatform>(tracks_);
    dependencies.transport = transport_;
    dependencies.caption_settings = captions_;
    dependencies.vsync = [] {
      return absl::StatusOr<std::unique_ptr<VsyncSource>>(
          std::make_unique<StoppedVsync>());
    };
    dependencies.video_sequence = sequence_;
    dependencies.audio_sequence = sequence_;
    dependencies.audio_pacer = [state = pacer_] {
      return std::unique_ptr<AudioPacer>(std::make_unique<ManualPacer>(state));
    };
    auto port = CreateAndroidPort(std::move(dependencies));
    ASSERT_TRUE(port.ok()) << port.status();

    umbra::player::PlayerOptions options;
    options.post_task = [this](std::function<void()> task,
                               std::chrono::microseconds delay) {
      if (delay == std::chrono::microseconds::zero()) {
        tasks_.push_back(std::move(task));
      }
    };
    options.runs_on_sequence = [] { return true; };
    player_ = umbra::player::internal::PlayerAccess::CreateWithPort(
        std::move(options), *std::move(port));
    ASSERT_NE(player_, nullptr);
  }

  void TearDown() override {
    player_.reset();
    Drain();
  }

  void Drain() {
    while (!tasks_.empty()) {
      const std::function<void()> task = std::move(tasks_.front());
      tasks_.pop_front();
      task();
    }
    sequence_->Drain();
  }

  void OfferInputs(int32_t index) {
    if (!video_->codecs.empty()) {
      if (auto listener = video_->codecs.back()->listener.lock()) {
        listener->OnInputAvailable(0, index);
      }
    }
    if (auto listener = audio_->listener.lock()) {
      listener->OnInputAvailable(0, index);
    }
  }

  void Play(std::string_view name) {
    player_->SetVideoOutput(window_.data());
    player_->set_src(std::string(kOrigin) + std::string(name));
    player_->Play([](const auto& result) { static_cast<void>(result); });
    Run();
  }

  void Run() {
    for (int32_t round = 0; round < kRounds; ++round) {
      Drain();
      transport_->ServeOne();
      OfferInputs(round);
      player_->DispatchEvents();
    }
    Drain();
  }

  std::shared_ptr<FakePlatform> video_ = std::make_shared<FakePlatform>();
  std::shared_ptr<AudioCodecScript> audio_ =
      std::make_shared<AudioCodecScript>();
  std::shared_ptr<TrackScript> tracks_ = std::make_shared<TrackScript>();
  std::shared_ptr<PacerState> pacer_ = std::make_shared<PacerState>();
  std::shared_ptr<SystemCaptionSettings> captions_ =
      std::make_shared<SystemCaptionSettings>();
  std::shared_ptr<FixtureTransport> transport_ =
      std::make_shared<FixtureTransport>();
  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::deque<std::function<void()>> tasks_;
  std::unique_ptr<umbra::player::Player> player_;
  std::array<char, 8> window_{"surface"};
};

class AndroidPortMuxedPlaybackTest
    : public AndroidPortPlaybackTest,
      public ::testing::WithParamInterface<std::string_view> {};

TEST_P(AndroidPortMuxedPlaybackTest, FeedsBothDecoders) {
  Play(GetParam());

  const auto error = player_->error();
  ASSERT_FALSE(error.has_value()) << error->message();
  EXPECT_GE(player_->ready_state(), umbra::player::ReadyState::kHaveMetadata);
  ASSERT_EQ(video_->codecs.size(), 1U);
  EXPECT_EQ(video_->codecs.front()->surface, "surface");
  ASSERT_FALSE(video_->codecs.front()->inputs.empty());
  const std::span<const uint8_t> first =
      video_->codecs.front()->inputs.front().data;
  ASSERT_GE(first.size(), 4U);
  EXPECT_THAT(first.first(4), ::testing::ElementsAre(0, 0, 0, 1));
  EXPECT_EQ(audio_->created, 1);
  EXPECT_FALSE(audio_->queued.empty());
}

INSTANTIATE_TEST_SUITE_P(
    Playlists, AndroidPortMuxedPlaybackTest,
    ::testing::Values(kMediaPlaylist, kVariantPlaylist),
    [](const ::testing::TestParamInfo<std::string_view>& info) {
      return info.param == kMediaPlaylist ? "WithoutDeclaredCodecs"
                                          : "WithDeclaredCodecs";
    });

struct CaptionCase {
  std::string_view name;
  bool system_enabled;
  bool follow_system;
  umbra::player::TextTrackMode mode;
};

void PrintTo(const CaptionCase& value, std::ostream* stream) {
  *stream << value.name;
}

class AndroidPortCaptionSelectionTest
    : public AndroidPortPlaybackTest,
      public ::testing::WithParamInterface<CaptionCase> {};

TEST_P(AndroidPortCaptionSelectionTest, FollowsTheSystemOnlyWhenRequested) {
  captions_->settings.enabled = GetParam().system_enabled;
  umbra::player::Settings& settings = player_->settings();
  ASSERT_FALSE(
      settings.Set("text.follow_system_preference", GetParam().follow_system));
  ASSERT_FALSE(
      settings.Set("text.auto_select", std::string("preferred_language")));
  ASSERT_FALSE(settings.Set("tracks.audio.preferred_languages",
                            std::vector<std::string>{"en"}));

  player_->set_src(std::string(kOrigin) + std::string(kSubtitledManifest));
  Run();

  const auto error = player_->error();
  ASSERT_FALSE(error.has_value()) << error->message();
  EXPECT_GE(player_->ready_state(), umbra::player::ReadyState::kHaveMetadata);
  ASSERT_EQ(player_->text_tracks().length(), 1U);
  EXPECT_EQ(player_->text_tracks().item(0)->mode(), GetParam().mode);
}

INSTANTIATE_TEST_SUITE_P(
    Preferences, AndroidPortCaptionSelectionTest,
    ::testing::Values(
        CaptionCase{.name = "SystemOnWithoutTheOptIn",
                    .system_enabled = true,
                    .follow_system = false,
                    .mode = umbra::player::TextTrackMode::kDisabled},
        CaptionCase{.name = "SystemOnWithTheOptIn",
                    .system_enabled = true,
                    .follow_system = true,
                    .mode = umbra::player::TextTrackMode::kShowing},
        CaptionCase{.name = "SystemOffWithTheOptIn",
                    .system_enabled = false,
                    .follow_system = true,
                    .mode = umbra::player::TextTrackMode::kDisabled}),
    [](const ::testing::TestParamInfo<CaptionCase>& info) {
      return std::string(info.param.name);
    });

TEST_F(AndroidPortPlaybackTest, FeedsTheAudioDecoderOfAnAudioOnlyManifest) {
  Play(kAudioManifest);

  const auto error = player_->error();
  ASSERT_FALSE(error.has_value()) << error->message();
  EXPECT_GE(player_->ready_state(), umbra::player::ReadyState::kHaveMetadata);
  EXPECT_TRUE(video_->codecs.empty());
  EXPECT_EQ(audio_->created, 1);
  EXPECT_FALSE(audio_->queued.empty());
}

}
}
