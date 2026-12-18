#include "umbra/ads_player/ad_break_report.h"

#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "player_fixture.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/player/ad_breaks.h"

namespace umbra::ads_player {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

class FakeContent final : public ads::ContentController {
 public:
  [[nodiscard]] ads::ContentSnapshot Snapshot() const override { return {}; }
  void BeginContent() override {}
  void PauseContent() override {}
  void SeekContent(MediaTime position) override { static_cast<void>(position); }
  void ResumeContent(const ads::ContentSnapshot& snapshot) override {
    static_cast<void>(snapshot);
  }
  void DispatchEnded() override {}
};

class FakeProvider final : public ads::AdProvider {
 public:
  ads::ProviderResult Prepare(const ads::AdBreak& ad_break) override {
    static_cast<void>(ad_break);
    return {};
  }
  ads::ProviderResult Start(const ads::Ad& ad) override {
    static_cast<void>(ad);
    return {};
  }
  ads::ProviderProgress Advance(MediaTime now) override {
    static_cast<void>(now);
    return {
        .ok = true, .complete = complete, .provider_code = {}, .message = {}};
  }

  bool complete = false;
};

ads::AdBreak Break(std::string id, ads::AdOffset offset) {
  ads::AdBreak ad_break;
  ad_break.id = std::move(id);
  ad_break.offset = offset;
  ad_break.pod.ads.push_back({.id = ad_break.id + "-ad",
                              .duration = TimeDelta::FromSeconds(2),
                              .skippable = false,
                              .skip_offset = TimeDelta::Unknown(),
                              .played = false,
                              .click_through_url = {}});
  return ad_break;
}

class AdBreakReportTest : public player::test::PlayerFixture {
 protected:
  void Start(ads::AdManagerOptions options = {}) {
    Do([&] {
      report_ = std::make_unique<AdBreakReport>(*player_);
      report_->Attach(options);
      manager_ = std::make_unique<ads::AdManager>(
          std::move(options), content_, provider_,
          [](const ads::AdErrorEvent&) {});
      ASSERT_TRUE(
          manager_
              ->SetBreaks({Break("pre", {.kind = ads::OffsetKind::kStart,
                                         .value = 0.0}),
                           Break("mid", {.kind = ads::OffsetKind::kAbsolute,
                                         .value = 30.0}),
                           Break("post", {.kind = ads::OffsetKind::kEnd,
                                          .value = 0.0})},
                          TimeDelta::FromSeconds(60))
              .ok);
      EXPECT_TRUE(report_->Publish(*manager_));
    });
  }

  std::optional<player::AdBreakInfo> CurrentBreak() {
    std::optional<player::AdBreakInfo> current;
    Do([&] { current = player_->current_ad_break(); });
    return current;
  }

  double CurrentBreakTime() {
    double seconds = 0.0;
    Do([&] { seconds = player_->current_ad_break_time(); });
    return seconds;
  }

  void TearDown() override {
    Do([&] {
      manager_.reset();
      report_.reset();
    });
    PlayerFixture::TearDown();
  }

  FakeContent content_;
  FakeProvider provider_;
  std::unique_ptr<AdBreakReport> report_;
  std::unique_ptr<ads::AdManager> manager_;
};

TEST_F(AdBreakReportTest, ThePlayerListsTheScheduledBreaksAtTheirContentTimes) {
  Create();
  Start();
  std::vector<player::AdBreakInfo> breaks;
  Do([&] { breaks = player_->ad_breaks(); });
  ASSERT_EQ(breaks.size(), 3U);
  EXPECT_EQ(breaks[0].id, "pre");
  EXPECT_DOUBLE_EQ(breaks[0].content_start, 0.0);
  EXPECT_EQ(breaks[1].id, "mid");
  EXPECT_DOUBLE_EQ(breaks[1].content_start, 30.0);
  EXPECT_EQ(breaks[2].id, "post");
  EXPECT_DOUBLE_EQ(breaks[2].content_start, 60.0);
}

TEST_F(AdBreakReportTest, ThePlayerReportsTheBreakTheManagerPlays) {
  Create();
  Start();
  EXPECT_FALSE(CurrentBreak().has_value());
  Do([&] { manager_->StartContent(MediaTime::FromSeconds(100)); });
  ASSERT_TRUE(CurrentBreak().has_value());
  EXPECT_EQ(CurrentBreak()->id, "pre");
  EXPECT_DOUBLE_EQ(CurrentBreakTime(), 0.0);
  Do([&] { manager_->Tick(MediaTime::FromMicroseconds(101'250'000)); });
  EXPECT_DOUBLE_EQ(CurrentBreakTime(), 1.25);
  provider_.complete = true;
  Do([&] { manager_->Tick(MediaTime::FromSeconds(102)); });
  EXPECT_FALSE(CurrentBreak().has_value());
  EXPECT_TRUE(std::isnan(CurrentBreakTime()));
  provider_.complete = false;
  Do([&] {
    manager_->OnContentTime(MediaTime::FromSeconds(29),
                            MediaTime::FromSeconds(30),
                            MediaTime::FromSeconds(140));
  });
  ASSERT_TRUE(CurrentBreak().has_value());
  EXPECT_EQ(CurrentBreak()->id, "mid");
}

TEST_F(AdBreakReportTest, CallbacksAlreadyInTheOptionsStillRun) {
  std::vector<std::string> progress;
  std::vector<std::string> ended;
  ads::AdManagerOptions options;
  options.on_break_progress = [&](const ads::AdBreak& ad_break, TimeDelta) {
    progress.push_back(ad_break.id);
  };
  options.on_break_end = [&](const ads::AdBreak& ad_break) {
    ended.push_back(ad_break.id);
  };
  Create();
  Start(std::move(options));
  provider_.complete = true;
  Do([&] {
    manager_->StartContent(MediaTime::Zero());
    manager_->Tick(MediaTime::FromSeconds(1));
  });
  EXPECT_EQ(progress, (std::vector<std::string>{"pre"}));
  EXPECT_EQ(ended, (std::vector<std::string>{"pre"}));
  EXPECT_FALSE(CurrentBreak().has_value());
}

TEST_F(AdBreakReportTest, APublishedScheduleReplacesTheOtherAdModels) {
  Create();
  Do([&] {
    EXPECT_TRUE(player_->SetStitchedAdBreaks(
        {player::StitchedAdBreak{.id = "stitched",
                                 .start = 0.0,
                                 .duration = 5.0,
                                 .skip_control_offset = std::nullopt,
                                 .skip_control_duration = std::nullopt,
                                 .restrict_skip = false,
                                 .restrict_jump = false}}));
  });
  Start();
  std::vector<player::AdBreakInfo> breaks;
  Do([&] { breaks = player_->ad_breaks(); });
  ASSERT_EQ(breaks.size(), 3U);
  EXPECT_EQ(breaks[0].id, "pre");
  EXPECT_DOUBLE_EQ(breaks[0].end, 0.0);
}

}
}
