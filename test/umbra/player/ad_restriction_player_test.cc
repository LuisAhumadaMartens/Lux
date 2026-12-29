#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/player/events.h"
#include "umbra/player/player.h"

namespace umbra::player::test {
namespace {

using penumbra::MediaTime;
using penumbra::PlayerState;

class AdRestrictionPlayerTest : public PlayerFixture {
 protected:
  void Start(const std::string& policy = "last") {
    Create();
    SetSrc("https://example.test/stitched.m3u8", 120000);
    Open();
    Preroll();
    StartPlayback();
    PortState(PlayerState::kPresenting);
    Do([&] {
      ASSERT_FALSE(player_->settings()
                       .Set("ads.seek.play_skipped_breaks", policy)
                       .has_value());
      subscription_ = player_->AddAdRestrictionListener(
          [this](const AdRestriction& restriction) {
            received_.push_back(restriction);
          });
    });
  }

  void StartStitched(const std::vector<StitchedAdBreak>& breaks,
                     const std::string& policy = "last") {
    Start(policy);
    Do([&] { ASSERT_TRUE(player_->SetStitchedAdBreaks(breaks)); });
  }

  void FinishSeek() {
    Grant(kVideoTrack);
    Grant(kAudioTrack);
    PortState(PlayerState::kReady);
    PortState(PlayerState::kPresenting);
    Dispatch();
  }

  void PlayTo(int64_t seconds) {
    Do([&] { Fake()->SetMediaTime(MediaTime::FromSeconds(seconds)); });
    Dispatch();
  }

  bool Seek(double seconds) {
    bool accepted = false;
    Do([&] { accepted = player_->set_current_time(seconds); });
    return accepted;
  }

  bool SetRate(double rate) {
    bool accepted = false;
    Do([&] { accepted = player_->set_playback_rate(rate); });
    return accepted;
  }

  double Rate() {
    double rate = 0.0;
    Do([&] { rate = player_->playback_rate(); });
    return rate;
  }

  double Now() {
    double now = 0.0;
    Do([&] { now = player_->current_time(); });
    return now;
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

  static std::vector<StitchedAdBreak> SkipRestricted() {
    return {{.id = "a",
             .start = 20.0,
             .duration = 10.0,
             .restrict_skip = true,
             .restrict_jump = false}};
  }

  std::vector<AdRestriction> received_;
  Subscription subscription_;
};

TEST_F(AdRestrictionPlayerTest, ASkipRestrictedBreakRejectsForwardSeeks) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  EXPECT_FALSE(Seek(28.0));
  EXPECT_FALSE(Seek(90.0));
  EXPECT_DOUBLE_EQ(Now(), 25.0);
  EXPECT_TRUE(SeekSeconds().empty());
  Dispatch();
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_EQ(received_[0].kind, AdRestrictionKind::kSeek);
  EXPECT_EQ(received_[0].break_id, "a");
  EXPECT_DOUBLE_EQ(received_[0].requested, 28.0);
  EXPECT_DOUBLE_EQ(received_[1].requested, 90.0);
}

TEST_F(AdRestrictionPlayerTest, AFastSeekForwardIsRejectedToo) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  Do([&] { EXPECT_FALSE(player_->FastSeek(40.0)); });
  Dispatch();
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_[0].kind, AdRestrictionKind::kSeek);
}

TEST_F(AdRestrictionPlayerTest, BackwardSeeksStayAllowedDuringTheBreak) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  EXPECT_TRUE(Seek(21.0));
  EXPECT_TRUE(Seek(5.0));
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, SeeksOutsideTheBreakAreNotRestricted) {
  StartStitched(SkipRestricted());
  PlayTo(35);
  EXPECT_TRUE(Seek(80.0));
  PlayTo(10);
  EXPECT_TRUE(Seek(15.0));
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, ASkipRestrictedBreakRejectsRatesAboveOne) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  EXPECT_FALSE(SetRate(2.0));
  EXPECT_DOUBLE_EQ(Rate(), 1.0);
  EXPECT_TRUE(SetRate(0.5));
  EXPECT_TRUE(SetRate(1.0));
  Dispatch();
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_[0].kind, AdRestrictionKind::kPlaybackRate);
  EXPECT_EQ(received_[0].break_id, "a");
  EXPECT_DOUBLE_EQ(received_[0].requested, 2.0);
}

TEST_F(AdRestrictionPlayerTest, AFasterRateDropsToOneForTheBreakAndReturns) {
  StartStitched(SkipRestricted());
  PlayTo(10);
  EXPECT_TRUE(SetRate(2.0));
  PlayTo(25);
  EXPECT_DOUBLE_EQ(Rate(), 1.0);
  PlayTo(31);
  EXPECT_DOUBLE_EQ(Rate(), 2.0);
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, ARateChosenDuringTheBreakIsKeptAfterIt) {
  StartStitched(SkipRestricted());
  PlayTo(10);
  EXPECT_TRUE(SetRate(2.0));
  PlayTo(25);
  EXPECT_TRUE(SetRate(0.5));
  PlayTo(31);
  EXPECT_DOUBLE_EQ(Rate(), 0.5);
}

TEST_F(AdRestrictionPlayerTest, UnrestrictedBreaksAllowSeeksAndRates) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = false}});
  PlayTo(25);
  EXPECT_TRUE(SetRate(2.0));
  EXPECT_TRUE(Seek(80.0));
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, AJumpRestrictedBreakPlaysWhenThePolicySkipsIt) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = true},
                 {.id = "b",
                  .start = 50.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = false}},
                "none");
  EXPECT_TRUE(Seek(80.0));
  EXPECT_DOUBLE_EQ(Now(), 20.0);
  FinishSeek();
  PlayTo(30);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20, 80}));
}

TEST_F(AdRestrictionPlayerTest, AStartupSeekPlaysAJumpRestrictedBreakFirst) {
  Create();
  SetSrc("https://example.test/stitched.m3u8", 120000);
  Do([&] {
    ASSERT_FALSE(player_->settings()
                     .Set("ads.seek.play_skipped_breaks", std::string("none"))
                     .has_value());
    ASSERT_TRUE(player_->SetStitchedAdBreaks({{.id = "a",
                                               .start = 20.0,
                                               .duration = 10.0,
                                               .restrict_skip = false,
                                               .restrict_jump = true},
                                              {.id = "b",
                                               .start = 50.0,
                                               .duration = 10.0,
                                               .restrict_skip = false,
                                               .restrict_jump = false}}));
    EXPECT_TRUE(player_->set_current_time(80.0));
    EXPECT_DOUBLE_EQ(player_->current_time(), 80.0);
  });
  Open();
  EXPECT_DOUBLE_EQ(Now(), 20.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20}));
  StartPlayback();
  FinishSeek();
  PlayTo(30);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20, 80}));
}

TEST_F(AdRestrictionPlayerTest,
       AStartupSeekOutOfASkipRestrictedPrerollIsRefusedAtSelection) {
  Create();
  SetSrc("https://example.test/stitched.m3u8", 120000);
  Do([&] {
    subscription_ = player_->AddAdRestrictionListener(
        [this](const AdRestriction& restriction) {
          received_.push_back(restriction);
        });
    ASSERT_TRUE(player_->SetStitchedAdBreaks({{.id = "pre",
                                               .start = 0.0,
                                               .duration = 10.0,
                                               .restrict_skip = true,
                                               .restrict_jump = false}}));
    EXPECT_TRUE(player_->set_current_time(50.0));
  });
  Open();
  EXPECT_DOUBLE_EQ(Now(), 0.0);
  EXPECT_TRUE(SeekSeconds().empty());
  Dispatch();
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_.front().kind, AdRestrictionKind::kSeek);
  EXPECT_EQ(received_.front().break_id, "pre");
  EXPECT_DOUBLE_EQ(received_.front().requested, 50.0);
}

TEST_F(AdRestrictionPlayerTest, TheLastPolicyAlsoPlaysEarlierJumpRestrictions) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = true},
                 {.id = "b",
                  .start = 50.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = false}});
  EXPECT_TRUE(Seek(80.0));
  FinishSeek();
  PlayTo(30);
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  FinishSeek();
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20, 50, 80}));
}

TEST_F(AdRestrictionPlayerTest, AJumpRestrictionHoldsForASeekFromInsideABreak) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = false},
                 {.id = "b",
                  .start = 50.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = true}});
  PlayTo(25);
  EXPECT_TRUE(Seek(80.0));
  EXPECT_DOUBLE_EQ(Now(), 50.0);
}

TEST_F(AdRestrictionPlayerTest, AWatchedJumpRestrictedBreakCanBeSkipped) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = true}},
                "none");
  PlayTo(25);
  PlayTo(31);
  EXPECT_TRUE(Seek(10.0));
  FinishSeek();
  EXPECT_TRUE(Seek(80.0));
  EXPECT_DOUBLE_EQ(Now(), 80.0);
}

TEST_F(AdRestrictionPlayerTest, AdBreaksReportTheirRestrictions) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .restrict_skip = true,
                  .restrict_jump = false},
                 {.id = "b",
                  .start = 50.0,
                  .duration = 10.0,
                  .restrict_skip = false,
                  .restrict_jump = true}});
  Do([&] {
    const std::vector<AdBreakInfo> breaks = player_->ad_breaks();
    ASSERT_EQ(breaks.size(), 2U);
    EXPECT_TRUE(breaks[0].restrict_skip);
    EXPECT_FALSE(breaks[0].restrict_jump);
    EXPECT_FALSE(breaks[1].restrict_skip);
    EXPECT_TRUE(breaks[1].restrict_jump);
  });
  PlayTo(25);
  Do([&] {
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_TRUE(player_->current_ad_break()->restrict_skip);
  });
}

TEST_F(AdRestrictionPlayerTest, ServerGuidedBreaksCarryTheirRestrictions) {
  Start();
  Do([&] {
    ASSERT_TRUE(
        player_->SetServerGuidedAdBreaks({{.id = "replace",
                                           .content_start = 30.0,
                                           .duration = 15.0,
                                           .resume_offset = std::nullopt,
                                           .restrict_skip = true,
                                           .restrict_jump = false}}));
  });
  PlayTo(35);
  EXPECT_DOUBLE_EQ(Now(), 30.0);
  EXPECT_FALSE(Seek(50.0));
  EXPECT_FALSE(SetRate(1.5));
  EXPECT_TRUE(Seek(10.0));
  Dispatch();
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_EQ(received_[0].break_id, "replace");
  EXPECT_EQ(received_[1].kind, AdRestrictionKind::kPlaybackRate);
}

TEST_F(AdRestrictionPlayerTest, CancelledListenersReceiveNothing) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  subscription_.Cancel();
  EXPECT_FALSE(Seek(28.0));
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, NewBreaksReplaceTheRestrictions) {
  StartStitched(SkipRestricted());
  Do([&] {
    ASSERT_TRUE(player_->SetStitchedAdBreaks({{.id = "a",
                                               .start = 20.0,
                                               .duration = 10.0,
                                               .restrict_skip = false,
                                               .restrict_jump = false}}));
  });
  PlayTo(25);
  EXPECT_TRUE(Seek(28.0));
  Dispatch();
  EXPECT_TRUE(received_.empty());
}

TEST_F(AdRestrictionPlayerTest, TheSkipControlOpensAtItsOffsetForItsDuration) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .skip_control_offset = 5.0,
                  .skip_control_duration = 3.0,
                  .restrict_skip = false,
                  .restrict_jump = false}});
  PlayTo(22);
  Do([&] {
    EXPECT_FALSE(player_->CanSkipAdBreak());
    EXPECT_FALSE(player_->SkipAdBreak());
  });
  PlayTo(25);
  Do([&] { EXPECT_TRUE(player_->CanSkipAdBreak()); });
  PlayTo(28);
  Do([&] { EXPECT_FALSE(player_->CanSkipAdBreak()); });
  EXPECT_TRUE(SeekSeconds().empty());
}

TEST_F(AdRestrictionPlayerTest, SkippingABreakEndsItAndCountsItAsWatched) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .skip_control_offset = 5.0,
                  .skip_control_duration = std::nullopt,
                  .restrict_skip = false,
                  .restrict_jump = false}},
                "all");
  PlayTo(26);
  Do([&] { EXPECT_TRUE(player_->SkipAdBreak()); });
  EXPECT_DOUBLE_EQ(Now(), 30.0);
  FinishSeek();
  EXPECT_TRUE(Seek(10.0));
  FinishSeek();
  EXPECT_TRUE(Seek(80.0));
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{30, 10, 80}));
}

TEST_F(AdRestrictionPlayerTest, TheSkipControlWorksInASkipRestrictedBreak) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .skip_control_offset = 0.0,
                  .skip_control_duration = std::nullopt,
                  .restrict_skip = true,
                  .restrict_jump = false}});
  PlayTo(21);
  EXPECT_FALSE(Seek(29.0));
  Do([&] { EXPECT_TRUE(player_->SkipAdBreak()); });
  EXPECT_DOUBLE_EQ(Now(), 30.0);
}

TEST_F(AdRestrictionPlayerTest, SkippingDuringASnapbackContinuesToTheTarget) {
  StartStitched({{.id = "a",
                  .start = 20.0,
                  .duration = 10.0,
                  .skip_control_offset = 2.0,
                  .skip_control_duration = std::nullopt,
                  .restrict_skip = false,
                  .restrict_jump = false}});
  EXPECT_TRUE(Seek(80.0));
  EXPECT_DOUBLE_EQ(Now(), 20.0);
  FinishSeek();
  PlayTo(23);
  Do([&] { EXPECT_TRUE(player_->SkipAdBreak()); });
  FinishSeek();
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20, 30, 80}));
}

TEST_F(AdRestrictionPlayerTest, BreaksWithoutASkipControlCannotBeSkipped) {
  StartStitched(SkipRestricted());
  PlayTo(25);
  Do([&] {
    EXPECT_FALSE(player_->CanSkipAdBreak());
    EXPECT_FALSE(player_->SkipAdBreak());
  });
  PlayTo(40);
  Do([&] { EXPECT_FALSE(player_->SkipAdBreak()); });
}

TEST_F(AdRestrictionPlayerTest, InvalidSkipControlsAreRejected) {
  Start();
  Do([&] {
    EXPECT_FALSE(
        player_->SetStitchedAdBreaks({{.id = "a",
                                       .start = 20.0,
                                       .duration = 10.0,
                                       .skip_control_offset = -1.0,
                                       .skip_control_duration = std::nullopt,
                                       .restrict_skip = false,
                                       .restrict_jump = false}}));
    EXPECT_FALSE(
        player_->SetStitchedAdBreaks({{.id = "a",
                                       .start = 20.0,
                                       .duration = 10.0,
                                       .skip_control_offset = std::nullopt,
                                       .skip_control_duration = 3.0,
                                       .restrict_skip = false,
                                       .restrict_jump = false}}));
    EXPECT_FALSE(
        player_->SetServerGuidedAdBreaks({{.id = "b",
                                           .content_start = 30.0,
                                           .duration = 15.0,
                                           .resume_offset = std::nullopt,
                                           .skip_control_offset = 1.0,
                                           .skip_control_duration = 0.0,
                                           .restrict_skip = false,
                                           .restrict_jump = false}}));
  });
}

TEST_F(AdRestrictionPlayerTest, AdBreaksReportTheirSkipControl) {
  Start();
  Do([&] {
    ASSERT_TRUE(
        player_->SetServerGuidedAdBreaks({{.id = "b",
                                           .content_start = 30.0,
                                           .duration = 15.0,
                                           .resume_offset = std::nullopt,
                                           .skip_control_offset = 5.0,
                                           .skip_control_duration = 4.0,
                                           .restrict_skip = false,
                                           .restrict_jump = false}}));
    const std::vector<AdBreakInfo> breaks = player_->ad_breaks();
    ASSERT_EQ(breaks.size(), 1U);
    EXPECT_EQ(breaks[0].skip_control_offset, 5.0);
    EXPECT_EQ(breaks[0].skip_control_duration, 4.0);
  });
  PlayTo(36);
  Do([&] { EXPECT_TRUE(player_->SkipAdBreak()); });
  EXPECT_DOUBLE_EQ(Now(), 45.0);
}

}
}
