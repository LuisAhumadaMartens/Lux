#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/player/player.h"

namespace umbra::player::test {
namespace {

using penumbra::MediaTime;
using penumbra::PlayerState;

class AdSeekPlayerTest : public PlayerFixture {
 protected:
  void StartStitched(const std::vector<StitchedAdBreak>& breaks,
                     const std::string& policy = "last") {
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
      ASSERT_TRUE(player_->SetStitchedAdBreaks(breaks));
    });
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

  void Seek(double seconds) {
    Do([&] { EXPECT_TRUE(player_->set_current_time(seconds)); });
  }

  bool SeekToContent(double seconds) {
    bool result = false;
    Do([&] { result = player_->SeekToContentTime(seconds); });
    return result;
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

  static std::vector<StitchedAdBreak> TwoBreaks() {
    return {{.id = "a", .start = 20.0, .duration = 10.0},
            {.id = "b", .start = 50.0, .duration = 10.0}};
  }
};

TEST_F(AdSeekPlayerTest, ForwardSeekPlaysTheLastCrossedBreakThenTheTarget) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  FinishSeek();
  Do([&] {
    ASSERT_TRUE(player_->current_ad_break().has_value());
    EXPECT_EQ(player_->current_ad_break()->id, "b");
  });
  PlayTo(55);
  EXPECT_DOUBLE_EQ(Now(), 55.0);
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 80}));
  Do([&] { EXPECT_DOUBLE_EQ(player_->content_time(), 60.0); });
}

TEST_F(AdSeekPlayerTest, AllPolicyPlaysEveryCrossedBreakInOrder) {
  StartStitched(TwoBreaks(), "all");
  Seek(80.0);
  FinishSeek();
  PlayTo(30);
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  FinishSeek();
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{20, 50, 80}));
}

TEST_F(AdSeekPlayerTest, NonePolicySeeksStraightToTheTarget) {
  StartStitched(TwoBreaks(), "none");
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{80}));
}

TEST_F(AdSeekPlayerTest, BreaksThatThePolicySkipsCountAsWatched) {
  StartStitched(TwoBreaks(), "none");
  Seek(80.0);
  FinishSeek();
  Seek(10.0);
  FinishSeek();
  Do([&] {
    ASSERT_FALSE(player_->settings()
                     .Set("ads.seek.play_skipped_breaks", std::string("all"))
                     .has_value());
  });
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{80, 10, 80}));
}

TEST_F(AdSeekPlayerTest, TheLastPolicyMarksTheEarlierCrossedBreaksWatched) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  FinishSeek();
  PlayTo(60);
  FinishSeek();
  Seek(10.0);
  FinishSeek();
  Do([&] {
    ASSERT_FALSE(player_->settings()
                     .Set("ads.seek.play_skipped_breaks", std::string("all"))
                     .has_value());
  });
  Seek(40.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
}

class RepeatingBreak final : public AdTimeMapping {
 public:
  [[nodiscard]] bool HasMapping() const override { return true; }
  [[nodiscard]] double ContentTimeForStreamTime(
      double stream_time) const override {
    return stream_time;
  }
  [[nodiscard]] double StreamTimeForContentTime(
      double content_time) const override {
    return content_time;
  }
  [[nodiscard]] std::optional<AdBreakInfo> PreviousBreakForStreamTime(
      [[maybe_unused]] double stream_time) const override {
    return AdBreakInfo{.id = "same",
                       .start = 40.0,
                       .end = 45.0,
                       .content_start = 40.0,
                       .content_resume = 40.0};
  }
};

TEST_F(AdSeekPlayerTest, AProviderThatRepeatsABreakDoesNotStallTheSeek) {
  StartStitched({}, "all");
  Do([&] { player_->SetAdTimeMapping(std::make_shared<RepeatingBreak>()); });
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
}

TEST_F(AdSeekPlayerTest, TargetInsideTheBreakResumesAfterTheBreak) {
  StartStitched(TwoBreaks());
  Seek(55.0);
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  FinishSeek();
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 60.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 60}));
}

TEST_F(AdSeekPlayerTest, WatchedBreaksAreNotPlayedAgain) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  FinishSeek();
  PlayTo(60);
  FinishSeek();
  Seek(10.0);
  FinishSeek();
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 80, 10, 80}));
}

TEST_F(AdSeekPlayerTest, ABreakPlayedThroughCountsAsWatched) {
  StartStitched(TwoBreaks());
  PlayTo(25);
  PlayTo(31);
  Seek(40.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
  FinishSeek();
  Seek(10.0);
  FinishSeek();
  Seek(40.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{40, 10, 40}));
}

TEST_F(AdSeekPlayerTest, BackwardSeeksAndSeeksFromInsideABreakAreNotHeld) {
  StartStitched(TwoBreaks());
  PlayTo(70);
  Seek(10.0);
  EXPECT_DOUBLE_EQ(Now(), 10.0);
  FinishSeek();
  PlayTo(25);
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{10, 80}));
}

TEST_F(AdSeekPlayerTest, ASeekDuringSnapbackCancelsTheResume) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  FinishSeek();
  Seek(90.0);
  FinishSeek();
  PlayTo(95);
  EXPECT_DOUBLE_EQ(Now(), 95.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 90}));
}

TEST_F(AdSeekPlayerTest, ProviderMappingDecidesTheCrossedBreak) {
  class ProviderBreak final : public AdTimeMapping {
   public:
    [[nodiscard]] bool HasMapping() const override { return true; }
    [[nodiscard]] double ContentTimeForStreamTime(
        double stream_time) const override {
      return stream_time;
    }
    [[nodiscard]] double StreamTimeForContentTime(
        double content_time) const override {
      return content_time;
    }
    [[nodiscard]] std::optional<AdBreakInfo> PreviousBreakForStreamTime(
        double stream_time) const override {
      if (stream_time < 40.0) {
        return std::nullopt;
      }
      return AdBreakInfo{.id = "provider",
                         .start = 40.0,
                         .end = 45.0,
                         .content_start = 40.0,
                         .content_resume = 40.0};
    }
  };
  StartStitched({});
  Do([&] { player_->SetAdTimeMapping(std::make_shared<ProviderBreak>()); });
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
  FinishSeek();
  PlayTo(45);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
}

TEST_F(AdSeekPlayerTest, TheLastPolicyPlaysTheLastUnwatchedCrossedBreak) {
  StartStitched(TwoBreaks());
  PlayTo(55);
  PlayTo(61);
  Seek(10.0);
  FinishSeek();
  Seek(80.0);
  EXPECT_DOUBLE_EQ(Now(), 20.0);
  FinishSeek();
  PlayTo(30);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{10, 20, 80}));
}

TEST_F(AdSeekPlayerTest, ABreakFinishedJustBeforeASeekCountsAsWatched) {
  StartStitched(TwoBreaks());
  PlayTo(25);
  Do([&] { Fake()->SetMediaTime(MediaTime::FromSeconds(31)); });
  Seek(10.0);
  FinishSeek();
  Seek(40.0);
  EXPECT_DOUBLE_EQ(Now(), 40.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{10, 40}));
}

TEST_F(AdSeekPlayerTest, PlaybackPastAHeldBreakBeforeItIsSeenStillResumes) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  Do([&] { Fake()->SetMediaTime(MediaTime::FromSeconds(61)); });
  FinishSeek();
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 80}));
}

TEST_F(AdSeekPlayerTest, NewBreaksWithoutTheHeldBreakSeekToTheResumePoint) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  FinishSeek();
  Do([&] {
    ASSERT_TRUE(player_->SetStitchedAdBreaks(
        {{.id = "a", .start = 20.0, .duration = 10.0}}));
  });
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 80}));
}

TEST_F(AdSeekPlayerTest, NewBreaksThatKeepTheHeldBreakKeepTheSnapback) {
  StartStitched(TwoBreaks());
  Seek(80.0);
  FinishSeek();
  Do([&] {
    std::vector<StitchedAdBreak> breaks = TwoBreaks();
    breaks.push_back({.id = "c", .start = 100.0, .duration = 10.0});
    ASSERT_TRUE(player_->SetStitchedAdBreaks(breaks));
  });
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 80.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 80}));
}

TEST_F(AdSeekPlayerTest, AContentTimeSeekLandsAfterTheBreaksBeforeIt) {
  StartStitched(TwoBreaks(), "none");
  EXPECT_TRUE(SeekToContent(45.0));
  EXPECT_DOUBLE_EQ(Now(), 65.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{65}));
}

TEST_F(AdSeekPlayerTest, AContentTimeSeekPlaysTheCrossedBreakFirst) {
  StartStitched(TwoBreaks());
  EXPECT_TRUE(SeekToContent(45.0));
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  FinishSeek();
  PlayTo(60);
  EXPECT_DOUBLE_EQ(Now(), 65.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{50, 65}));
}

TEST_F(AdSeekPlayerTest, AContentTimeAtABreakLandsAfterTheBreak) {
  StartStitched(TwoBreaks(), "none");
  EXPECT_TRUE(SeekToContent(40.0));
  EXPECT_DOUBLE_EQ(Now(), 60.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{60}));
}

TEST_F(AdSeekPlayerTest, AContentTimeSeekWithoutBreaksIsAPlainSeek) {
  StartStitched({}, "none");
  EXPECT_TRUE(SeekToContent(12.0));
  EXPECT_DOUBLE_EQ(Now(), 12.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{12}));
}

TEST_F(AdSeekPlayerTest, AContentTimeSeekRejectsATimeThatIsNotFinite) {
  StartStitched(TwoBreaks(), "none");
  EXPECT_FALSE(SeekToContent(std::numeric_limits<double>::quiet_NaN()));
  EXPECT_FALSE(SeekToContent(std::numeric_limits<double>::infinity()));
  EXPECT_TRUE(SeekSeconds().empty());
}

TEST_F(AdSeekPlayerTest, TheProviderMappingPlacesAContentTimeSeek) {
  class Offset final : public AdTimeMapping {
   public:
    [[nodiscard]] bool HasMapping() const override { return true; }
    [[nodiscard]] double ContentTimeForStreamTime(
        double stream_time) const override {
      return stream_time - 7.0;
    }
    [[nodiscard]] double StreamTimeForContentTime(
        double content_time) const override {
      return content_time + 7.0;
    }
    [[nodiscard]] std::optional<AdBreakInfo> PreviousBreakForStreamTime(
        [[maybe_unused]] double stream_time) const override {
      return std::nullopt;
    }
  };
  StartStitched(TwoBreaks(), "none");
  Do([&] { player_->SetAdTimeMapping(std::make_shared<Offset>()); });
  EXPECT_TRUE(SeekToContent(10.0));
  EXPECT_DOUBLE_EQ(Now(), 17.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{17}));
}

TEST_F(AdSeekPlayerTest, AServerGuidedContentTimeSeekReportsTheContentTime) {
  StartStitched({}, "none");
  Do([&] {
    ASSERT_TRUE(player_->SetServerGuidedAdBreaks({{.id = "insert",
                                                   .content_start = 30.0,
                                                   .duration = 15.0,
                                                   .resume_offset = 0.0}}));
  });
  EXPECT_TRUE(SeekToContent(50.0));
  EXPECT_DOUBLE_EQ(Now(), 50.0);
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{65}));
}

TEST_F(AdSeekPlayerTest, ASkipRestrictedBreakStopsAForwardContentTimeSeek) {
  StartStitched(
      {{.id = "a", .start = 20.0, .duration = 10.0, .restrict_skip = true}},
      "none");
  PlayTo(25);
  EXPECT_FALSE(SeekToContent(40.0));
  EXPECT_TRUE(SeekToContent(5.0));
  EXPECT_EQ(SeekSeconds(), (std::vector<int64_t>{5}));
}

}
}
