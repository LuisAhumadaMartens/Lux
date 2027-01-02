#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_http_transport.h"
#include "fake_port.h"
#include "fake_stream_provider.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/reference_player/player.h"
#include "penumbra/reference_player/portable_audio_converter.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/base/tick_clock.h"
#include "umbra/base/url_redactor.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/source_router.h"
#include "umbra/player/tracks.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace umbra::player::test {
namespace {

constexpr int kSubtitleRenditions = 8;
constexpr int kSubtitleSegments = 60;
constexpr std::size_t kSamplesPerSegment = 50;
constexpr std::size_t kMediaSegments = 4;
constexpr uint32_t kFrameMs = 40;
constexpr int kStepMs = 10;
constexpr uint32_t kMuxedBytes = 16;
constexpr uint32_t kAlternateBytes = 17;
constexpr float kMuxedPcm = 0.25F;
constexpr float kAlternatePcm = -0.25F;
constexpr std::string_view kOrigin = "https://media.test/";

class ReplayOrigin {
 public:
  ReplayOrigin() {
    std::string master =
        "#EXTM3U\n#EXT-X-VERSION:7\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio\",NAME=\"Muxed\",DEFAULT=YES,"
        "AUTOSELECT=YES\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio\",NAME=\"Alternate\","
        "URI=\"alternate.m3u8\"\n";
    for (int index = 0; index < kSubtitleRenditions; ++index) {
      master += R"(#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="Text )" +
                std::to_string(index) + "\",URI=\"text" +
                std::to_string(index) + ".m3u8\"\n";
    }
    master +=
        "#EXT-X-STREAM-INF:BANDWIDTH=400000,RESOLUTION=160x90,"
        "CODECS=\"avc1.42c00a,mp4a.40.2\",AUDIO=\"audio\",SUBTITLES=\"subs\"\n"
        "https://media.test/muxed.m3u8\n";
    provider = std::make_shared<source::test::FakeStreamProvider>(
        demux::test::Bytes(master.begin(), master.end()), true, true, 4096);
    provider->SetSchemes({"https"});
    AddMedia("muxed", true);
    AddMedia("alternate", false);
  }

  void LoadText(const std::string& url,
                const internal::TextPayloadCallback& callback) {
    if (url.ends_with(".m3u8")) {
      playlists_.emplace_back(url, callback);
      return;
    }
    ++queued_text_;
    queue_.emplace_back([this, callback] {
      --queued_text_;
      callback(std::string("WEBVTT\n\n00:00:00.100 --> 00:00:00.300\nText\n"));
    });
  }

  void ReleaseSubtitlePlaylists() {
    for (const auto& [url, callback] : std::exchange(playlists_, {})) {
      std::string playlist = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n";
      for (int index = 0; index < kSubtitleSegments; ++index) {
        playlist +=
            "#EXTINF:2,\n" + url + "-" + std::to_string(index) + ".vtt\n";
      }
      callback(playlist + "#EXT-X-ENDLIST\n");
    }
  }

  void Step() {
    provider->StepAll();
    const auto& requests = transport->Requests();
    while (submitted_ < requests.size()) {
      const std::size_t index = submitted_++;
      queue_.emplace_back([this, index] {
        const auto& request = transport->Requests().at(index);
        if (request->cancelled) {
          return;
        }
        const auto body = media_.find(request->request.url);
        ASSERT_NE(body, media_.end()) << request->request.url;
        transport->Respond(index, 200, {});
        transport->Chunk(index, body->second);
        transport->Complete(index, 200, body->second.size());
      });
    }
    if (!queue_.empty()) {
      auto serve = std::move(queue_.front());
      queue_.pop_front();
      serve();
    }
  }

  [[nodiscard]] std::size_t PendingPlaylists() const {
    return playlists_.size();
  }
  [[nodiscard]] std::size_t QueuedText() const { return queued_text_; }

  std::shared_ptr<source::test::FakeStreamProvider> provider;
  std::shared_ptr<source::test::FakeHttpTransport> transport =
      std::make_shared<source::test::FakeHttpTransport>();

 private:
  void AddMedia(const std::string& name, bool muxed) {
    demux::test::TrackSpec audio;
    audio.id = 2;
    audio.samples.assign(
        kMediaSegments * kSamplesPerSegment,
        demux::test::MakeSample(muxed ? kMuxedBytes : kAlternateBytes, kFrameMs,
                                0, true));
    demux::test::FragmentedSpec spec;
    spec.tracks.push_back(std::move(audio));
    if (muxed) {
      demux::test::TrackSpec video;
      video.codec = demux::test::TestCodec::kAvc;
      video.samples.assign(kMediaSegments * kSamplesPerSegment,
                           demux::test::MakeSample(32, kFrameMs, 0, true));
      spec.tracks.insert(spec.tracks.begin(), std::move(video));
    }
    spec.fragments = kMediaSegments;
    spec.samples_per_fragment = kSamplesPerSegment;
    const auto file = demux::test::BuildFragmented(spec);
    const std::string prefix = std::string(kOrigin) + name;
    media_[prefix + "-init.mp4"] = {
        file.bytes.begin(),
        file.bytes.begin() + static_cast<std::ptrdiff_t>(file.init_size)};
    std::string playlist =
        "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:2\n"
        "#EXT-X-MAP:URI=\"" +
        name + "-init.mp4\"\n";
    for (std::size_t index = 0; index < kMediaSegments; ++index) {
      const std::string fragment = name + std::to_string(index) + ".m4s";
      const auto first = file.fragment_offsets.at(index);
      const auto end = index + 1 == kMediaSegments
                           ? file.bytes.size()
                           : file.fragment_offsets.at(index + 1);
      media_[std::string(kOrigin) + fragment] = {
          file.bytes.begin() + static_cast<std::ptrdiff_t>(first),
          file.bytes.begin() + static_cast<std::ptrdiff_t>(end)};
      playlist += "#EXTINF:2,\n" + fragment + "\n";
    }
    playlist += "#EXT-X-ENDLIST\n";
    media_[prefix + ".m3u8"] = {playlist.begin(), playlist.end()};
  }

  std::map<std::string, demux::test::Bytes> media_;
  std::vector<std::pair<std::string, internal::TextPayloadCallback>> playlists_;
  std::deque<std::function<void()>> queue_;
  std::size_t submitted_ = 0;
  std::size_t queued_text_ = 0;
};

struct DecodeState {
  penumbra::StreamInfo info;
  penumbra::SeekTicket ticket;
  std::shared_ptr<penumbra::DecoderCallbacks> callbacks;
  bool needs_grant = true;

  absl::Status Emit(decltype(penumbra::DecoderEvent::detail) output) {
    return callbacks->OnDecoded(
        {.ticket = ticket, .detail = std::move(output)});
  }
};

class ReplayDecoder final : public penumbra::Decoder {
 public:
  explicit ReplayDecoder(std::shared_ptr<DecodeState> state)
      : state_(std::move(state)) {}

  absl::Status WriteSamples(
      penumbra::SeekTicket ticket,
      std::span<const penumbra::EncodedSample> samples) override {
    EXPECT_EQ(ticket, state_->ticket);
    for (const auto& sample : samples) {
      const auto pts =
          penumbra::ToMediaTime(sample.pts, penumbra::Rounding::kNearest);
      if (!pts.has_value()) {
        return absl::InvalidArgumentError("missing replay timestamp");
      }
      const absl::Status status =
          state_->info.type() == penumbra::StreamType::kAudio
              ? EmitAudio(sample, *pts)
              : EmitVideo(*pts);
      if (!status.ok()) {
        return status;
      }
    }
    state_->needs_grant = true;
    return absl::OkStatus();
  }

  absl::Status EndOfStream(penumbra::SeekTicket ticket) override {
    EXPECT_EQ(ticket, state_->ticket);
    return state_->Emit(
        penumbra::StateChanged{.state = penumbra::PlayerState::kEndOfStream,
                               .track_id = state_->info.track_id});
  }

  absl::Status Flush(penumbra::SeekTicket ticket) override {
    state_->ticket = ticket;
    state_->needs_grant = true;
    return absl::OkStatus();
  }

  absl::Status Stop() override {
    state_->needs_grant = false;
    return absl::OkStatus();
  }

 private:
  absl::Status EmitAudio(const penumbra::EncodedSample& sample,
                         penumbra::MediaTime pts) {
    const auto& info = std::get<penumbra::AudioInfo>(state_->info.format);
    const int frames = info.sample_rate * static_cast<int>(kFrameMs) / 1000;
    const auto bytes = sample.data.span().size();
    EXPECT_TRUE(bytes == kMuxedBytes || bytes == kAlternateBytes);
    const auto sample_count = static_cast<std::size_t>(frames) *
                              static_cast<std::size_t>(info.channel_count);
    auto storage = std::make_shared<std::vector<float>>(
        sample_count, bytes == kAlternateBytes ? kAlternatePcm : kMuxedPcm);
    penumbra::DecodedAudioBuffer buffer;
    buffer.storage = storage;
    buffer.presentation_time = pts;
    buffer.sample_rate = info.sample_rate;
    buffer.channel_count = info.channel_count;
    buffer.format = penumbra::SampleFormat::kF32;
    buffer.frame_count = frames;
    buffer.planes[0] = reinterpret_cast<const uint8_t*>(storage->data());
    return state_->Emit(std::move(buffer));
  }

  absl::Status EmitVideo(penumbra::MediaTime pts) {
    auto storage = std::make_shared<std::array<uint8_t, 6>>();
    penumbra::DecodedVideoFrame frame;
    frame.storage = storage;
    frame.presentation_time = pts;
    frame.width = 2;
    frame.height = 2;
    frame.format = penumbra::PixelFormat::kI420;
    frame.planes = {{{.data = storage->data(), .stride = 2},
                     {.data = &(*storage)[4], .stride = 1},
                     {.data = &(*storage)[5], .stride = 1}}};
    return state_->Emit(std::move(frame));
  }

  std::shared_ptr<DecodeState> state_;
};

class ReplayPort final : public penumbra::test::FakePort,
                         public penumbra::PortableAudioConverterProvider {
 public:
  ReplayPort(std::shared_ptr<penumbra::ControlTaskRunner> runner,
             const base::TickClock& clock)
      : FakePort(runner), runner_(std::move(runner)), clock_(clock) {}

  absl::StatusOr<std::unique_ptr<penumbra::Player>> CreatePlayer(
      penumbra::PlayerConfig config,
      std::shared_ptr<penumbra::PlayerCallbacks> callbacks) override {
    penumbra::ReferencePlayerOptions options;
    options.audio_converter = this;
    return penumbra::CreateReferencePlayer(
        std::move(config), std::move(callbacks), *this, runner_,
        [this] {
          return absl::ToInt64Microseconds(clock_.NowTicks().SinceOrigin());
        },
        std::move(options));
  }

  absl::StatusOr<std::unique_ptr<penumbra::Decoder>> CreateDecoder(
      const penumbra::DecoderCandidate& candidate,
      penumbra::StreamConfig config, penumbra::SeekTicket ticket,
      std::shared_ptr<penumbra::DecoderCallbacks> callbacks) override {
    static_cast<void>(candidate);
    auto state = std::make_shared<DecodeState>(
        DecodeState{.info = std::move(config.info),
                    .ticket = ticket,
                    .callbacks = std::move(callbacks),
                    .needs_grant = true});
    decoders_.push_back(state);
    return std::make_unique<ReplayDecoder>(std::move(state));
  }

  absl::StatusOr<std::unique_ptr<penumbra::VideoSink>> CreateVideoSink(
      penumbra::OutputMode mode) override {
    static_cast<void>(mode);
    return std::make_unique<VideoTap>(video);
  }

  absl::StatusOr<std::unique_ptr<penumbra::AudioSink>> CreateAudioSink()
      override {
    return std::make_unique<AudioTap>(audio);
  }

  void GrantDecode() {
    for (const auto& weak : decoders_) {
      if (const auto state = weak.lock(); state && state->needs_grant) {
        state->needs_grant = false;
        EXPECT_TRUE(state
                        ->Emit(penumbra::NeedsData{
                            .track_id = state->info.track_id, .max_samples = 4})
                        .ok());
      }
    }
  }

  std::shared_ptr<penumbra::VideoFrameSource> video;
  std::shared_ptr<penumbra::AudioSource> audio;

 private:
  class VideoTap final : public penumbra::VideoSink {
   public:
    explicit VideoTap(std::shared_ptr<penumbra::VideoFrameSource>& source)
        : source_(source) {}
    absl::Status Start(
        std::shared_ptr<penumbra::VideoFrameSource> source) override {
      source_.get() = std::move(source);
      return absl::OkStatus();
    }
    absl::Status SetBounds(penumbra::OutputBounds bounds) override {
      static_cast<void>(bounds);
      return absl::OkStatus();
    }
    absl::Status Stop() override {
      source_.get().reset();
      return absl::OkStatus();
    }

   private:
    std::reference_wrapper<std::shared_ptr<penumbra::VideoFrameSource>> source_;
  };

  class AudioTap final : public penumbra::AudioSink {
   public:
    explicit AudioTap(std::shared_ptr<penumbra::AudioSource>& source)
        : source_(source) {}
    absl::Status Start(penumbra::AudioInfo format,
                       std::shared_ptr<penumbra::AudioSource> source) override {
      EXPECT_EQ(format.sample_rate, 44'100);
      EXPECT_EQ(format.channel_count, 2);
      EXPECT_EQ(format.sample_format, penumbra::SampleFormat::kF32);
      source_.get() = std::move(source);
      return absl::OkStatus();
    }
    [[nodiscard]] absl::StatusOr<penumbra::TimeDelta> GetOutputLatency()
        const override {
      return penumbra::TimeDelta::Zero();
    }
    absl::Status Stop() override {
      source_.get().reset();
      return absl::OkStatus();
    }

   private:
    std::reference_wrapper<std::shared_ptr<penumbra::AudioSource>> source_;
  };

  std::shared_ptr<penumbra::ControlTaskRunner> runner_;
  const base::TickClock& clock_;
  std::vector<std::weak_ptr<DecodeState>> decoders_;
};

class HlsAudioRoundTripTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto registry = std::make_shared<source::SchemeRegistry>();
    ASSERT_TRUE(registry->RegisterByteStream(origin_.provider).ok());
    auto redactor = std::make_shared<base::UrlRedactor>();
    auto resolver =
        std::make_shared<source::SourceResolver>(registry, redactor);
    internal::PlayerDependencies deps;
    deps.port = port_;
    deps.capabilities = port_;
    deps.factory = port_;
    deps.resolve_source = internal::CreateSourceResolver(
        resolver, runner_, origin_.transport, redactor,
        [this](const std::string& url, std::size_t,
               const internal::TextPayloadCallback& callback) {
          origin_.LoadText(url, callback);
        },
        port_);
    Run([this, &deps] {
      PlayerOptions options;
      options.headless = true;
      options.preroll_ms = 200;
      player_ = internal::PlayerAccess::Create(std::move(options), control_,
                                               std::move(deps));
      ASSERT_NE(player_, nullptr);
      for (const std::string_view key :
           {"buffer.start_threshold_ms", "buffer.rebuffer_threshold_ms"}) {
        EXPECT_FALSE(player_->settings().Set(key, int64_t{200}).has_value());
      }
      EXPECT_FALSE(player_->settings()
                       .Set("buffer.forward_goal_ms", int64_t{1000})
                       .has_value());
      player_->set_src("https://media.test/master.m3u8");
      player_->Play([](const PlayResult&) {});
    });
  }

  void TearDown() override {
    Run([this] { player_.reset(); });
  }

  void Run(std::function<void()> task) {
    ASSERT_TRUE(runner_->PostTask(std::move(task)));
    environment_.RunUntilIdle();
  }

  void Select(std::string_view label) {
    const auto tracks = player_->audio_tracks();
    const auto found = std::ranges::find(tracks, label, &AudioTrack::label);
    ASSERT_NE(found, tracks.end())
        << label << " among " << tracks.size() << " audio tracks";
    EXPECT_TRUE(player_->SelectAudioTrack(found->id));
  }

  bool ReadAudioMarker(float marker) {
    if (port_->audio == nullptr) {
      return false;
    }
    std::array<float, 882> pcm{};
    const auto bytes =
        std::span<uint8_t>(reinterpret_cast<uint8_t*>(pcm.data()), sizeof(pcm));
    static_cast<void>(port_->audio->Read(bytes));
    return std::ranges::find(pcm, marker) != pcm.end();
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_ =
      environment_.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::shared_ptr<penumbra::test::RunnerAdapter> control_ =
      std::make_shared<penumbra::test::RunnerAdapter>(runner_);
  std::shared_ptr<ReplayPort> port_ =
      std::make_shared<ReplayPort>(control_, environment_.clock());
  ReplayOrigin origin_;
  std::unique_ptr<Player> player_;
};

TEST_F(HlsAudioRoundTripTest,
       SubtitleBacklogLeavesVideoPlayingAcrossAudioSwitches) {
  std::optional<penumbra::MediaTime> last_frame;
  int last_wall = 0;
  int worst_wall = 0;
  int64_t worst_media_us = 0;
  double position = 0;
  int phase = 0;
  std::array<bool, 3> heard{};
  for (int wall = 0; wall < 12'000 && position < 7.5; wall += kStepMs) {
    environment_.FastForwardBy(absl::Milliseconds(kStepMs));
    ASSERT_NO_FATAL_FAILURE(Run([&] {
      origin_.Step();
      player_->DispatchEvents();
      const auto error = player_->error();
      ASSERT_FALSE(error.has_value()) << error->message();
      port_->GrantDecode();
      position = player_->current_time();
      heard.at(static_cast<std::size_t>(phase)) |=
          ReadAudioMarker(phase == 1 ? kAlternatePcm : kMuxedPcm);
      if (port_->video != nullptr) {
        auto frame = port_->video->TakeDueFrame(
            internal::PlayerAccess::PresentationTime(*player_));
        if (frame.has_value()) {
          if (last_frame.has_value()) {
            EXPECT_GT(frame->presentation_time, *last_frame);
            worst_media_us = std::max(
                worst_media_us,
                (frame->presentation_time - *last_frame).InMicroseconds());
            worst_wall = std::max(worst_wall, wall - last_wall);
          } else {
            EXPECT_LE(frame->presentation_time.InMicroseconds(), 500'000);
          }
          last_frame = frame->presentation_time;
          last_wall = wall;
        }
      }
      if (phase == 0 && position >= 1.2) {
        EXPECT_TRUE(heard[0]);
        EXPECT_TRUE(last_frame.has_value());
        EXPECT_EQ(origin_.PendingPlaylists(), kSubtitleRenditions);
        Select("Alternate");
        origin_.ReleaseSubtitlePlaylists();
        ++phase;
      } else if (phase == 1 && position >= 4.2) {
        EXPECT_TRUE(heard[1]);
        EXPECT_GT(origin_.QueuedText(), 0U);
        Select("Muxed");
        ++phase;
      }
    }));
  }
  EXPECT_EQ(phase, 2);
  EXPECT_EQ(heard, (std::array{true, true, true}));
  EXPECT_GE(position, 7.5);
  ASSERT_TRUE(last_frame.has_value());
  EXPECT_GE(last_frame->InMicroseconds(), 7'000'000);
  RecordProperty("max_video_media_gap_us", std::to_string(worst_media_us));
  RecordProperty("max_video_wall_gap_ms", worst_wall);
  EXPECT_LE(worst_media_us, 250'000);
  EXPECT_LE(worst_wall, 500);
}

}
}
