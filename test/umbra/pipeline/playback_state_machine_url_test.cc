#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_port.h"
#include "fake_url_player.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/pipeline/media_events.h"
#include "umbra/pipeline/playback_state.h"
#include "umbra/pipeline/playback_state_machine.h"
#include "umbra/pipeline/url_player_emulation.h"
#include "umbra/pipeline/url_player_emulation_table.h"
#include "umbra/player/media_state.h"
#include "umbra/player/play_result.h"

namespace umbra::pipeline {
namespace {

using Names = std::vector<std::string>;
using penumbra::MediaTime;

constexpr std::string_view kUrl = "https://example.test/live/master.m3u8";

penumbra::test::FakeUrlMedia Vod() {
  penumbra::test::FakeUrlMedia media;
  media.audio_tracks = {{.id = "en",
                         .label = "English",
                         .language = "en",
                         .descriptive = false,
                         .selected = true},
                        {.id = "es",
                         .label = "Spanish",
                         .language = "es",
                         .descriptive = false,
                         .selected = false}};
  media.text_tracks = {{.id = "cc",
                        .label = "Captions",
                        .language = "en",
                        .descriptive = false,
                        .selected = false}};
  return media;
}

class UrlMachineTest : public ::testing::Test {
 protected:
  UrlMachineTest()
      : control_(std::make_shared<penumbra::test::RunnerAdapter>(
            env_.CreateSequencedTaskRunner(base::TaskPriority::kControl))),
        port_(control_) {
    config_.preroll_ms = 200;
    port_.UrlPlayers().SetCapabilities(
        penumbra::test::FullFakeUrlPlayerCapabilities());
    port_.UrlPlayers().Serve(std::string(kUrl), Vod());
  }

  void TearDown() override { Destroy(); }

  void Destroy() {
    Do([this] { machine_.reset(); });
  }

  void Do(std::function<void()> task) {
    ASSERT_TRUE(control_->PostTask(std::move(task), absl::ZeroDuration()).ok());
    env_.RunUntilIdle();
  }

  void Create() {
    Do([this] {
      machine_ =
          std::make_unique<PlaybackStateMachine>(port_, control_, config_);
    });
  }

  PlaybackStateMachine::UrlSource Source(std::string_view url = kUrl) {
    return {.url = std::string(url),
            .capabilities = capabilities_,
            .video_ceiling = std::nullopt,
            .allow_external_playback = false,
            .present_interstitials = false,
            .load_gaps = {}};
  }

  void LoadUrl(std::string_view url = kUrl) {
    Do([this, url] { machine_->LoadUrl(Source(url)); });
  }

  penumbra::test::FakeUrlPlayer* Fake() { return port_.UrlPlayers().Latest(); }

  void Advance(int64_t ms = 0) {
    Do([this, ms] {
      ASSERT_NE(Fake(), nullptr);
      ASSERT_TRUE(Fake()->Advance(absl::Milliseconds(ms)).ok());
    });
  }

  void Play() {
    Do([this] {
      machine_->Play([this](const player::PlayResult& result) {
        play_results_.push_back(result.code);
      });
    });
  }

  void Pause() {
    Do([this] { machine_->Pause(); });
  }

  void Seek(int64_t ms) {
    Do([this, ms] {
      EXPECT_TRUE(machine_->Seek(MediaTime::FromMilliseconds(ms)).ok());
    });
  }

  void ToReady() {
    Create();
    LoadUrl();
    Advance();
    Pull();
  }

  void ToPlaying() {
    ToReady();
    Play();
    Pull();
  }

  Names Pull() {
    Names names;
    pulled_.clear();
    for (auto& entry : machine_->Events().Drain()) {
      if (auto* event = std::get_if<MediaEvent>(&entry)) {
        names.emplace_back(MediaEventName(event->type));
        pulled_.push_back(*event);
      } else {
        auto& completion = std::get<PlayCompletion>(entry);
        if (completion.callback) {
          completion.callback(completion.result);
        }
      }
    }
    return names;
  }

  std::optional<base::ErrorCode> WarningCode() const {
    for (const MediaEvent& event : pulled_) {
      if (event.type == MediaEventType::kWarning && event.detail.has_value()) {
        return event.detail->code;
      }
    }
    return std::nullopt;
  }

  std::string WarningContext(const std::string& key) const {
    for (const MediaEvent& event : pulled_) {
      if (event.type == MediaEventType::kWarning && event.detail.has_value()) {
        const auto found = event.detail->context.find(key);
        return found == event.detail->context.end() ? std::string()
                                                    : found->second;
      }
    }
    return {};
  }

  template <typename Result>
  Result On(std::function<Result()> query) {
    std::optional<Result> result;
    Do([&result, &query] { result.emplace(query()); });
    return *std::move(result);
  }

  std::string SelectedAudio() {
    return On<std::string>([this] { return machine_->SelectedAudioTrackId(); });
  }

  int64_t TimeMs() {
    int64_t value = 0;
    Do([this, &value] { value = machine_->CurrentTime().InMicroseconds(); });
    return value / 1000;
  }

  base::TestTaskEnvironment env_;
  std::shared_ptr<penumbra::ControlTaskRunner> control_;
  penumbra::test::FakePort port_;
  PlaybackStateMachine::Config config_;
  penumbra::UrlPlayerCapabilities capabilities_ =
      penumbra::test::FullFakeUrlPlayerCapabilities();
  std::unique_ptr<PlaybackStateMachine> machine_;
  std::vector<MediaEvent> pulled_;
  std::vector<player::PlayResultCode> play_results_;
};

TEST_F(UrlMachineTest, LoadingCreatesAUrlPlayerForTheUrlWithItsClockHeld) {
  Create();
  LoadUrl();
  ASSERT_NE(Fake(), nullptr);
  EXPECT_EQ(Fake()->Config().url, kUrl);
  EXPECT_EQ(Fake()->Config().playback_rate, 0.0);
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
  EXPECT_TRUE(machine_->IsUrlPlayback());
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kLoading);
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveNothing);
  EXPECT_EQ(Pull(), Names({"loadstart"}));
}

TEST_F(UrlMachineTest, ReplacementUrlWaitsForCreativeToReleaseOutput) {
  Create();
  auto creative = std::make_shared<int>(0);
  Do([&] {
    machine_->LoadUrl(Source());
    machine_->AcquireOutput(creative);
  });
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  creative.reset();
  env_.FastForwardBy(absl::Milliseconds(20));
  ASSERT_EQ(port_.UrlPlayers().Created(), 1U);
  Advance();
  EXPECT_FALSE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
}

TEST_F(UrlMachineTest, TheFirstDescriptionGivesMetadataInSpecOrder) {
  Create();
  LoadUrl();
  Pull();
  Advance();
  EXPECT_EQ(Pull(), Names({"durationchange", "resize", "loadedmetadata",
                           "loadeddata", "canplay", "canplaythrough"}));
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
  EXPECT_EQ(machine_->GetDuration(), MediaTime::FromSeconds(10));
  EXPECT_EQ(machine_->GetState(), PlaybackState::kReady);
}

TEST_F(UrlMachineTest, ReadyIsNeverReportedAsFutureData) {
  Create();
  LoadUrl();
  Advance();
  EXPECT_NE(machine_->GetReadyState(), player::ReadyState::kHaveFutureData);
  Play();
  Advance(1000);
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
}

TEST_F(UrlMachineTest, ReadyBeforeTheDescriptionWaitsForTheDescription) {
  port_.UrlPlayers().SetFaults({.ready_before_description = true,
                                .presents_after_end = false,
                                .stale_ticket_after_seek = false,
                                .selects_without_feature = false});
  Create();
  LoadUrl();
  Pull();
  Advance();
  EXPECT_EQ(Pull(), Names({"durationchange", "resize", "loadedmetadata",
                           "loadeddata", "canplay", "canplaythrough"}));
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
}

TEST_F(UrlMachineTest, PlayStartsThePlatformClockAndFiresPlaying) {
  ToReady();
  Play();
  EXPECT_EQ(Pull(), Names({"play", "playing"}));
  EXPECT_EQ(play_results_,
            std::vector<player::PlayResultCode>({player::PlayResultCode::kOk}));
  EXPECT_EQ(Fake()->Rate(), 1.0);
  EXPECT_EQ(machine_->GetState(), PlaybackState::kPlaying);
}

TEST_F(UrlMachineTest, TheClockIsReadFromTheUrlPlayer) {
  ToPlaying();
  Advance(2500);
  EXPECT_EQ(TimeMs(), 2500);
}

TEST_F(UrlMachineTest, PausingHoldsThePlatformClock) {
  ToPlaying();
  Advance(1000);
  Pause();
  EXPECT_EQ(Pull(), Names({"timeupdate", "pause"}));
  EXPECT_EQ(Fake()->Rate(), 0.0);
  Advance(1000);
  EXPECT_EQ(TimeMs(), 1000);
}

TEST_F(UrlMachineTest, StarvingMapsToWaitingAndRecoveryToPlayingAgain) {
  ToPlaying();
  Do([this] { Fake()->StallLoading(true); });
  Advance(4000);
  Advance(1000);
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveCurrentData);
  EXPECT_EQ(Pull(), Names({"timeupdate", "waiting"}));
  EXPECT_EQ(machine_->GetState(), PlaybackState::kBuffering);
  Do([this] { Fake()->StallLoading(false); });
  Advance(1000);
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
  const Names recovered = Pull();
  EXPECT_NE(std::ranges::find(recovered, "canplay"), recovered.end());
  EXPECT_NE(std::ranges::find(recovered, "playing"), recovered.end());
  EXPECT_EQ(machine_->GetState(), PlaybackState::kPlaying);
}

TEST_F(UrlMachineTest, EndOfStreamEndsPlayback) {
  ToPlaying();
  Seek(9500);
  Advance();
  Pull();
  Advance(1000);
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "ended"), names.end());
  EXPECT_TRUE(machine_->IsEnded());
  EXPECT_TRUE(machine_->IsPaused());
  EXPECT_EQ(machine_->GetState(), PlaybackState::kEnded);
}

TEST_F(UrlMachineTest, LoopRestartsFromTheBeginningAtTheEnd) {
  ToPlaying();
  Do([this] { machine_->SetLoop(true); });
  Seek(9500);
  Advance();
  Pull();
  Advance(1000);
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "seeking"), names.end());
  EXPECT_FALSE(machine_->IsEnded());
  ASSERT_FALSE(Fake()->Seeks().empty());
  EXPECT_EQ(Fake()->Seeks().back(), MediaTime::Zero());
}

TEST_F(UrlMachineTest, ASeekIssuesTheNextTicketAndCompletesAtReady) {
  ToPlaying();
  Seek(4000);
  EXPECT_EQ(Pull(), Names({"seeking", "timeupdate", "waiting"}));
  EXPECT_TRUE(machine_->IsSeeking());
  ASSERT_EQ(Fake()->Seeks().size(), 1U);
  EXPECT_EQ(Fake()->Seeks()[0], MediaTime::FromSeconds(4));
  Advance();
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "seeked"), names.end());
  EXPECT_FALSE(machine_->IsSeeking());
  EXPECT_EQ(TimeMs(), 4000);
}

TEST_F(UrlMachineTest, AFastSeekUsesTheFastSeekOfThePlayer) {
  ToReady();
  Do([this] {
    EXPECT_TRUE(machine_->FastSeek(MediaTime::FromMilliseconds(5300)).ok());
  });
  ASSERT_EQ(Fake()->Seeks().size(), 1U);
  EXPECT_EQ(Fake()->Seeks()[0], MediaTime::FromSeconds(4));
  Advance();
  EXPECT_EQ(TimeMs(), 4000);
}

TEST_F(UrlMachineTest, AFastSeekIsAccurateWithoutTheFastSeekFeature) {
  capabilities_.features.fast_seek = false;
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.fast_seek = false;
  port_.UrlPlayers().SetCapabilities(declared);
  ToReady();
  Do([this] {
    EXPECT_TRUE(machine_->FastSeek(MediaTime::FromMilliseconds(5300)).ok());
  });
  ASSERT_EQ(Fake()->Seeks().size(), 1U);
  EXPECT_EQ(Fake()->Seeks()[0], MediaTime::FromMilliseconds(5300));
}

TEST_F(UrlMachineTest, ASeekBeforeTheDescriptionBecomesTheStartPosition) {
  Create();
  LoadUrl();
  Seek(3000);
  EXPECT_TRUE(Fake()->Seeks().empty());
  Advance();
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "seeking"), names.end());
  ASSERT_EQ(Fake()->Seeks().size(), 1U);
  EXPECT_EQ(Fake()->Seeks()[0], MediaTime::FromSeconds(3));
  Advance();
  EXPECT_EQ(TimeMs(), 3000);
}

TEST_F(UrlMachineTest, ASeekPastTheSeekableRangeIsClamped) {
  ToReady();
  Seek(60000);
  ASSERT_EQ(Fake()->Seeks().size(), 1U);
  EXPECT_EQ(Fake()->Seeks()[0], MediaTime::FromSeconds(10));
}

TEST_F(UrlMachineTest, PlaybackRateReachesThePlayerWhilePlaying) {
  ToPlaying();
  Do([this] { EXPECT_TRUE(machine_->SetPlaybackRate(1.5).ok()); });
  EXPECT_EQ(Fake()->Rate(), 1.5);
  EXPECT_EQ(Pull(), Names({"ratechange"}));
}

TEST_F(UrlMachineTest, ARateOutsideTheDeclaredRangeIsAGapAndPlaybackContinues) {
  ToPlaying();
  absl::Status status;
  Do([this, &status] { status = machine_->SetPlaybackRate(4.0); });
  EXPECT_EQ(status.code(), absl::StatusCode::kUnimplemented);
  EXPECT_EQ(machine_->GetPlaybackRate(), 1.0);
  EXPECT_EQ(Fake()->Rate(), 1.0);
  EXPECT_EQ(Pull(), Names({"warning"}));
  EXPECT_EQ(WarningCode(), base::ErrorCode::kUrlPlayerApiGap);
  EXPECT_EQ(WarningContext("member"), "playbackRate");
  EXPECT_EQ(WarningContext("gap"), "playback_rate_range");
  EXPECT_TRUE(machine_->GetError() == std::nullopt);
}

TEST_F(UrlMachineTest, ADefaultRateOutsideTheRangeIsClampedWithAGapWarning) {
  Create();
  Do([this] { ASSERT_TRUE(machine_->SetDefaultPlaybackRate(4.0).ok()); });
  LoadUrl();
  Advance();
  Pull();
  Play();
  EXPECT_EQ(Fake()->Rate(), 2.0);
  EXPECT_EQ(machine_->GetPlaybackRate(), 4.0);
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "warning"), names.end());
  EXPECT_EQ(WarningContext("gap"), "playback_rate_range");
  EXPECT_FALSE(machine_->GetError().has_value());
}

TEST_F(UrlMachineTest, TurningPitchPreservationOffNeedsThePitchControlFeature) {
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.pitch_control = false;
  capabilities_ = declared;
  port_.UrlPlayers().SetCapabilities(declared);
  ToReady();
  absl::Status status;
  Do([this, &status] { status = machine_->SetPreservesPitch(false); });
  EXPECT_EQ(status.code(), absl::StatusCode::kUnimplemented);
  EXPECT_TRUE(machine_->PreservesPitch());
  EXPECT_TRUE(Fake()->PreservesPitch());
  EXPECT_EQ(Pull(), Names({"warning"}));
  EXPECT_EQ(WarningContext("gap"), "preserves_pitch_off");
}

TEST_F(UrlMachineTest, PitchPreservationCanBeTurnedOffWithTheFeature) {
  ToReady();
  Do([this] { EXPECT_TRUE(machine_->SetPreservesPitch(false).ok()); });
  EXPECT_FALSE(Fake()->PreservesPitch());
}

TEST_F(UrlMachineTest, VolumeAndMuteReachThePlayer) {
  ToReady();
  Do([this] { EXPECT_TRUE(machine_->SetVolume(0.25).ok()); });
  EXPECT_EQ(Fake()->Volume(), 0.25);
  Do([this] { EXPECT_TRUE(machine_->SetMuted(true).ok()); });
  EXPECT_EQ(Fake()->Volume(), 0.0);
  Do([this] { EXPECT_TRUE(machine_->SetMuted(false).ok()); });
  EXPECT_EQ(Fake()->Volume(), 0.25);
}

TEST_F(UrlMachineTest, DisplaySettingsReachThePlayer) {
  ToReady();
  penumbra::DisplaySettings display;
  display.tone_mapping = penumbra::ToneMappingAlgorithm::kClip;
  Do([this, &display] { machine_->SetDisplaySettings(display); });
  ASSERT_EQ(Fake()->DisplayUpdates().size(), 1U);
  EXPECT_EQ(Fake()->DisplayUpdates()[0], display);
}

TEST_F(UrlMachineTest, SelectingAVideoTrackIsAlwaysAGap) {
  ToReady();
  bool selected = true;
  Do([this, &selected] { selected = machine_->SelectVideoTrack("video"); });
  EXPECT_FALSE(selected);
  EXPECT_EQ(Pull(), Names({"warning"}));
  EXPECT_EQ(WarningCode(), base::ErrorCode::kUrlPlayerApiGap);
  EXPECT_EQ(WarningContext("member"), "SelectVideoTrack");
  bool cleared = false;
  Do([this, &cleared] { cleared = machine_->ClearVideoTrackSelection(); });
  EXPECT_TRUE(cleared);
}

TEST_F(UrlMachineTest, AudioTracksComeFromThePlatformAndCanBeSelected) {
  ToReady();
  const auto& tracks = machine_->GetSourceDescription().audio_tracks;
  ASSERT_EQ(tracks.size(), 2U);
  EXPECT_EQ(tracks[0].id, "en");
  EXPECT_TRUE(tracks[0].enabled);
  EXPECT_EQ(SelectedAudio(), "en");
  bool selected = false;
  Do([this, &selected] { selected = machine_->SelectAudioTrack("es"); });
  EXPECT_TRUE(selected);
  Advance();
  EXPECT_EQ(SelectedAudio(), "es");
  EXPECT_TRUE(machine_->GetSourceDescription().audio_tracks[1].enabled);
}

TEST_F(UrlMachineTest, AudioTrackSelectionWithoutTheFeatureIsAGap) {
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.audio_selection = false;
  capabilities_ = declared;
  port_.UrlPlayers().SetCapabilities(declared);
  ToReady();
  bool selected = true;
  Do([this, &selected] { selected = machine_->SelectAudioTrack("es"); });
  EXPECT_FALSE(selected);
  EXPECT_EQ(Pull(), Names({"warning"}));
  EXPECT_EQ(WarningContext("gap"), "select_audio_track");
  EXPECT_EQ(SelectedAudio(), "en");
}

TEST_F(UrlMachineTest, TextTrackSelectionFollowsTheFeature) {
  ToReady();
  bool selected = false;
  Do([this, &selected] { selected = machine_->SelectTextTrack("cc"); });
  EXPECT_TRUE(selected);
  Advance();
  ASSERT_TRUE(machine_->GetUrlMediaDescription().has_value());
  EXPECT_TRUE(machine_->GetUrlMediaDescription()->text_tracks[0].selected);
}

TEST_F(UrlMachineTest, TextTrackSelectionWithoutTheFeatureIsAGap) {
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.text_selection = false;
  capabilities_ = declared;
  port_.UrlPlayers().SetCapabilities(declared);
  ToReady();
  bool selected = true;
  Do([this, &selected] { selected = machine_->SelectTextTrack("cc"); });
  EXPECT_FALSE(selected);
  EXPECT_EQ(Pull(), Names({"warning"}));
  EXPECT_EQ(WarningContext("gap"), "select_text_track");
}

TEST_F(UrlMachineTest, TheBufferedRangeIsThePlatformRangeHoldingThePlayhead) {
  ToReady();
  const auto buffered = machine_->GetBufferedRange();
  ASSERT_TRUE(buffered.has_value());
  EXPECT_EQ(buffered->start, MediaTime::Zero());
  EXPECT_EQ(buffered->end, MediaTime::FromSeconds(4));
  Seek(8000);
  EXPECT_FALSE(machine_->GetBufferedRange().has_value());
}

TEST_F(UrlMachineTest, BufferHistoryJoinsTouchingRangesUpToTheFirstGap) {
  ToReady();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->SetReportedBufferedRanges(
                {{.start = MediaTime::Zero(), .end = MediaTime::FromSeconds(2)},
                 {.start = MediaTime::FromSeconds(2),
                  .end = MediaTime::FromSeconds(4)},
                 {.start = MediaTime::FromSeconds(6),
                  .end = MediaTime::FromSeconds(8)}})
            .ok());
  });
  Do([this] {
    EXPECT_EQ(machine_->BufferAhead(), penumbra::TimeDelta::FromSeconds(4));
    ASSERT_TRUE(machine_->GetBufferedRange().has_value());
    EXPECT_EQ(machine_->GetBufferedRange()->end, MediaTime::FromSeconds(2));
  });
}

TEST_F(UrlMachineTest, TheSeekableRangeIsThePlatformRange) {
  ToReady();
  const auto range = machine_->GetSeekableRange();
  ASSERT_TRUE(range.has_value());
  EXPECT_EQ(range->start, MediaTime::Zero());
  EXPECT_EQ(range->end, MediaTime::FromSeconds(10));
}

TEST_F(UrlMachineTest, ProgressFollowsTheLoadedRangeGrowing) {
  ToPlaying();
  Advance(2000);
  env_.FastForwardBy(absl::Milliseconds(400));
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "progress"), names.end());
}

TEST_F(UrlMachineTest, AWallClockAnchorGivesDatesWithTheFeature) {
  auto media = Vod();
  media.zero_date_unix_micros = 1'700'000'000'000'000;
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  ToReady();
  const auto start = On<std::optional<absl::Time>>(
      [this] { return machine_->TimelineStartDate(); });
  ASSERT_TRUE(start.has_value());
  EXPECT_EQ(absl::ToUnixMicros(*start), 1'700'000'000'000'000);
  const auto later = On<std::optional<absl::Time>>(
      [this] { return machine_->DateAt(MediaTime::FromSeconds(2)); });
  ASSERT_TRUE(later.has_value());
  EXPECT_EQ(absl::ToUnixMicros(*later), 1'700'000'002'000'000);
}

TEST_F(UrlMachineTest, WithoutTheWallClockFeatureThereAreNoDates) {
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.wall_clock = false;
  capabilities_ = declared;
  port_.UrlPlayers().SetCapabilities(declared);
  auto media = Vod();
  media.zero_date_unix_micros = 1'700'000'000'000'000;
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  ToReady();
  EXPECT_FALSE(On<std::optional<absl::Time>>([this] {
                 return machine_->TimelineStartDate();
               }).has_value());
}

TEST_F(UrlMachineTest, ALiveStreamReportsInfiniteDurationAndTheLiveEdge) {
  auto media = Vod();
  media.live = true;
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  ToReady();
  EXPECT_FALSE(machine_->GetDuration().is_finite());
  Do([this] { EXPECT_TRUE(machine_->SeekToLive().ok()); });
  Advance();
  EXPECT_TRUE(machine_->IsAtLiveEdge());
  EXPECT_FALSE(machine_->TargetLatency().has_value());
  std::optional<penumbra::TimeDelta> latency;
  Do([this, &latency] { latency = machine_->LiveLatency(); });
  ASSERT_TRUE(latency.has_value());
  EXPECT_LE(latency->InMicroseconds(), 1000);
}

TEST_F(UrlMachineTest, LeavingTheLiveEdgeFiresALiveEdgeChange) {
  auto media = Vod();
  media.live = true;
  media.duration = penumbra::TimeDelta::FromSeconds(60);
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  ToReady();
  Do([this] { EXPECT_TRUE(machine_->SeekToLive().ok()); });
  Advance();
  Pull();
  Seek(10000);
  Advance();
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "liveedgechange"), names.end());
  EXPECT_FALSE(machine_->IsAtLiveEdge());
}

TEST_F(UrlMachineTest, AVodStreamIsNotLive) {
  ToReady();
  absl::Status status;
  Do([this, &status] { status = machine_->SeekToLive(); });
  EXPECT_EQ(status.code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_FALSE(On<std::optional<penumbra::TimeDelta>>([this] {
                 return machine_->LiveLatency();
               }).has_value());
}

TEST_F(UrlMachineTest, AFatalNetworkFailureBeforeTheDescriptionFailsTheLoad) {
  Create();
  LoadUrl("https://example.test/missing.m3u8");
  Pull();
  Advance();
  const Names names = Pull();
  EXPECT_EQ(names, Names({"error"}));
  ASSERT_TRUE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetError()->code, MediaErrorCode::kSrcNotSupported);
  EXPECT_EQ(machine_->GetError()->detail.code,
            base::ErrorCode::kSourceNotFound);
  EXPECT_EQ(machine_->GetState(), PlaybackState::kError);
}

TEST_F(UrlMachineTest, AFatalPortErrorWhilePlayingMapsThroughTheCatalogue) {
  ToPlaying();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::DeadlineExceededError("slow"),
                           .category = penumbra::PortErrorCategory::kNetwork,
                           .recovery = penumbra::RecoveryHint::kFatal})
            .ok());
  });
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "error"), names.end());
  ASSERT_TRUE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetError()->code, MediaErrorCode::kNetwork);
  EXPECT_EQ(machine_->GetError()->detail.code,
            base::ErrorCode::kNetworkTimeout);
}

TEST_F(UrlMachineTest, ASourceErrorMapsToTheManifestError) {
  ToPlaying();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::InvalidArgumentError("bad playlist"),
                           .category = penumbra::PortErrorCategory::kSource,
                           .recovery = penumbra::RecoveryHint::kFatal})
            .ok());
  });
  ASSERT_TRUE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetError()->detail.code,
            base::ErrorCode::kManifestInvalid);
}

TEST_F(UrlMachineTest, ARecreatableErrorRestartsThePlayerAtThePlayhead) {
  ToPlaying();
  Advance(3000);
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::UnavailableError("lost"),
                           .category = penumbra::PortErrorCategory::kNetwork,
                           .recovery = penumbra::RecoveryHint::kRecreate})
            .ok());
  });
  EXPECT_EQ(port_.UrlPlayers().Created(), 2U);
  EXPECT_EQ(port_.UrlPlayers().Active(), 1U);
  EXPECT_EQ(Fake()->Config().start_position, MediaTime::FromSeconds(3));
  EXPECT_FALSE(machine_->GetError().has_value());
  Advance();
  EXPECT_EQ(TimeMs(), 3000);
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveEnoughData);
}

TEST_F(UrlMachineTest, InterstitialReportsKeepThePrimaryClockDuringTheBreak) {
  auto media = Vod();
  media.interstitials = {{.id = "mid",
                          .start = MediaTime::FromSeconds(1),
                          .duration = penumbra::TimeDelta::FromSeconds(2),
                          .resume_offset = penumbra::TimeDelta::FromSeconds(1),
                          .restrict_skip = true,
                          .restrict_jump = false}};
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  struct Observed {
    std::vector<penumbra::UrlMediaDescription> reports;
    bool stopped = false;
  };
  auto observed = std::make_shared<Observed>();
  config_.on_url_interstitials =
      [observed](const penumbra::UrlMediaDescription* value) {
        if (value) {
          observed->reports.push_back(*value);
        } else {
          observed->stopped = true;
        }
      };
  Create();
  Do([this] {
    auto source = Source();
    source.present_interstitials = true;
    machine_->LoadUrl(std::move(source));
  });
  Advance();
  const auto& reports = observed->reports;
  ASSERT_FALSE(reports.empty());
  EXPECT_EQ(reports.front().interstitials, media.interstitials);
  EXPECT_FALSE(reports.front().active_interstitial_id);
  Play();
  Advance(1000);
  ASSERT_EQ(reports.back().active_interstitial_id, "mid");
  EXPECT_EQ(reports.back().interstitial_time, MediaTime::Zero());
  EXPECT_EQ(TimeMs(), 1000);
  Advance(750);
  EXPECT_EQ(reports.back().active_interstitial_id, "mid");
  EXPECT_EQ(reports.back().interstitial_time, MediaTime::FromMilliseconds(750));
  EXPECT_EQ(TimeMs(), 1000);
  Advance(1250);
  EXPECT_FALSE(reports.back().active_interstitial_id);
  EXPECT_TRUE(reports.back().interstitial_time.is_unknown());
  EXPECT_EQ(TimeMs(), 2000);
  Destroy();
  EXPECT_TRUE(observed->stopped);
}

TEST_F(UrlMachineTest, QueuedInterstitialReportsKeepEveryTransitionInOrder) {
  auto media = Vod();
  for (const auto& [id, start] :
       {std::pair{"first", 1}, std::pair{"second", 2}}) {
    media.interstitials.push_back(
        {.id = id,
         .start = MediaTime::FromSeconds(start),
         .duration = penumbra::TimeDelta::FromSeconds(1),
         .resume_offset = penumbra::TimeDelta::Zero(),
         .restrict_skip = false,
         .restrict_jump = false});
  }
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  using Report = std::pair<std::optional<std::string>, MediaTime>;
  auto states = std::make_shared<std::vector<Report>>();
  config_.on_url_interstitials =
      [states](const penumbra::UrlMediaDescription* value) {
        if (value) {
          states->emplace_back(value->active_interstitial_id,
                               value->interstitial_time);
        }
      };
  Create();
  Do([this] {
    auto source = Source();
    source.present_interstitials = true;
    machine_->LoadUrl(std::move(source));
  });
  Advance();
  Play();
  states->clear();
  Do([this] {
    machine_->Pause();
    machine_->Play({});
    ASSERT_TRUE(Fake()->Advance(absl::Milliseconds(3500)).ok());
  });
  EXPECT_EQ(*states, (std::vector<Report>{
                         {"first", MediaTime::Zero()},
                         {std::nullopt, MediaTime::Unknown()},
                         {"second", MediaTime::Zero()},
                         {"second", MediaTime::FromMilliseconds(500)}}));

  states->clear();
  Do([this] {
    ASSERT_TRUE(Fake()->Advance(absl::Milliseconds(100)).ok());
    ASSERT_TRUE(machine_->Seek(MediaTime::FromSeconds(7)).ok());
    ASSERT_TRUE(Fake()->Advance(absl::ZeroDuration()).ok());
  });
  EXPECT_EQ(*states,
            (std::vector<Report>{{std::nullopt, MediaTime::Unknown()}}));
  EXPECT_EQ(TimeMs(), 7000);
}

TEST_F(UrlMachineTest,
       InterstitialPresentationBelongsToTheLoadAcrossRecreation) {
  Create();
  Do([this] {
    auto source = Source();
    source.present_interstitials = true;
    machine_->LoadUrl(std::move(source));
  });
  ASSERT_NE(Fake(), nullptr);
  EXPECT_TRUE(Fake()->Config().present_interstitials);
  Advance();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::UnavailableError("lost"),
                           .category = penumbra::PortErrorCategory::kNetwork,
                           .recovery = penumbra::RecoveryHint::kRecreate})
            .ok());
  });
  ASSERT_EQ(port_.UrlPlayers().Created(), 2U);
  EXPECT_TRUE(Fake()->Config().present_interstitials);
  LoadUrl();
  ASSERT_EQ(port_.UrlPlayers().Created(), 3U);
  EXPECT_FALSE(Fake()->Config().present_interstitials);
}

TEST_F(UrlMachineTest, DeferredOutputRestoresTheLatestSeekPosition) {
  ToPlaying();
  Advance(3000);
  auto stopping = std::make_shared<int>(0);
  Do([&] {
    static_cast<void>(machine_->ReleaseOutput());
    machine_->AcquireOutput(stopping);
    ASSERT_TRUE(machine_->Seek(MediaTime::FromSeconds(7)).ok());
  });
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
  stopping.reset();
  env_.FastForwardBy(absl::Milliseconds(20));
  ASSERT_EQ(port_.UrlPlayers().Created(), 2U);
  EXPECT_EQ(Fake()->Config().start_position, MediaTime::FromSeconds(7));
  Advance();
  EXPECT_EQ(TimeMs(), 7000);
}

TEST_F(UrlMachineTest, RecreatingGivesUpAfterTheConfiguredAttempts) {
  config_.max_recreate_attempts = 1;
  ToPlaying();
  const auto fail = [this] {
    Do([this] {
      static_cast<void>(Fake()->ReportError(
          {.status = absl::UnavailableError("lost"),
           .category = penumbra::PortErrorCategory::kNetwork,
           .recovery = penumbra::RecoveryHint::kRecreate}));
    });
  };
  fail();
  EXPECT_FALSE(machine_->GetError().has_value());
  fail();
  ASSERT_TRUE(machine_->GetError().has_value());
}

TEST_F(UrlMachineTest, ALaterLoadReleasesTheUrlPlayer) {
  ToPlaying();
  EXPECT_EQ(port_.UrlPlayers().Active(), 1U);
  Do([this] { machine_->Load({}); });
  EXPECT_EQ(port_.UrlPlayers().Active(), 0U);
  EXPECT_FALSE(machine_->IsUrlPlayback());
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveNothing);
}

TEST_F(UrlMachineTest, LoadingAnotherUrlReplacesThePlayer) {
  ToPlaying();
  LoadUrl();
  EXPECT_EQ(port_.UrlPlayers().Created(), 2U);
  EXPECT_EQ(port_.UrlPlayers().Active(), 1U);
  EXPECT_TRUE(machine_->IsPaused());
  EXPECT_EQ(machine_->GetReadyState(), player::ReadyState::kHaveNothing);
}

TEST_F(UrlMachineTest, ShutdownStopsThePlayer) {
  ToPlaying();
  Do([this] { machine_->Shutdown(); });
  EXPECT_EQ(port_.UrlPlayers().Active(), 0U);
}

TEST_F(UrlMachineTest, PreloadNoneDefersCreatingThePlayerUntilPlay) {
  Create();
  Do([this] { machine_->SetPreload(player::Preload::kNone); });
  LoadUrl();
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  EXPECT_EQ(Pull(), Names({"loadstart", "suspend"}));
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kIdle);
  Play();
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
}

TEST_F(UrlMachineTest, AutoplayStartsOnceThePlayerIsReady) {
  Create();
  Do([this] { machine_->SetAutoplay(true); });
  LoadUrl();
  Advance();
  const Names names = Pull();
  EXPECT_NE(std::ranges::find(names, "play"), names.end());
  EXPECT_NE(std::ranges::find(names, "playing"), names.end());
  EXPECT_FALSE(machine_->IsPaused());
}

TEST_F(UrlMachineTest,
       APitchOffRequestBeforeTheLoadKeepsThePitchWithoutTheFeature) {
  auto declared = penumbra::test::FullFakeUrlPlayerCapabilities();
  declared.features.pitch_control = false;
  capabilities_ = declared;
  port_.UrlPlayers().SetCapabilities(declared);
  Create();
  Do([this] { EXPECT_TRUE(machine_->SetPreservesPitch(false).ok()); });
  LoadUrl();
  ASSERT_NE(Fake(), nullptr);
  EXPECT_FALSE(machine_->GetError().has_value());
  EXPECT_TRUE(Fake()->Config().preserves_pitch);
  EXPECT_EQ(Pull(), Names({"loadstart", "warning"}));
  EXPECT_EQ(WarningContext("gap"), "preserves_pitch_off");
}

TEST_F(UrlMachineTest, ARecreatedPlayerRestoresTheChosenAudioAndTextTracks) {
  ToPlaying();
  Do([this] {
    EXPECT_TRUE(machine_->SelectAudioTrack("es"));
    EXPECT_TRUE(machine_->SelectTextTrack("cc"));
  });
  Advance();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::UnavailableError("lost"),
                           .category = penumbra::PortErrorCategory::kNetwork,
                           .recovery = penumbra::RecoveryHint::kRecreate})
            .ok());
  });
  Advance();
  EXPECT_EQ(port_.UrlPlayers().Created(), 2U);
  EXPECT_EQ(SelectedAudio(), "es");
  ASSERT_TRUE(machine_->GetUrlMediaDescription().has_value());
  EXPECT_TRUE(machine_->GetUrlMediaDescription()->text_tracks[0].selected);
}

TEST_F(UrlMachineTest, ARecreatedPlayerKeepsTextTurnedOff) {
  auto media = Vod();
  media.text_tracks[0].selected = true;
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  ToPlaying();
  Do([this] { EXPECT_TRUE(machine_->SelectTextTrack("")); });
  Advance();
  Do([this] {
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::UnavailableError("lost"),
                           .category = penumbra::PortErrorCategory::kNetwork,
                           .recovery = penumbra::RecoveryHint::kRecreate})
            .ok());
  });
  Advance();
  EXPECT_EQ(port_.UrlPlayers().Created(), 2U);
  ASSERT_TRUE(machine_->GetUrlMediaDescription().has_value());
  EXPECT_FALSE(machine_->GetUrlMediaDescription()->text_tracks[0].selected);
}

TEST_F(UrlMachineTest, ATextChoiceMadeWithoutAPortPlayerAppliesToTheNext) {
  ToPlaying();
  std::weak_ptr<void> released;
  Do([this, &released] { released = machine_->ReleaseOutput(); });
  Do([this] { EXPECT_TRUE(machine_->SelectTextTrack("cc")); });
  Do([this, &released] { machine_->AcquireOutput(released); });
  Advance();
  EXPECT_EQ(port_.UrlPlayers().Created(), 2U);
  ASSERT_TRUE(machine_->GetUrlMediaDescription().has_value());
  EXPECT_TRUE(machine_->GetUrlMediaDescription()->text_tracks[0].selected);
}

TEST_F(UrlMachineTest, APortWithoutAUrlPlayerFailsTheLoadVisibly) {
  penumbra::test::FakePort bare(control_);
  std::unique_ptr<PlaybackStateMachine> machine;
  Do([&] {
    machine = std::make_unique<PlaybackStateMachine>(bare, control_, config_);
    machine->LoadUrl({.url = std::string(kUrl),
                      .capabilities = {},
                      .video_ceiling = std::nullopt,
                      .allow_external_playback = false,
                      .present_interstitials = false,
                      .load_gaps = {}});
  });
  ASSERT_TRUE(machine->GetError().has_value());
  EXPECT_EQ(machine->GetError()->code, MediaErrorCode::kSrcNotSupported);
  Do([&machine] { machine.reset(); });
}

TEST_F(UrlMachineTest, TheCreationConfigCarriesTheSessionSettings) {
  Create();
  Do([this] {
    EXPECT_TRUE(machine_->SetPlaybackRate(1.25).ok());
    EXPECT_TRUE(machine_->SetPreservesPitch(false).ok());
    machine_->LoadUrl(
        {.url = std::string(kUrl),
         .capabilities = capabilities_,
         .video_ceiling =
             penumbra::VideoCeiling{
                 .width = 1280, .height = 720, .frame_rate = {}, .bitrate = 0},
         .allow_external_playback = true,
         .present_interstitials = false,
         .load_gaps = {}});
  });
  ASSERT_NE(Fake(), nullptr);
  EXPECT_TRUE(Fake()->Config().allow_external_playback);
  EXPECT_FALSE(Fake()->Config().preserves_pitch);
  ASSERT_TRUE(Fake()->Config().video_ceiling.has_value());
  EXPECT_EQ(Fake()->Config().video_ceiling->height, 720);
}

TEST_F(UrlMachineTest, SettingGapsAreWarningsAfterLoadStart) {
  Create();
  Do([this] {
    PlaybackStateMachine::UrlSource source = Source();
    source.load_gaps.push_back(CheckUrlPlayerSetting("buffer.forward_goal_ms")
                                   .value_or(base::ErrorDetail{}));
    source.load_gaps.push_back(
        CheckUrlPlayerSetting("abr.enabled").value_or(base::ErrorDetail{}));
    machine_->LoadUrl(std::move(source));
  });
  const Names names = Pull();
  ASSERT_GE(names.size(), 3U);
  EXPECT_EQ(names[0], "loadstart");
  EXPECT_EQ(names[1], "warning");
  EXPECT_EQ(names[2], "warning");
  EXPECT_EQ(WarningCode(), base::ErrorCode::kUrlPlayerApiGap);
}

TEST_F(UrlMachineTest, AGapReportedBeforeLoadStartFollowsIt) {
  Create();
  Do([this] {
    machine_->LoadUrl(Source());
    machine_->ReportUrlGap(UrlPlayerGapDetail(UrlPlayerGap::kKeyStatusChange));
  });
  const Names names = Pull();
  ASSERT_GE(names.size(), 2U);
  EXPECT_EQ(names[0], "loadstart");
  EXPECT_EQ(names[1], "warning");
  EXPECT_EQ(std::ranges::count(names, "warning"), 1);
  EXPECT_EQ(WarningContext("member"), "keystatuschange");
}

TEST_F(UrlMachineTest, AGapIsReportedOncePerLoad) {
  ToReady();
  const base::ErrorDetail gap = CheckUrlPlayerSetting("buffer.forward_goal_ms")
                                    .value_or(base::ErrorDetail{});
  const base::ErrorDetail other =
      CheckUrlPlayerSetting("abr.enabled").value_or(base::ErrorDetail{});
  Do([this, &gap, &other] {
    machine_->ReportUrlGap(gap);
    machine_->ReportUrlGap(gap);
    machine_->ReportUrlGap(other);
  });
  EXPECT_EQ(std::ranges::count(Pull(), "warning"), 2);
  LoadUrl();
  Do([this, &gap] { machine_->ReportUrlGap(gap); });
  EXPECT_EQ(std::ranges::count(Pull(), "warning"), 1);
}

TEST_F(UrlMachineTest, AGapReportedWithoutAUrlSourceIsDropped) {
  Create();
  Do([this] {
    machine_->ReportUrlGap(UrlPlayerGapDetail(UrlPlayerGap::kDrmSessionUpdate));
  });
  LoadUrl();
  EXPECT_EQ(std::ranges::count(Pull(), "warning"), 0);
}

TEST_F(UrlMachineTest, FailLoadReportsTheErrorAfterLoadStart) {
  Create();
  Do([this] {
    machine_->FailLoad(UrlPlayerGapDetail(UrlPlayerGap::kUnhonouredSetting));
  });
  const Names names = Pull();
  ASSERT_GE(names.size(), 2U);
  EXPECT_EQ(names[0], "loadstart");
  EXPECT_EQ(names[1], "error");
  ASSERT_TRUE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetError()->code, MediaErrorCode::kSrcNotSupported);
  EXPECT_EQ(Fake(), nullptr);
}

TEST_F(UrlMachineTest, BoundsReachThePlayerAndSurviveRecreation) {
  Create();
  Do([this] {
    EXPECT_TRUE(
        machine_
            ->SetBounds(
                {.x = 10, .y = 20, .width = 640, .height = 360, .z_order = 2})
            .ok());
  });
  LoadUrl();
  ASSERT_NE(Fake(), nullptr);
  ASSERT_EQ(Fake()->Bounds().size(), 1U);
  EXPECT_EQ(Fake()->Bounds().back().width, 640);
  Do([this] {
    EXPECT_TRUE(
        machine_
            ->SetBounds({.x = 0, .y = 0, .width = 0, .height = 0, .z_order = 0})
            .ok());
  });
  ASSERT_EQ(Fake()->Bounds().size(), 2U);
  EXPECT_EQ(Fake()->Bounds().back().width, 0);
}

TEST_F(UrlMachineTest, NegativeBoundsAreRejected) {
  Create();
  Do([this] {
    EXPECT_EQ(machine_
                  ->SetBounds(
                      {.x = 0, .y = 0, .width = -1, .height = 10, .z_order = 0})
                  .code(),
              absl::StatusCode::kInvalidArgument);
  });
}

TEST_F(UrlMachineTest, ALoadedRangeThatCoversTheMediaEndsLoadingWithSuspend) {
  auto media = Vod();
  media.buffer_ahead = penumbra::TimeDelta::FromSeconds(20);
  port_.UrlPlayers().Serve(std::string(kUrl), media);
  Create();
  LoadUrl();
  Advance();
  const Names names = Pull();
  const auto progress = std::ranges::find(names, "progress");
  const auto suspend = std::ranges::find(names, "suspend");
  ASSERT_NE(progress, names.end());
  ASSERT_NE(suspend, names.end());
  EXPECT_LT(progress, suspend);
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kIdle);
  env_.FastForwardBy(absl::Seconds(30));
  const Names later = Pull();
  EXPECT_EQ(std::ranges::find(later, "stalled"), later.end());
}

TEST_F(UrlMachineTest, ALoadedRangeThatStopsGrowingSuspendsAndResumesOnGrowth) {
  ToReady();
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kLoading);
  env_.FastForwardBy(absl::Seconds(30));
  const Names names = Pull();
  EXPECT_EQ(std::ranges::count(names, "suspend"), 1);
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kIdle);
  Play();
  Advance(1000);
  EXPECT_EQ(machine_->GetNetworkState(), player::NetworkState::kLoading);
}

}
}
