#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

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

constexpr double kPostRoll = std::numeric_limits<double>::infinity();

class ClientSidePlayerTest : public PlayerFixture {
 protected:
  void Start(const std::string& policy = "none") {
    Create();
    SetSrc("https://example.test/content.m3u8", 120000);
    Open();
    Preroll();
    StartPlayback();
    PortState(PlayerState::kPresenting);
    Do([&] {
      ASSERT_FALSE(player_->settings()
                       .Set("ads.seek.play_skipped_breaks", policy)
                       .has_value());
      ASSERT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
    });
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

TEST_F(ClientSidePlayerTest, ClientSideBreaksReplaceTheOtherModels) {
  Start();
  Do([&] {
    ASSERT_TRUE(player_->SetServerGuidedAdBreaks({{.id = "guided",
                                                   .content_start = 10.0,
                                                   .duration = 20.0,
                                                   .resume_offset = 0.0}}));
    ASSERT_EQ(player_->ad_breaks().size(), 1U);
    EXPECT_DOUBLE_EQ(player_->duration(), 100.0);
    ASSERT_TRUE(player_->SetClientSideAdBreaks(Breaks()));
    EXPECT_EQ(player_->ad_breaks().size(), 3U);
    EXPECT_DOUBLE_EQ(player_->duration(), 120.0);
    ASSERT_TRUE(player_->ReportClientSideAdBreak("mid", 2.0));
    ASSERT_TRUE(player_->SetStitchedAdBreaks(
        {{.id = "stitched", .start = 50.0, .duration = 5.0}}));
    ASSERT_EQ(player_->ad_breaks().size(), 1U);
    EXPECT_EQ(player_->ad_breaks().front().id, "stitched");
    EXPECT_FALSE(player_->current_ad_break().has_value());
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

}
}
