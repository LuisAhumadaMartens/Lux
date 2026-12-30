#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_sample_source.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/live_timeline.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/player/events.h"
#include "umbra/player/linear_ad_playback.h"
#include "umbra/player/media_state.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player/port_access.h"

namespace umbra::player::test {
namespace {

using penumbra::MediaTime;
using penumbra::PlayerState;

constexpr double kPostRoll = std::numeric_limits<double>::infinity();

class ClientSidePlayerTest : public PlayerFixture {
 protected:
  void Start(const std::string& policy = "none", bool with_breaks = true) {
    Create();
    SetSrc("https://example.test/content.m3u8", 120000);
    source_->description.seekable_on_resume = true;
    Open();
    Preroll();
    StartPlayback();
    PortState(PlayerState::kPresenting);
    Do([&] {
      ASSERT_FALSE(player_->settings()
                       .Set("ads.seek.play_skipped_breaks", policy)
                       .has_value());
      if (with_breaks) {
        ASSERT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
      }
    });
  }

  std::shared_ptr<pipeline::test::SourceControl> Creative(
      std::string_view break_id = {}) {
    auto creative = std::make_shared<pipeline::test::SourceControl>();
    creative->description = source_->description;
    creative->description.duration = MediaTime::FromSeconds(10);
    source_factory_ = [creative](std::string_view) {
      return std::make_unique<pipeline::test::FakeSampleSource>(creative);
    };
    Do([&] {
      EXPECT_TRUE(internal::StartLinearAd(*player_, "ad.mp4", break_id));
    });
    return creative;
  }

  std::shared_ptr<pipeline::test::SourceControl> Prepared(
      const std::shared_ptr<int>& resolutions, std::string url = "ad.mp4") {
    auto creative = std::make_shared<pipeline::test::SourceControl>();
    creative->description = source_->description;
    creative->description.duration = MediaTime::FromSeconds(10);
    source_factory_ = [creative, resolutions](std::string_view) {
      ++*resolutions;
      return std::make_unique<pipeline::test::FakeSampleSource>(creative);
    };
    Do([&] { EXPECT_TRUE(internal::PrepareLinearAd(*player_, url)); });
    return creative;
  }

  static std::vector<ClientSideAdBreak> Breaks() {
    return {{.id = "post", .content_start = kPostRoll},
            {.id = "mid", .content_start = 30.0},
            {.id = "pre", .content_start = 0.0}};
  }

  void PlayTo(int64_t seconds) {
    Do([&] { Fake()->SetMediaTime(MediaTime::FromSeconds(seconds)); });
    Dispatch();
  }

  std::optional<std::string> BreakId() {
    std::optional<std::string> id;
    Do([&] {
      if (const auto ad_break = player_->current_ad_break()) {
        id = ad_break->id;
      }
    });
    return id;
  }

  std::vector<int64_t> SeekSeconds() {
    std::vector<int64_t> seconds;
    Do([&] {
      for (const MediaTime time : Fake()->Seeks()) {
        seconds.push_back(time.InMicroseconds() / 1'000'000);
      }
    });
    return seconds;
  }
};

TEST_F(ClientSidePlayerTest,
       PresentationClockFollowsTheOutputPastTheDeclaredDuration) {
  Start();
  PlayTo(12);
  const auto ad = Creative();
  Do([&] { ad->CompleteOpen(); });
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    const auto tail = MediaTime::FromMilliseconds(10040);
    Fake()->SetMediaTime(tail);
    const auto sample = internal::PollLinearAd(*player_);
    ASSERT_TRUE(sample.has_value());
    EXPECT_FALSE(sample->complete);
    EXPECT_EQ(sample->position, penumbra::TimeDelta::FromSeconds(10));
    EXPECT_EQ(internal::PresentationTime(*player_), tail);
    EXPECT_DOUBLE_EQ(player_->current_time(), 12.0);
    internal::EndLinearAd(*player_);
    const auto content_tail = MediaTime::FromMilliseconds(120040);
    Fake()->SetMediaTime(content_tail);
    EXPECT_EQ(internal::PresentationTime(*player_), content_tail);
    EXPECT_DOUBLE_EQ(player_->current_time(), 120.0);
  });
}

TEST_F(ClientSidePlayerTest,
       LinearAdUsesContentOutputAndRestoresSelectedTracks) {
  Start();
  Dispatch();
  Do([&] {
    EXPECT_TRUE(player_->SelectAudioTrack("audio-es"));
    EXPECT_TRUE(player_->SelectVideoTrack("video-high"));
  });
  PlayTo(12);
  int loads = 0;
  int ends = 0;
  Subscription load;
  Subscription ended;
  Do([&] {
    load = player_->AddEventListener<LoadStartEvent>(
        [&](const auto&) { ++loads; });
    ended = player_->AddEventListener<EndedEvent>([&](const auto&) { ++ends; });
  });

  const auto ad = Creative();
  EXPECT_EQ(port_.ActivePlayers(), 0U);
  Do([&] { ad->CompleteOpen(); });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    Fake()->SetMediaTime(MediaTime::FromSeconds(2));
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->position, penumbra::TimeDelta::FromSeconds(2));
    EXPECT_FALSE(state->complete);
    EXPECT_EQ(state->vast_error, 0);
    EXPECT_DOUBLE_EQ(player_->current_time(), 12.0);
    EXPECT_DOUBLE_EQ(player_->duration(), 120.0);
    EXPECT_EQ(player_->src(), "https://example.test/content.m3u8");
    EXPECT_FALSE(player_->SelectAudioTrack("audio-en"));
    EXPECT_FALSE(player_->SelectVideoTrack("video-low"));
    EXPECT_FALSE(player_->ClearVideoTrackSelection());
    internal::SetLinearAdPaused(*player_, true);
    EXPECT_TRUE(internal::PollLinearAd(*player_)->paused);
    internal::SetLinearAdPaused(*player_, false);
    EXPECT_FALSE(internal::PollLinearAd(*player_)->paused);
  });
  PortState(PlayerState::kEndOfStream);
  Do([&] {
    EXPECT_TRUE(internal::PollLinearAd(*player_)->complete);
    internal::EndLinearAd(*player_);
    EXPECT_FALSE(internal::PollLinearAd(*player_).has_value());
    EXPECT_FALSE(player_->paused());
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(12));
  });
  Dispatch();
  EXPECT_FALSE(source_->closed);
  EXPECT_TRUE(ad->closed);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  EXPECT_EQ(loads, 0);
  EXPECT_EQ(ends, 0);
  Do([&] {
    const auto tracks = player_->audio_tracks();
    ASSERT_EQ(tracks.size(), 2U);
    EXPECT_TRUE(tracks[1].enabled);
    const auto video = player_->video_tracks();
    ASSERT_EQ(video.size(), 2U);
    EXPECT_TRUE(video[1].selected);
    EXPECT_TRUE(player_->SelectAudioTrack("audio-en"));
    EXPECT_TRUE(player_->SelectVideoTrack("video-low"));
    EXPECT_TRUE(player_->ClearVideoTrackSelection());
  });
}

TEST_F(ClientSidePlayerTest, UnbufferedNonSeekableContentKeepsItsDecoder) {
  Create();
  SetSrc("live.ts");
  source_->Hold();
  Open();
  Do([&] {
    auto* before = Fake();
    EXPECT_FALSE(internal::StartLinearAd(*player_, "ad.mp4"));
    EXPECT_EQ(Fake(), before);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    EXPECT_FALSE(source_->closed);
    EXPECT_TRUE(source_->seeks.empty());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest,
       BufferedNonSeekableContentResumesWithoutSourceSeek) {
  Create();
  SetSrc("unindexed.mp4");
  Open();
  Preroll();
  StartPlayback();
  PortState(PlayerState::kPresenting);
  Do([&] { Fake()->SetMediaTime(MediaTime::FromMilliseconds(200)); });
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    internal::EndLinearAd(*player_);
    ASSERT_NE(Fake(), nullptr);
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromMilliseconds(200));
    EXPECT_TRUE(source_->seeks.empty());
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, ContentControlsDuringCreativeRetainSingleOutput) {
  Start();
  PlayTo(11);
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    auto* creative = Fake();
    player_->Pause();
    player_->Play({});
    EXPECT_FALSE(player_->set_current_time(20.0));
    EXPECT_FALSE(player_->FastSeek(18.0));
    EXPECT_FALSE(player_->SeekToContentTime(4.0));
    EXPECT_FALSE(player_->SeekToLive());
    EXPECT_EQ(creative, Fake());
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    EXPECT_DOUBLE_EQ(player_->current_time(), 11.0);
    EXPECT_TRUE(Fake()->Seeks().empty());
    internal::EndLinearAd(*player_);
    EXPECT_FALSE(player_->paused());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, ContentCanReplayAfterPostroll) {
  Start();
  PortState(PlayerState::kEndOfStream);
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    EXPECT_TRUE(player_->ended());
    internal::EndLinearAd(*player_);
    EXPECT_TRUE(player_->ended());
    player_->Play({});
    EXPECT_FALSE(player_->ended());
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::Zero());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, ACreativeAtAnUnusableUrlReportsVastError403) {
  Start();
  PlayTo(7);
  for (const base::ErrorCode code : {base::ErrorCode::kNetworkSchemeUnsupported,
                                     base::ErrorCode::kNetworkUrlInvalid,
                                     base::ErrorCode::kSourceTypeUnsupported}) {
    auto creative = std::make_shared<pipeline::test::SourceControl>();
    creative->rejection = base::ErrorDetail{code,
                                            base::ErrorCategory::kNetwork,
                                            base::ErrorSeverity::kFatal,
                                            false,
                                            {},
                                            nullptr};
    source_factory_ = [creative](std::string_view) {
      return std::make_unique<pipeline::test::FakeSampleSource>(creative);
    };
    Do([&] { EXPECT_TRUE(internal::StartLinearAd(*player_, "ad.mp4")); });
    Dispatch();
    Do([&] {
      const auto state = internal::PollLinearAd(*player_);
      ASSERT_TRUE(state.has_value());
      EXPECT_EQ(state->vast_error, 403);
      EXPECT_FALSE(player_->error().has_value());
      internal::EndLinearAd(*player_);
    });
  }
}

TEST_F(ClientSidePlayerTest, ExhaustedCreativeDecoderReturnsToContent) {
  Start();
  PlayTo(7);
  const auto ad = Creative();
  Do([&] {
    port_.FailNextCreate(absl::ResourceExhaustedError("decoder limit"));
    ad->CompleteOpen();
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->vast_error, 405);
    EXPECT_FALSE(player_->error().has_value());
    internal::EndLinearAd(*player_);
    ASSERT_NE(Fake(), nullptr);
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(7));
    EXPECT_FALSE(player_->paused());
  });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, PrerollDefersContentDecoderUntilCreativeStops) {
  Create();
  SetSrc("content.mp4");
  const auto ad = Creative();
  Open();
  EXPECT_EQ(port_.ActivePlayers(), 0U);
  Do([&] {
    ad->CompleteOpen();
    ASSERT_NE(Fake(), nullptr);
    Fake()->FailNextStops(1);
    internal::EndLinearAd(*player_);
    EXPECT_EQ(port_.PlayersCreated(), 1U);
  });
  env_.FastForwardBy(absl::Milliseconds(20));
  Do([&] {
    EXPECT_EQ(port_.PlayersCreated(), 2U);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    EXPECT_TRUE(player_->paused());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, EndingARecoveringCreativeWaitsForItsDecoder) {
  Start();
  PlayTo(7);
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    Fake()->FailNextStops(2);
    ASSERT_TRUE(
        Fake()
            ->ReportError({.status = absl::UnavailableError("lost output"),
                           .category = penumbra::PortErrorCategory::kOutput,
                           .recovery = penumbra::RecoveryHint::kRecreate})
            .ok());
  });
  EXPECT_EQ(port_.PlayersCreated(), 2U);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Do([&] { internal::EndLinearAd(*player_); });
  env_.FastForwardBy(absl::Milliseconds(10));
  EXPECT_EQ(port_.PlayersCreated(), 2U);
  env_.FastForwardBy(absl::Milliseconds(10));
  Do([&] {
    ASSERT_EQ(port_.PlayersCreated(), 3U);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    ASSERT_NE(Fake(), nullptr);
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(7));
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, PrerollRetainsContentMetadataUpdates) {
  Create();
  SetSrc("content.m3u8");
  const auto ad = Creative();
  source_->description.live = pipeline::LiveTimeline{};
  Open();
  Do([&] {
    ad->CompleteOpen();
    source_->description.audio_tracks.front().id = "new-audio";
    source_->description.video_tracks.front().id = "new-video";
    source_->sink->OnTracksChanged(source_->description.audio_tracks,
                                   source_->description.video_tracks);
    source_->sink->OnDurationChanged(MediaTime::FromSeconds(90));
    source_->sink->OnSeekableRangeChanged(pipeline::SeekableRange{
        .start = MediaTime::FromSeconds(3), .end = MediaTime::FromSeconds(87)});
    source_->sink->OnLiveTimelineChanged(std::nullopt);
    ASSERT_EQ(port_.PlayersCreated(), 1U);
    internal::EndLinearAd(*player_);
  });
  Dispatch();
  Do([&] {
    EXPECT_DOUBLE_EQ(player_->duration(), 90.0);
    const auto seekable = player_->seekable();
    ASSERT_EQ(seekable.length(), 1U);
    EXPECT_DOUBLE_EQ(seekable.start(0), 3.0);
    EXPECT_DOUBLE_EQ(seekable.end(0), 87.0);
    const auto audio = player_->audio_tracks();
    ASSERT_FALSE(audio.empty());
    EXPECT_EQ(audio.front().id, "new-audio");
    const auto video = player_->video_tracks();
    ASSERT_FALSE(video.empty());
    EXPECT_EQ(video.front().id, "new-video");
    EXPECT_EQ(port_.ActivePlayers(), 1U);
  });
}

TEST_F(ClientSidePlayerTest, NewContentLoadCancelsCreativeAndRestoration) {
  Start();
  const auto ad = Creative();
  Do([&] { ad->CompleteOpen(); });
  source_factory_ = {};
  SetSrc("replacement.mp4", 8000);
  Do([&] {
    EXPECT_FALSE(internal::PollLinearAd(*player_).has_value());
    internal::EndLinearAd(*player_);
  });
  Open();
  Do([&] {
    EXPECT_EQ(player_->src(), "replacement.mp4");
    EXPECT_DOUBLE_EQ(player_->duration(), 8.0);
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, PauseAndPlayReachTheCreative) {
  bool consume_playback_grant = false;
  options_.allow_playback = [this, &consume_playback_grant] {
    const bool allowed = allow_playback_;
    if (consume_playback_grant) {
      allow_playback_ = false;
    }
    return allowed;
  };
  Start();
  PlayTo(9);
  const auto ad = Creative();
  Do([&] { ad->CompleteOpen(); });
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    auto* creative = Fake();
    player_->Pause();
    EXPECT_TRUE(player_->paused());
    ASSERT_TRUE(internal::PollLinearAd(*player_).has_value());
    EXPECT_TRUE(internal::PollLinearAd(*player_)->paused);
    ASSERT_FALSE(creative->Rates().empty());
    EXPECT_DOUBLE_EQ(creative->Rates().back(), 0.0);
    allow_playback_ = false;
    player_->Play(
        [this](PlayResult result) { results_.push_back(std::move(result)); });
    const auto refused = internal::PollLinearAd(*player_);
    ASSERT_TRUE(refused.has_value());
    EXPECT_TRUE(refused->paused);
    EXPECT_EQ(refused->vast_error, 0);
    EXPECT_TRUE(player_->paused());

    allow_playback_ = true;
    consume_playback_grant = true;
    player_->Play({});
    EXPECT_FALSE(allow_playback_);
    EXPECT_FALSE(player_->paused());
    EXPECT_FALSE(internal::PollLinearAd(*player_)->paused);
    EXPECT_DOUBLE_EQ(creative->Rates().back(), 1.0);
    EXPECT_EQ(creative, Fake());
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    EXPECT_EQ(internal::PollLinearAd(*player_)->vast_error, 0);
    internal::EndLinearAd(*player_);
    EXPECT_FALSE(player_->paused());
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(9));
    EXPECT_FALSE(player_->error().has_value());
  });
  Dispatch();
  ASSERT_FALSE(results_.empty());
  EXPECT_EQ(results_.back().code, PlayResultCode::kNotAllowed);
}

TEST_F(ClientSidePlayerTest, VolumeAndMuteReachTheCreativeAndCarryBack) {
  Start();
  PlayTo(9);
  Do([&] {
    EXPECT_TRUE(player_->set_volume(0.5));
    player_->set_muted(true);
  });
  const auto ad = Creative();
  Do([&] { ad->CompleteOpen(); });
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    auto* creative = Fake();
    ASSERT_FALSE(creative->Volumes().empty());
    EXPECT_THAT(creative->Volumes(), testing::Each(0.0));
    player_->set_muted(false);
    EXPECT_DOUBLE_EQ(creative->Volumes().back(), 0.5);
    EXPECT_TRUE(player_->set_volume(0.25));
    EXPECT_DOUBLE_EQ(creative->Volumes().back(), 0.25);
    player_->set_muted(true);
    EXPECT_DOUBLE_EQ(creative->Volumes().back(), 0.0);
    internal::EndLinearAd(*player_);
  });
  Preroll();
  Do([&] {
    ASSERT_FALSE(Fake()->Volumes().empty());
    EXPECT_THAT(Fake()->Volumes(), testing::Each(0.0));
    player_->set_muted(false);
    EXPECT_DOUBLE_EQ(Fake()->Volumes().back(), 0.25);
  });
}

TEST_F(ClientSidePlayerTest, PausedPodKeepsItsNextCreativeHeld) {
  Start();
  PlayTo(9);
  const auto first = Creative("pod");
  Do([&] {
    first->CompleteOpen();
    player_->Pause();
  });
  const auto second = Creative("pod");
  Do([&] {
    second->CompleteOpen();
    ASSERT_TRUE(internal::PollLinearAd(*player_).has_value());
    EXPECT_TRUE(internal::PollLinearAd(*player_)->paused);
    EXPECT_EQ(internal::PollLinearAd(*player_)->vast_error, 0);
    player_->Play({});
    EXPECT_FALSE(internal::PollLinearAd(*player_)->paused);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    internal::EndLinearAd(*player_);
    EXPECT_FALSE(player_->paused());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(ClientSidePlayerTest, PlayDuringPostrollRestartsContentAfterCreative) {
  Start();
  PortState(PlayerState::kEndOfStream);
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    auto* creative = Fake();
    EXPECT_TRUE(player_->ended());
    player_->Play({});
    EXPECT_FALSE(player_->ended());
    EXPECT_EQ(creative, Fake());
    EXPECT_TRUE(Fake()->Seeks().empty());
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    const auto created = port_.PlayersCreated();
    internal::EndLinearAd(*player_);
    EXPECT_EQ(port_.PlayersCreated(), created + 1);
    ASSERT_NE(Fake(), nullptr);
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::Zero());
    EXPECT_FALSE(player_->paused());
    EXPECT_FALSE(player_->error().has_value());
  });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, CreativeWaitsForTheContentDecoderToStop) {
  Start();
  PlayTo(5);
  Do([&] { Fake()->FailNextStops(1); });
  const auto created = port_.PlayersCreated();
  const auto ad = Creative();
  Do([&] {
    ad->CompleteOpen();
    EXPECT_EQ(port_.PlayersCreated(), created);
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->vast_error, 0);
    EXPECT_FALSE(state->complete);
  });
  env_.FastForwardBy(absl::Milliseconds(20));
  Do([&] {
    EXPECT_EQ(port_.PlayersCreated(), created + 1);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    internal::EndLinearAd(*player_);
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(5));
    EXPECT_FALSE(player_->error().has_value());
  });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, NextPodCreativeWaitsForThePreviousOneToStop) {
  Start();
  PlayTo(5);
  const auto first = Creative("pod");
  Do([&] {
    first->CompleteOpen();
    Fake()->FailNextStops(1);
  });
  const auto created = port_.PlayersCreated();
  const auto second = Creative("pod");
  Do([&] {
    second->CompleteOpen();
    EXPECT_EQ(port_.PlayersCreated(), created);
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_EQ(player_->current_ad_break()->id, "pod");
  });
  env_.FastForwardBy(absl::Milliseconds(20));
  Do([&] {
    EXPECT_EQ(port_.PlayersCreated(), created + 1);
    EXPECT_EQ(port_.ActivePlayers(), 1U);
    internal::EndLinearAd(*player_);
    EXPECT_FALSE(player_->current_ad_break().has_value());
    ASSERT_FALSE(Fake()->Seeks().empty());
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(5));
    EXPECT_FALSE(player_->error().has_value());
  });
  Dispatch();
  EXPECT_TRUE(first->closed);
  EXPECT_TRUE(second->closed);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, BreaksAreListedInContentTimeOrder) {
  Start();
  Do([&] {
    const std::vector<AdBreakInfo> breaks = player_->ad_breaks();
    ASSERT_EQ(breaks.size(), 3U);
    EXPECT_EQ(breaks[0], (AdBreakInfo{.id = "pre",
                                      .start = 0.0,
                                      .end = 0.0,
                                      .content_start = 0.0,
                                      .content_resume = 0.0}));
    EXPECT_EQ(breaks[1], (AdBreakInfo{.id = "mid",
                                      .start = 30.0,
                                      .end = 30.0,
                                      .content_start = 30.0,
                                      .content_resume = 30.0}));
    EXPECT_EQ(breaks[2].id, "post");
    EXPECT_EQ(breaks[2].content_start, kPostRoll);
    EXPECT_DOUBLE_EQ(player_->duration(), 120.0);
  });
}

TEST_F(ClientSidePlayerTest, ContentTimeIsCurrentTime) {
  Start();
  PlayTo(45);
  Do([&] {
    EXPECT_DOUBLE_EQ(player_->current_time(), 45.0);
    EXPECT_DOUBLE_EQ(player_->content_time(), 45.0);
    EXPECT_FALSE(player_->current_ad_break().has_value());
    EXPECT_TRUE(std::isnan(player_->current_ad_break_time()));
  });
}

TEST_F(ClientSidePlayerTest, ReportedBreakIsTheCurrentBreak) {
  Start();
  PlayTo(30);
  Do([&] {
    player_->Pause();
    ASSERT_TRUE(player_->ReportClientSideAdBreak("mid", 4.5));
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 4.5);
    ASSERT_TRUE(player_->ReportClientSideAdBreak("mid", 9.0));
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 9.0);
    EXPECT_DOUBLE_EQ(player_->current_time(), 30.0);
    EXPECT_DOUBLE_EQ(player_->content_time(), 30.0);
  });
  EXPECT_EQ(BreakId(), "mid");
  Do([&] { player_->EndClientSideAdBreak(); });
  EXPECT_EQ(BreakId(), std::nullopt);
  Do([&] { EXPECT_TRUE(std::isnan(player_->current_ad_break_time())); });
}

TEST_F(ClientSidePlayerTest, ForwardSeekIsLeftToTheAdManager) {
  Start("last");
  PlayTo(10);
  Do([&] { EXPECT_TRUE(player_->set_current_time(70.0)); });
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{70}));
}

TEST_F(ClientSidePlayerTest, InvalidBreaksAndReportsAreRejected) {
  Start();
  Do([&] {
    EXPECT_FALSE(player_->SetClientSideAdBreaks(
        {{.id = "nan", .content_start = std::nan("")}}));
    EXPECT_FALSE(player_->SetClientSideAdBreaks(
        {{.id = "early", .content_start = -1.0}}));
    EXPECT_FALSE(player_->SetClientSideAdBreaks(
        {{.id = "twice", .content_start = 5.0},
         {.id = "twice", .content_start = 10.0}}));
    EXPECT_EQ(player_->ad_breaks().size(), 3U);
    EXPECT_FALSE(player_->ReportClientSideAdBreak("unknown", 1.0));
    EXPECT_FALSE(player_->ReportClientSideAdBreak("mid", -1.0));
    EXPECT_FALSE(player_->ReportClientSideAdBreak("mid", std::nan("")));
    EXPECT_FALSE(player_->current_ad_break().has_value());
  });
}

TEST_F(ClientSidePlayerTest, SettingBreaksEndsThePlayingBreak) {
  Start();
  Do([&] {
    ASSERT_TRUE(player_->ReportClientSideAdBreak("pre", 1.0));
    ASSERT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
    EXPECT_FALSE(player_->current_ad_break().has_value());
  });
}

TEST_F(ClientSidePlayerTest, ClientSideBreaksAreRefusedOnALoadOfAnotherModel) {
  Start("none", false);
  Do([&] {
    ASSERT_TRUE(player_->SetServerGuidedAdBreaks({{.id = "guided",
                                                   .content_start = 10.0,
                                                   .duration = 20.0,
                                                   .resume_offset = 0.0}}));
    ASSERT_EQ(player_->ad_breaks().size(), 1U);
    EXPECT_DOUBLE_EQ(player_->duration(), 100.0);
    EXPECT_FALSE(player_->SetClientSideAdBreaks(Breaks()));
    EXPECT_FALSE(player_->ReportClientSideAdBreak("mid", 2.0));
    EXPECT_FALSE(player_->SetStitchedAdBreaks(
        {{.id = "stitched", .start = 50.0, .duration = 5.0}}));
    ASSERT_EQ(player_->ad_breaks().size(), 1U);
    EXPECT_EQ(player_->ad_breaks().front().id, "guided");
    EXPECT_DOUBLE_EQ(player_->duration(), 100.0);
  });
}

TEST_F(ClientSidePlayerTest, AClientSideLoadRefusesTheOtherModels) {
  Start();
  Do([&] {
    ASSERT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
    EXPECT_EQ(player_->ad_breaks().size(), 3U);
    EXPECT_FALSE(player_->SetStitchedAdBreaks(
        {{.id = "stitched", .start = 50.0, .duration = 5.0}}));
    EXPECT_FALSE(player_->SetServerGuidedAdBreaks({{.id = "guided",
                                                    .content_start = 10.0,
                                                    .duration = 20.0,
                                                    .resume_offset = 0.0}}));
    EXPECT_EQ(player_->ad_breaks().size(), 3U);
    EXPECT_TRUE(player_->SetClientSideAdBreaks({}));
    EXPECT_TRUE(player_->ad_breaks().empty());
    EXPECT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
    EXPECT_EQ(player_->ad_breaks().size(), 3U);
  });
}

TEST_F(ClientSidePlayerTest, LoadingANewSourceClearsTheBreaks) {
  Start();
  Do([&] {
    ASSERT_TRUE(player_->ReportClientSideAdBreak("pre", 1.0));
    player_->Load();
    EXPECT_TRUE(player_->ad_breaks().empty());
    EXPECT_FALSE(player_->current_ad_break().has_value());
  });
}

TEST_F(ClientSidePlayerTest, LinearBreakReportsLeaveTheHostScheduleIntact) {
  Start();
  PlayTo(12);
  std::vector<AdBreakInfo> host_schedule;
  Do([&] {
    host_schedule = player_->ad_breaks();
    ASSERT_TRUE(player_->ReportClientSideAdBreak("mid", 3.0));
  });
  Creative("desktop");
  Do([&] {
    const auto active = player_->current_ad_break();
    ASSERT_TRUE(active.has_value());
    EXPECT_EQ(active->id, "desktop");
    EXPECT_DOUBLE_EQ(active->content_start, 12.0);
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 0.0);
    internal::SetLinearAdBreakElapsed(
        *player_, penumbra::TimeDelta::FromMilliseconds(1500));
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 1.5);
    ASSERT_TRUE(player_->ReportClientSideAdBreak("pre", 4.0));
    EXPECT_EQ(player_->ad_breaks(), host_schedule);
    internal::EndLinearAd(*player_);
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_EQ(player_->current_ad_break()->id, "pre");
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 4.0);
    EXPECT_EQ(player_->ad_breaks(), host_schedule);
  });
}

TEST_F(ClientSidePlayerTest,
       ReplacingContentDuringAnAdReleasesOnlyTheAdOutput) {
  Start();
  auto creative = Creative("desktop");
  Do([&] { creative->CompleteOpen(); });
  ASSERT_EQ(port_.PlayersCreated(), 2U);
  source_factory_ = {};
  SetSrc("next.mp4");
  EXPECT_EQ(port_.PlayersCreated(), 2U);
  EXPECT_TRUE(creative->closed);
  Do([&] {
    EXPECT_FALSE(player_->current_ad_break().has_value());
    EXPECT_TRUE(std::isnan(player_->current_ad_break_time()));
  });
  Open();
  EXPECT_EQ(port_.PlayersCreated(), 3U);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, PreparedAdOpensItsSourceAndLeavesTheOutput) {
  Start();
  PlayTo(12);
  const auto resolutions = std::make_shared<int>(0);
  penumbra::test::FakePlayer* content = nullptr;
  Do([&] {
    content = Fake();
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  const auto ad = Prepared(resolutions);
  Do([&] {
    const auto waiting = internal::PollPreparedLinearAd(*player_);
    ASSERT_TRUE(waiting.has_value());
    EXPECT_EQ(waiting->ready_state, ReadyState::kHaveNothing);
    EXPECT_TRUE(waiting->duration.is_unknown());
    EXPECT_EQ(waiting->vast_error, 0);
    ad->CompleteOpen();
  });
  Do([&] {
    const auto ready = internal::PollPreparedLinearAd(*player_);
    ASSERT_TRUE(ready.has_value());
    EXPECT_EQ(ready->ready_state, ReadyState::kHaveMetadata);
    EXPECT_EQ(ready->duration, MediaTime::FromSeconds(10));
    EXPECT_EQ(ready->position, penumbra::TimeDelta::Zero());
    EXPECT_TRUE(ready->paused);
    EXPECT_FALSE(ready->complete);
    EXPECT_FALSE(internal::PollLinearAd(*player_).has_value());
    EXPECT_FALSE(player_->current_ad_break().has_value());
    EXPECT_EQ(Fake(), content);
    EXPECT_FALSE(player_->paused());
    EXPECT_TRUE(ad->requests.empty());
    EXPECT_TRUE(internal::PrepareLinearAd(*player_, "ad.mp4"));
  });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  EXPECT_EQ(*resolutions, 1);
  EXPECT_FALSE(source_->closed);
}

TEST_F(ClientSidePlayerTest, StartAdoptsThePreparedAd) {
  Start();
  PlayTo(12);
  const auto resolutions = std::make_shared<int>(0);
  const auto ad = Prepared(resolutions);
  Do([&] {
    ad->CompleteOpen();
    EXPECT_TRUE(player_->set_volume(0.25));
    EXPECT_TRUE(internal::StartLinearAd(*player_, "ad.mp4", "mid"));
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  EXPECT_EQ(*resolutions, 1);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    Fake()->SetMediaTime(MediaTime::FromSeconds(3));
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->position, penumbra::TimeDelta::FromSeconds(3));
    EXPECT_EQ(state->duration, MediaTime::FromSeconds(10));
    EXPECT_GE(state->ready_state, ReadyState::kHaveMetadata);
    EXPECT_FALSE(state->paused);
    EXPECT_EQ(state->vast_error, 0);
    ASSERT_FALSE(Fake()->Volumes().empty());
    EXPECT_DOUBLE_EQ(Fake()->Volumes().back(), 0.25);
    EXPECT_DOUBLE_EQ(player_->current_time(), 12.0);
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_EQ(player_->current_ad_break()->id, "mid");
    internal::EndLinearAd(*player_);
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(12));
  });
  Dispatch();
  EXPECT_TRUE(ad->closed);
  EXPECT_FALSE(source_->closed);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, StartBeforeThePreparedSourceOpensStillPlays) {
  Start();
  PlayTo(5);
  const auto resolutions = std::make_shared<int>(0);
  const auto ad = Prepared(resolutions);
  Do([&] { EXPECT_TRUE(internal::StartLinearAd(*player_, "ad.mp4")); });
  EXPECT_EQ(port_.ActivePlayers(), 0U);
  Do([&] { ad->CompleteOpen(); });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  EXPECT_EQ(*resolutions, 1);
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->vast_error, 0);
    EXPECT_EQ(state->duration, MediaTime::FromSeconds(10));
    internal::EndLinearAd(*player_);
  });
}

TEST_F(ClientSidePlayerTest, AnotherUrlKeepsThePreparedAdForTheNextStart) {
  Start();
  PlayTo(5);
  const auto resolutions = std::make_shared<int>(0);
  const auto next = Prepared(resolutions, "second.mp4");
  Do([&] { next->CompleteOpen(); });
  const auto first = Creative("pod");
  Do([&] { first->CompleteOpen(); });
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    ASSERT_TRUE(internal::PollPreparedLinearAd(*player_).has_value());
    EXPECT_EQ(internal::PollPreparedLinearAd(*player_)->ready_state,
              ReadyState::kHaveMetadata);
    EXPECT_FALSE(next->closed);
  });
  PortState(PlayerState::kEndOfStream);
  const auto unused = std::make_shared<int>(0);
  source_factory_ = [unused](std::string_view) {
    ++*unused;
    return std::make_unique<pipeline::test::FakeSampleSource>(
        std::make_shared<pipeline::test::SourceControl>());
  };
  Do([&] {
    EXPECT_TRUE(internal::PollLinearAd(*player_)->complete);
    EXPECT_TRUE(internal::StartLinearAd(*player_, "second.mp4", "pod"));
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  Dispatch();
  EXPECT_TRUE(first->closed);
  EXPECT_FALSE(next->closed);
  EXPECT_EQ(*unused, 0);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_FALSE(state->complete);
    EXPECT_EQ(state->vast_error, 0);
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_EQ(player_->current_ad_break()->id, "pod");
    internal::EndLinearAd(*player_);
  });
}

TEST_F(ClientSidePlayerTest, PreparedAdReportsItsLoadFailure) {
  Start();
  PlayTo(5);
  auto creative = std::make_shared<pipeline::test::SourceControl>();
  creative->rejection = base::ErrorDetail{base::ErrorCode::kSourceNotFound,
                                          base::ErrorCategory::kNetwork,
                                          base::ErrorSeverity::kFatal,
                                          false,
                                          {},
                                          nullptr};
  source_factory_ = [creative](std::string_view) {
    return std::make_unique<pipeline::test::FakeSampleSource>(creative);
  };
  penumbra::test::FakePlayer* content = nullptr;
  Do([&] {
    content = Fake();
    EXPECT_TRUE(internal::PrepareLinearAd(*player_, "missing.mp4"));
  });
  Dispatch();
  Do([&] {
    const auto failed = internal::PollPreparedLinearAd(*player_);
    ASSERT_TRUE(failed.has_value());
    EXPECT_EQ(failed->vast_error, 401);
    EXPECT_EQ(failed->ready_state, ReadyState::kHaveNothing);
    EXPECT_FALSE(player_->error().has_value());
    EXPECT_EQ(Fake(), content);
    EXPECT_FALSE(player_->paused());
    EXPECT_TRUE(internal::StartLinearAd(*player_, "missing.mp4"));
  });
  Dispatch();
  Do([&] {
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->vast_error, 401);
    EXPECT_FALSE(player_->error().has_value());
    internal::EndLinearAd(*player_);
    EXPECT_EQ(Fake()->Seeks().back(), MediaTime::FromSeconds(5));
  });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
}

TEST_F(ClientSidePlayerTest, PreparedAdIsDiscardedOnRequestAndOnANewLoad) {
  Start();
  PlayTo(5);
  const auto resolutions = std::make_shared<int>(0);
  const auto first = Prepared(resolutions);
  Do([&] {
    first->CompleteOpen();
    EXPECT_FALSE(internal::PrepareLinearAd(*player_, ""));
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  Dispatch();
  EXPECT_TRUE(first->closed);
  const auto second = Prepared(resolutions, "other.mp4");
  const auto third = Prepared(resolutions, "third.mp4");
  Dispatch();
  EXPECT_TRUE(second->closed);
  EXPECT_FALSE(third->closed);
  Do([&] {
    internal::DiscardPreparedLinearAd(*player_);
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  Dispatch();
  EXPECT_TRUE(third->closed);
  const auto fourth = Prepared(resolutions, "fourth.mp4");
  Do([&] {
    ASSERT_TRUE(internal::PollPreparedLinearAd(*player_).has_value());
    player_->Load();
    EXPECT_FALSE(internal::PollPreparedLinearAd(*player_).has_value());
  });
  Dispatch();
  EXPECT_TRUE(fourth->closed);
  EXPECT_FALSE(player_->error().has_value());
}

TEST_F(ClientSidePlayerTest, PrerollCanBePreparedBeforeTheContentOpens) {
  Create();
  SetSrc("content.mp4");
  const std::shared_ptr<pipeline::test::SourceControl> content = source_;
  const auto resolutions = std::make_shared<int>(0);
  const auto ad = Prepared(resolutions);
  Do([&] {
    ad->CompleteOpen();
    ASSERT_TRUE(internal::PollPreparedLinearAd(*player_).has_value());
    EXPECT_EQ(internal::PollPreparedLinearAd(*player_)->ready_state,
              ReadyState::kHaveMetadata);
    EXPECT_TRUE(internal::StartLinearAd(*player_, "ad.mp4", "pre"));
  });
  EXPECT_EQ(*resolutions, 1);
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Preroll();
  PortState(PlayerState::kPresenting);
  Do([&] {
    const auto state = internal::PollLinearAd(*player_);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->vast_error, 0);
    EXPECT_EQ(state->duration, MediaTime::FromSeconds(10));
  });
  Do([&] { content->CompleteOpen(); });
  EXPECT_EQ(port_.ActivePlayers(), 1U);
  Do([&] { internal::EndLinearAd(*player_); });
  Dispatch();
  EXPECT_TRUE(ad->closed);
  EXPECT_FALSE(player_->error().has_value());
}

}
}
