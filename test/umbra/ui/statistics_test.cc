#include "umbra/ui/statistics.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::ui {
namespace {

UiConfig Offered() {
  UiConfig config;
  config.statistics = true;
  return config;
}

class Statistics : public ::testing::Test {
 protected:
  explicit Statistics() : harness_(Offered()) {
    MenuNode root;
    root.children.push_back(MenuNode{.id = "speed",
                                     .label_key = "menu.speed",
                                     .kind = MenuItemKind::kChoice,
                                     .selected = true,
                                     .children = {},
                                     .label_args = {}});
    harness_.Send(SetMenu{.root = std::make_shared<const MenuNode>(root)});
    harness_.Prepare(true);
  }

  std::optional<StatisticsView> View() {
    return harness_.Snapshot()->modes.statistics;
  }
  bool MenuOpen() { return harness_.Snapshot()->menu.open; }
  bool CodeShown() { return harness_.State().statistics.code.has_value(); }
  bool PanelShown() {
    const auto view = View();
    return view.has_value() && view->panel;
  }
  void Hold(bool touch = false) {
    harness_.Send(BeginStatisticsHold{.touch = touch, .key = false});
  }
  void ReleaseOnSettings() {
    harness_.Send(Activate{.id = ControlId::kSettings});
    harness_.Send(EndStatisticsHold{});
  }
  void Enter(Direction direction, bool touch = false) {
    harness_.Send(EnterStatisticsCode{.direction = direction, .touch = touch});
  }
  void EnterWholeCode() {
    for (const Direction direction : kStatisticsCode) {
      Enter(direction);
    }
  }
  void OpenPanel() {
    EnterWholeCode();
    harness_.AdvanceMillis(560);
  }
  void Key(const Intent& intent) {
    harness_.Send(KeyboardInput{.intent = intent});
  }

  Harness harness_;
};

TEST_F(Statistics, ShowsNothingUntilPointSixSecondsIntoTheHold) {
  Hold();
  harness_.AdvanceMillis(599);
  EXPECT_FALSE(View().has_value());
  harness_.AdvanceMillis(1);
  ASSERT_TRUE(View().has_value());
  EXPECT_TRUE(View()->holding);
}

TEST_F(Statistics, AHoldOfFiveSecondsShowsTheSquaresAndKeepsTheMenuClosed) {
  Hold();
  harness_.AdvanceMillis(4999);
  EXPECT_FALSE(CodeShown());
  harness_.AdvanceMillis(1);
  ASSERT_TRUE(CodeShown());
  EXPECT_FALSE(View()->holding);
  ReleaseOnSettings();
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(MenuOpen());
}

TEST_F(Statistics, AnEarlyReleaseOpensTheSettingsAndShowsNoSquares) {
  Hold();
  harness_.AdvanceMillis(3000);
  ReleaseOnSettings();
  EXPECT_TRUE(MenuOpen());
  harness_.AdvanceMillis(10'000);
  EXPECT_FALSE(CodeShown());
}

TEST_F(Statistics, APointerMayDriftTwentyFourAndAFingerFortyFour) {
  Hold(false);
  harness_.Send(MoveStatisticsHold{.distance_px = 24});
  EXPECT_TRUE(harness_.State().statistics.hold.has_value());
  harness_.Send(MoveStatisticsHold{.distance_px = 25});
  EXPECT_FALSE(harness_.State().statistics.hold.has_value());
  harness_.AdvanceMillis(6000);
  EXPECT_FALSE(CodeShown());

  Hold(true);
  harness_.Send(MoveStatisticsHold{.distance_px = 44});
  EXPECT_TRUE(harness_.State().statistics.hold.has_value());
  harness_.Send(MoveStatisticsHold{.distance_px = 45});
  EXPECT_FALSE(harness_.State().statistics.hold.has_value());
}

TEST_F(Statistics, AKeyReleasedEarlyOpensTheSettings) {
  harness_.Send(BeginStatisticsHold{.touch = false, .key = true});
  EXPECT_FALSE(MenuOpen());
  harness_.AdvanceMillis(2000);
  harness_.Send(EndStatisticsHold{});
  EXPECT_TRUE(MenuOpen());
  EXPECT_FALSE(harness_.State().statistics.hold.has_value());
}

TEST_F(Statistics, AKeyHeldToTheEndShowsTheSquaresWithoutTheSettings) {
  harness_.Send(BeginStatisticsHold{.touch = false, .key = true});
  harness_.AdvanceMillis(5000);
  harness_.Send(EndStatisticsHold{});
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(MenuOpen());
}

TEST_F(Statistics, TheCodeOpensThePanelAfterTheSquaresLift) {
  harness_.Send(ShowStatisticsCode{.touch = false});
  EnterWholeCode();
  ASSERT_TRUE(CodeShown());
  EXPECT_EQ(View()->code->result, StatisticsCodeResult::kAccepted);
  harness_.AdvanceMillis(559);
  EXPECT_FALSE(PanelShown());
  harness_.AdvanceMillis(1);
  EXPECT_FALSE(CodeShown());
  EXPECT_TRUE(PanelShown());
}

TEST_F(Statistics, AWrongDirectionShakesAndClears) {
  Enter(Direction::kUp);
  Enter(Direction::kLeft);
  EXPECT_EQ(View()->code->result, StatisticsCodeResult::kWrong);
  Enter(Direction::kUp);
  EXPECT_EQ(View()->code->entered.size(), 2U);
  harness_.AdvanceMillis(420);
  ASSERT_TRUE(CodeShown());
  EXPECT_EQ(View()->code->result, StatisticsCodeResult::kPending);
  EXPECT_TRUE(View()->code->entered.empty());
  EXPECT_FALSE(PanelShown());
}

TEST_F(Statistics, AnIdleCodeClearsAfterFourSeconds) {
  Enter(Direction::kUp);
  harness_.AdvanceMillis(3999);
  EXPECT_EQ(View()->code->entered.size(), 1U);
  harness_.AdvanceMillis(1);
  EXPECT_TRUE(View()->code->entered.empty());
  EXPECT_TRUE(CodeShown());
}

TEST_F(Statistics, KeysEnterTheCodeAndBackLeavesIt) {
  harness_.Send(ShowStatisticsCode{.touch = false});
  Key(Navigate{.direction = Direction::kUp});
  Key(TogglePlay{});
  EXPECT_EQ(View()->code->entered.size(), 1U);
  EXPECT_FALSE(harness_.State().media.paused);
  Key(Back{});
  EXPECT_FALSE(CodeShown());
}

TEST_F(Statistics, TabLeavesTheCode) {
  harness_.Send(ShowStatisticsCode{.touch = false});
  Key(FocusTraverse{.backward = false});
  EXPECT_FALSE(CodeShown());
}

TEST_F(Statistics, BackOrAnotherDirectionClosesThePanel) {
  OpenPanel();
  ASSERT_TRUE(PanelShown());
  Key(Back{});
  EXPECT_FALSE(PanelShown());
  OpenPanel();
  Enter(Direction::kDown);
  EXPECT_FALSE(PanelShown());
  EXPECT_FALSE(CodeShown());
}

TEST_F(Statistics, HoldingAgainClosesTheOpenPanel) {
  OpenPanel();
  Hold();
  harness_.AdvanceMillis(5000);
  ReleaseOnSettings();
  EXPECT_FALSE(PanelShown());
  EXPECT_FALSE(CodeShown());
  EXPECT_FALSE(MenuOpen());
}

TEST_F(Statistics, ThePanelStaysWhileTheSettingsAreOpen) {
  OpenPanel();
  harness_.Send(Activate{.id = ControlId::kSettings});
  EXPECT_TRUE(MenuOpen());
  EXPECT_TRUE(PanelShown());
}

TEST_F(Statistics, KeepsTheControlsWhileHolding) {
  Hold();
  harness_.AdvanceMillis(4900);
  EXPECT_TRUE(harness_.Snapshot()->modes.chrome_visible);
}

TEST_F(Statistics, TheCodeLetsTheControlsHideAndShowAgain) {
  Hold();
  harness_.AdvanceMillis(5000);
  ReleaseOnSettings();
  ASSERT_TRUE(CodeShown());
  ASSERT_TRUE(harness_.Snapshot()->modes.chrome_visible);
  harness_.AdvanceMillis(Offered().HideDelayMs(std::nullopt));
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(harness_.Snapshot()->modes.chrome_visible);
  Enter(Direction::kUp);
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(harness_.Snapshot()->modes.chrome_visible);
  harness_.Send(PointerActivity{});
  EXPECT_TRUE(CodeShown());
  EXPECT_TRUE(harness_.Snapshot()->modes.chrome_visible);
}

TEST_F(Statistics, IsNeverShownOverAnAd) {
  OpenPanel();
  harness_.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  EXPECT_FALSE(View().has_value());
  Hold();
  harness_.AdvanceMillis(6000);
  EXPECT_FALSE(CodeShown());
  harness_.Send(AdBreakEnded{});
  EXPECT_TRUE(PanelShown());
}

TEST_F(Statistics, TurningTheSettingOffRemovesEveryWayIn) {
  OpenPanel();
  harness_.SetConfig(UiConfig{});
  harness_.Send(PointerActivity{});
  EXPECT_FALSE(View().has_value());
  Hold();
  harness_.AdvanceMillis(6000);
  EXPECT_FALSE(CodeShown());
  Enter(Direction::kUp);
  harness_.Send(ShowStatisticsCode{.touch = false});
  EXPECT_FALSE(CodeShown());
  harness_.Send(PointerActivity{});
  harness_.Send(BeginStatisticsHold{.touch = false, .key = true});
  EXPECT_TRUE(MenuOpen());
  harness_.SetConfig(Offered());
  EXPECT_FALSE(PanelShown());
}

TEST_F(Statistics, AMinimalPlayerNeverOffersThem) {
  UiConfig config = Offered();
  config.viewport_controls = ViewportControls::kMinimal;
  harness_.SetConfig(config);
  Enter(Direction::kUp);
  EXPECT_FALSE(CodeShown());
}

TEST_F(Statistics, AnnouncesProgressThroughTheCode) {
  Enter(Direction::kUp);
  const auto queue = harness_.Snapshot()->announcements.queue;
  EXPECT_TRUE(std::ranges::any_of(queue, [](const Announcement& said) {
    return said.key == "statistics.progress";
  }));
}

TEST_F(Statistics, WritesTheModesOnlyWhileSomethingShows) {
  EXPECT_EQ(SectionToJson(*harness_.Snapshot(), Section::kModes)
                .find("\"statistics\""),
            std::string::npos);
  Enter(Direction::kUp, true);
  const std::string json = SectionToJson(*harness_.Snapshot(), Section::kModes);
  EXPECT_NE(
      json.find(R"("statistics":{"holding":false,"code":{"entered":["up"],)"
                R"("result":"pending","touch":true},"panel":false})"),
      std::string::npos)
      << json;
}

TEST(StatisticsSwipeDirection, NeedsMoreThanTwentySixPixels) {
  EXPECT_EQ(StatisticsSwipe(26, -26), std::nullopt);
  EXPECT_EQ(StatisticsSwipe(27, 0), Direction::kRight);
  EXPECT_EQ(StatisticsSwipe(-40, 10), Direction::kLeft);
  EXPECT_EQ(StatisticsSwipe(5, -40), Direction::kUp);
  EXPECT_EQ(StatisticsSwipe(5, 40), Direction::kDown);
}

}
}
