#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "offscreen_presenter.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/ui/input.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui::testing {
namespace {

using umbra::ui::ControlId;
using umbra::ui::Direction;

SDL_Event Button(SDL_EventType type, Point point,
                 std::uint8_t button = SDL_BUTTON_LEFT, SDL_MouseID which = 0) {
  SDL_Event event{};
  event.type = type;
  event.button.type = type;
  event.button.which = which;
  event.button.button = button;
  event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.clicks = 1;
  event.button.x = point.x;
  event.button.y = point.y;
  return event;
}

SDL_Event Motion(Point point, SDL_MouseID which = 0) {
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.which = which;
  event.motion.x = point.x;
  event.motion.y = point.y;
  return event;
}

SDL_Event Press(SDL_Keycode key, SDL_Keymod modifiers = SDL_KMOD_NONE,
                SDL_EventType type = SDL_EVENT_KEY_DOWN) {
  SDL_Event event{};
  event.type = type;
  event.key.type = type;
  event.key.key = key;
  event.key.mod = modifiers;
  event.key.down = type == SDL_EVENT_KEY_DOWN;
  return event;
}

SDL_Event Scroll(float x, float y, std::uint64_t milliseconds) {
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.type = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.timestamp = milliseconds * 1'000'000;
  event.wheel.x = x;
  event.wheel.y = y;
  return event;
}

SDL_Keycode ArrowKey(Direction direction) {
  switch (direction) {
    case Direction::kUp:
      return SDLK_UP;
    case Direction::kRight:
      return SDLK_RIGHT;
    case Direction::kDown:
      return SDLK_DOWN;
    case Direction::kLeft:
      return SDLK_LEFT;
  }
  return SDLK_UP;
}

StatisticsReadings SomeReadings() {
  StatisticsReadings readings;
  readings.width = 1920;
  readings.height = 1080;
  readings.fps = 30;
  readings.codec = "AV1";
  readings.codec_string = "av01.0.08M.08";
  readings.range = "SDR";
  readings.recorded = true;
  readings.version = "1.0.0";
  readings.session = "7f3a91c2";
  for (int second = 0; second < 60; ++second) {
    readings.points.push_back({.age_s = 59.0 - second,
                               .buffer_s = 12,
                               .bandwidth_bps = 8e6,
                               .quality_bps = 5e6,
                               .dropped = 0,
                               .latency_s = std::nullopt});
  }
  return readings;
}

class DesktopUiStatisticsTest : public UiGpuTest {
 protected:
  [[nodiscard]] bool SetUpPlayer(std::int32_t width, std::int32_t height,
                                 bool offered = true) {
    RigOptions options;
    options.width = width;
    options.height = height;
    options.config.statistics = offered;
    options.ui.copy_text = [this](const std::string& text) {
      copied_ = text;
      return true;
    };
    rig_ = MakeRig(options);
    if (rig_ == nullptr) {
      return false;
    }
    Playing(rig_->harness);
    Send(umbra::ui::ShowControls{});
    Draw();
    return true;
  }

  void Send(umbra::ui::Intent intent) {
    rig_->harness.Send(umbra::ui::Input{std::move(intent)});
  }
  bool Handle(const SDL_Event& event) {
    const bool handled = rig_->ui->HandleEvent(event);
    Draw();
    return handled;
  }
  void Draw() { rig_->ui->Frame(rig_->harness.NowMicros()); }
  void Wait(int milliseconds) {
    rig_->harness.AdvanceMillis(milliseconds);
    Draw();
  }

  [[nodiscard]] const Layout& Current() const { return rig_->ui->GetLayout(); }
  [[nodiscard]] bool CodeShown() const {
    return Current().statistics_code.has_value();
  }
  [[nodiscard]] std::size_t Entered() const {
    return CodeShown() ? Current().statistics_code->entered : 0;
  }
  [[nodiscard]] bool MenuShown() const { return Current().menu.has_value(); }
  [[nodiscard]] Point Settings() const {
    const ControlLayout* settings = Current().Find(ControlId::kSettings);
    EXPECT_NE(settings, nullptr);
    return settings == nullptr ? Point{} : settings->hit.Centre();
  }

  void ShowCode() {
    Send(umbra::ui::ShowStatisticsCode{});
    Draw();
  }
  void OpenPanel() {
    for (const Direction direction : umbra::ui::kStatisticsCode) {
      Send(umbra::ui::EnterStatisticsCode{.direction = direction});
    }
    Wait(560);
    rig_->ui->SetStatistics(SomeReadings());
    Send(umbra::ui::ShowControls{});
    Draw();
  }
  void Swipe(float dx, float dy, SDL_MouseID which) {
    const Size viewport = Current().viewport;
    const Point from{viewport.width / 2, viewport.height / 4};
    const Point to{from.x + dx, from.y + dy};
    Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, from, SDL_BUTTON_LEFT, which));
    Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, to, SDL_BUTTON_LEFT, which));
    if (which == SDL_TOUCH_MOUSEID) {
      SDL_Event lift{};
      lift.type = SDL_EVENT_FINGER_UP;
      lift.tfinger.type = SDL_EVENT_FINGER_UP;
      lift.tfinger.x = to.x / viewport.width;
      lift.tfinger.y = to.y / viewport.height;
      Handle(lift);
    }
  }

  [[nodiscard]] AccessibilityTree Tree() {
    const StringCatalogue catalogue(Locale::kEnglish);
    const auto snapshot = rig_->harness.Driver().TakeSnapshot();
    return BuildAccessibilityTree({.view_model = snapshot.get(),
                                   .layout = &Current(),
                                   .catalogue = &catalogue,
                                   .announced_through = 0});
  }

  std::string copied_;
  std::unique_ptr<Rig> rig_;
};

TEST_P(DesktopUiStatisticsTest, AHeldSettingsButtonShowsTheSquares) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  const Point settings = Settings();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, settings));
  Wait(4999);
  EXPECT_TRUE(Current().statistics_holding);
  EXPECT_FALSE(CodeShown());
  Wait(1);
  EXPECT_TRUE(CodeShown());
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, settings));
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(MenuShown());
}

TEST_P(DesktopUiStatisticsTest, AnEarlyReleaseOpensTheSettings) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  const Point settings = Settings();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, settings));
  Wait(2000);
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, settings));
  EXPECT_TRUE(MenuShown());
  Wait(4000);
  EXPECT_FALSE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, DriftingTooFarEndsTheHold) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  const Point settings = Settings();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, settings));
  Handle(Motion({settings.x - 24, settings.y}));
  Wait(1000);
  EXPECT_TRUE(Current().statistics_holding);
  Handle(Motion({settings.x - 25, settings.y}));
  EXPECT_FALSE(Current().statistics_holding);
  Wait(5000);
  EXPECT_FALSE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, ARightClickOnSettingsAsksForTheArrows) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, Settings(), SDL_BUTTON_RIGHT));
  ASSERT_TRUE(CodeShown());
  EXPECT_TRUE(Current().statistics_code->swipe.has_value());
}

TEST_P(DesktopUiStatisticsTest, AHeldEnterOnSettingsShowsTheSquares) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  Send(umbra::ui::FocusControl{.id = ControlId::kSettings});
  Draw();
  Handle(Press(SDLK_RETURN));
  Wait(5000);
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(MenuShown());
  Handle(Press(SDLK_RETURN, SDL_KMOD_NONE, SDL_EVENT_KEY_UP));
  EXPECT_TRUE(CodeShown());
  EXPECT_FALSE(MenuShown());
}

TEST_P(DesktopUiStatisticsTest, AShortEnterOnSettingsOpensTheSettings) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  Send(umbra::ui::FocusControl{.id = ControlId::kSettings});
  Draw();
  Handle(Press(SDLK_RETURN));
  Wait(300);
  EXPECT_FALSE(MenuShown());
  Handle(Press(SDLK_RETURN, SDL_KMOD_NONE, SDL_EVENT_KEY_UP));
  EXPECT_TRUE(MenuShown());
  EXPECT_FALSE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, ArrowKeysEnterTheCodeAndEscapeClosesThePanel) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  for (const Direction direction : umbra::ui::kStatisticsCode) {
    Handle(Press(ArrowKey(direction)));
  }
  Wait(560);
  EXPECT_FALSE(CodeShown());
  EXPECT_TRUE(rig_->ui->WantsStatistics());
  rig_->ui->SetStatistics(SomeReadings());
  Draw();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  Handle(Press(SDLK_ESCAPE));
  EXPECT_FALSE(Current().statistics_panel.has_value());
  EXPECT_FALSE(rig_->ui->WantsStatistics());
}

TEST_P(DesktopUiStatisticsTest, OtherKeysStayWithTheSquares) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  rig_->harness.Player().calls.clear();
  Handle(Press(SDLK_SPACE));
  Handle(Press(SDLK_M));
  EXPECT_TRUE(rig_->harness.Player().calls.empty());
  EXPECT_TRUE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, AltAndTheArrowsEnterTheCodeWithoutAHold) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  rig_->harness.Player().calls.clear();
  for (const Direction direction : umbra::ui::kStatisticsCode) {
    Handle(Press(ArrowKey(direction), SDL_KMOD_LALT));
  }
  Wait(560);
  EXPECT_TRUE(rig_->ui->WantsStatistics());
  EXPECT_TRUE(rig_->harness.Player().calls.empty());
}

TEST_P(DesktopUiStatisticsTest, FingerSwipesEnterTheCode) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  Swipe(0, -60, SDL_TOUCH_MOUSEID);
  EXPECT_EQ(Entered(), 1U);
  Swipe(60, 0, SDL_TOUCH_MOUSEID);
  Swipe(0, 60, SDL_TOUCH_MOUSEID);
  Swipe(-60, 0, SDL_TOUCH_MOUSEID);
  Swipe(0, -60, SDL_TOUCH_MOUSEID);
  Wait(560);
  EXPECT_TRUE(rig_->ui->WantsStatistics());
}

TEST_P(DesktopUiStatisticsTest, AClickOnTheSquaresLeavesThem) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  Swipe(2, 2, 0);
  EXPECT_FALSE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, OneScrollGestureIsOneArrow) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  for (std::uint64_t step = 0; step < 8; ++step) {
    Handle(Scroll(0, -2, 1000 + (step * 16)));
  }
  EXPECT_EQ(Entered(), 1U);
  for (std::uint64_t step = 0; step < 8; ++step) {
    Handle(Scroll(-2, 0, 2000 + (step * 16)));
  }
  EXPECT_EQ(Entered(), 2U);
  EXPECT_EQ(Current().statistics_code->result,
            umbra::ui::StatisticsCodeResult::kPending);
}

TEST_P(DesktopUiStatisticsTest, NothingOffersThemWhenTheyAreTurnedOff) {
  if (!SetUpPlayer(960, 540, false)) {
    return;
  }
  const Point settings = Settings();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, settings, SDL_BUTTON_RIGHT));
  EXPECT_FALSE(CodeShown());
  for (const Direction direction : umbra::ui::kStatisticsCode) {
    Handle(Press(ArrowKey(direction), SDL_KMOD_LALT));
  }
  Wait(560);
  EXPECT_FALSE(rig_->ui->WantsStatistics());
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, settings));
  Wait(6000);
  EXPECT_FALSE(Current().statistics_holding);
  EXPECT_FALSE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, TheSquaresShrinkWithThePlayer) {
  struct Case {
    std::int32_t width;
    std::int32_t height;
    float side;
    float gap;
    bool upright;
  };
  for (const Case& size : {Case{.width = 960,
                                .height = 540,
                                .side = 58,
                                .gap = 10,
                                .upright = false},
                           Case{.width = 400,
                                .height = 225,
                                .side = 38,
                                .gap = 6,
                                .upright = false},
                           Case{.width = 300,
                                .height = 169,
                                .side = 32,
                                .gap = 6,
                                .upright = false},
                           Case{.width = 360,
                                .height = 640,
                                .side = 50,
                                .gap = 10,
                                .upright = true}}) {
    if (!SetUpPlayer(size.width, size.height)) {
      return;
    }
    ShowCode();
    ASSERT_TRUE(CodeShown()) << size.width;
    const StatisticsCodeLayout& code = *Current().statistics_code;
    const Rect first = code.squares.at(0).box;
    const Rect second = code.squares.at(1).box;
    EXPECT_FLOAT_EQ(first.width, size.side) << size.width;
    EXPECT_FLOAT_EQ(first.height, size.side) << size.width;
    EXPECT_FLOAT_EQ(size.upright ? second.y - first.Bottom()
                                 : second.x - first.x - first.width,
                    size.gap)
        << size.width;
  }
}

TEST_P(DesktopUiStatisticsTest, AWidePlayerHasTheGraphsBesideTheRows) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  const StatisticsPanelLayout& panel = *Current().statistics_panel;
  EXPECT_FALSE(panel.small);
  EXPECT_FLOAT_EQ(panel.panel.x, 18);
  EXPECT_FLOAT_EQ(panel.panel.width, 15 + 104 + 12 + 196 + 26 + 232 + 40);
  ASSERT_TRUE(panel.graphs.has_value());
  EXPECT_FLOAT_EQ(panel.graphs->area.width, 232);
  EXPECT_TRUE(panel.copy.has_value());
}

TEST_P(DesktopUiStatisticsTest, ACompactPlayerHasTheNarrowerColumns) {
  if (!SetUpPlayer(600, 338)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  const StatisticsPanelLayout& panel = *Current().statistics_panel;
  EXPECT_FLOAT_EQ(panel.panel.x, 10);
  EXPECT_FLOAT_EQ(panel.panel.width, 12 + 84 + 8 + 176 + 14 + 182 + 32);
  ASSERT_TRUE(panel.graphs.has_value());
  EXPECT_FLOAT_EQ(panel.graphs->area.width, 182);
}

TEST_P(DesktopUiStatisticsTest, ASmallPlayerShowsOnlyTheNumbers) {
  if (!SetUpPlayer(400, 225)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  const StatisticsPanelLayout& panel = *Current().statistics_panel;
  EXPECT_TRUE(panel.small);
  EXPECT_FALSE(panel.graphs.has_value());
  EXPECT_FLOAT_EQ(panel.panel.width, 400);
  EXPECT_FLOAT_EQ(panel.panel.height, 225);
}

TEST_P(DesktopUiStatisticsTest, AnUprightPlayerKeepsTheGraphsBelowTheRows) {
  if (!SetUpPlayer(390, 693)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  const StatisticsPanelLayout& panel = *Current().statistics_panel;
  EXPECT_FALSE(panel.small);
  EXPECT_FLOAT_EQ(panel.panel.x, 10);
  EXPECT_FLOAT_EQ(panel.panel.width, 390 - 20);
  ASSERT_TRUE(panel.graphs.has_value());
  EXPECT_FLOAT_EQ(panel.graphs->area.width, 390 - 20 - 14 - 34);
  EXPECT_LT(panel.panel.Bottom(), 693);
}

TEST_P(DesktopUiStatisticsTest, PointingAtAGraphReadsThatSecond) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  ASSERT_TRUE(Current().statistics_panel->graphs.has_value());
  const Rect area = Current().statistics_panel->graphs->area;
  EXPECT_FALSE(Current().statistics_panel->graphs->reading_x.has_value());
  Handle(Motion(area.Centre()));
  EXPECT_TRUE(Current().statistics_panel->graphs->reading_x.has_value());
  Handle(Motion({area.x - 40, area.Centre().y}));
  EXPECT_FALSE(Current().statistics_panel->graphs->reading_x.has_value());
}

TEST_P(DesktopUiStatisticsTest, TheCopyButtonCopiesEveryRow) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  ASSERT_TRUE(Current().statistics_panel->copy.has_value());
  const Point copy = Current().statistics_panel->copy->hit.Centre();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, copy));
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, copy));
  EXPECT_NE(copied_.find("1920 × 1080"), std::string::npos) << copied_;
  EXPECT_NE(copied_.find("7f3a91c2"), std::string::npos) << copied_;
  EXPECT_TRUE(Current().statistics_panel->copied);
  Wait(1400);
  EXPECT_FALSE(Current().statistics_panel->copied);
}

TEST_P(DesktopUiStatisticsTest, TheCloseButtonClosesThePanel) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  const Point close = Current().statistics_panel->close.hit.Centre();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, close));
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, close));
  EXPECT_FALSE(Current().statistics_panel.has_value());
  EXPECT_FALSE(rig_->ui->WantsStatistics());
}

TEST_P(DesktopUiStatisticsTest, AScreenReaderCanReadAndCloseThePanel) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  OpenPanel();
  const AccessibilityTree tree = Tree();
  const AccessibleNode* panel = tree.Find(kAccessibleStatisticsId);
  ASSERT_NE(panel, nullptr);
  EXPECT_EQ(panel->name, "Statistics");
  EXPECT_NE(panel->description.find("7f3a91c2"), std::string::npos)
      << panel->description;
  const auto close = IntentForAction(tree, kAccessibleStatisticsCloseId,
                                     AccessibleAction::kPress);
  ASSERT_TRUE(close.has_value());
  Send(*close);
  Draw();
  EXPECT_FALSE(Current().statistics_panel.has_value());
  EXPECT_EQ(Tree().Find(kAccessibleStatisticsId), nullptr);
}

TEST_P(DesktopUiStatisticsTest, AScreenReaderHearsHowFarTheCodeIs) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  Handle(Press(SDLK_UP));
  const AccessibilityTree tree = Tree();
  const AccessibleNode* code = tree.Find(kAccessibleStatisticsCodeId);
  ASSERT_NE(code, nullptr);
  EXPECT_FALSE(code->name.empty());
  EXPECT_NE(code->value_text.find('1'), std::string::npos) << code->value_text;
}

TEST_P(DesktopUiStatisticsTest, AWrongArrowClearsTheSquares) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  ShowCode();
  Handle(Press(SDLK_UP));
  Handle(Press(SDLK_UP));
  ASSERT_TRUE(CodeShown());
  EXPECT_EQ(Current().statistics_code->result,
            umbra::ui::StatisticsCodeResult::kWrong);
  Wait(420);
  EXPECT_EQ(Entered(), 0U);
  EXPECT_TRUE(CodeShown());
}

TEST_P(DesktopUiStatisticsTest, ThePanelStaysClearOfTheControlBar) {
  for (const Size size : {Size{480, 270}, Size{600, 338}, Size{620, 349},
                          Size{960, 540}, Size{1280, 720}, Size{500, 900}}) {
    if (!SetUpPlayer(static_cast<std::int32_t>(size.width),
                     static_cast<std::int32_t>(size.height))) {
      return;
    }
    OpenPanel();
    ASSERT_TRUE(Current().statistics_panel.has_value()) << size.width;
    ASSERT_FALSE(Current().band.Empty()) << size.width;
    EXPECT_LE(Current().statistics_panel->panel.Bottom(), Current().band.y)
        << size.width << "x" << size.height;
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, DesktopUiStatisticsTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return std::string(penumbra::desktop::testing::BackendName(info.param));
    });

}
}
