#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/strings/str_cat.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "offscreen_presenter.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/theme_files.h"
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

class SilentBridge : public AccessibilityBridge {
 public:
  void Apply(const AccessibilityTree& tree,
             const AccessibilityUpdate& update) override {
    static_cast<void>(tree);
    static_cast<void>(update);
  }
};

struct LookCase {
  std::string_view theme;
  StatisticsSurface surface;
  float radius;
  float corner_x;
  float corner_y;
};

class DesktopUiStatisticsTest : public UiGpuTest {
 protected:
  [[nodiscard]] bool SetUpPlayer(std::int32_t width, std::int32_t height,
                                 bool offered = true) {
    RigOptions options;
    options.width = width;
    options.height = height;
    options.config.statistics = offered;
    return SetUpRig(std::move(options));
  }

  [[nodiscard]] bool SetUpThemed(std::string_view theme, std::int32_t width,
                                 std::int32_t height) {
    const std::optional<std::string> bundle = ReadFile(
        std::string(LUX_UI_THEME_DIR) + "/" + std::string(theme) + ".lux");
    std::vector<umbra::theme::Diagnostic> diagnostics;
    const std::shared_ptr<umbra::theme::ThemeFeed> feed =
        bundle.has_value()
            ? umbra::theme::LoadThemeBundle(
                  *bundle, umbra::theme::EmbeddedContract(), {}, diagnostics)
            : nullptr;
    EXPECT_NE(feed, nullptr) << theme;
    if (feed == nullptr) {
      return false;
    }
    RigOptions options;
    options.width = width;
    options.height = height;
    options.config.statistics = true;
    options.config.theme_layout =
        feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = feed;
    options.ui.contexts.scheme = "dark";
    return SetUpRig(std::move(options));
  }

  [[nodiscard]] bool SetUpRig(RigOptions options) {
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

  template <typename Command>
  [[nodiscard]] std::size_t Drawn() const {
    std::size_t count = 0;
    for (const DrawCommand& command : rig_->ui->GetDrawList().Commands()) {
      count += std::holds_alternative<Command>(command) ? 1U : 0U;
    }
    return count;
  }

  void ExpectPicture(const std::string& name) {
    const std::string suffix =
        GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
            ? std::string()
            : absl::StrCat("_",
                           penumbra::desktop::testing::BackendName(GetParam()));
    ExpectGolden(name, rig_->Render(), suffix);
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
  if (!SetUpThemed("daylight", 960, 540)) {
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
  if (!SetUpThemed("daylight", 600, 338)) {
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
  ASSERT_FALSE(panel.rows.empty());
  EXPECT_FLOAT_EQ(panel.rows.front().font_size, 12);
}

TEST_P(DesktopUiStatisticsTest, AVerticalFingerDragScrollsTheSmallPanel) {
  if (!SetUpPlayer(400, 225)) {
    return;
  }
  OpenPanel();
  ASSERT_TRUE(Current().statistics_panel.has_value());
  ASSERT_GT(Current().statistics_panel->content_height,
            Current().statistics_panel->panel.height);
  const Point start{160, 140};
  const Point end{160, 108};
  EXPECT_TRUE(Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, start, SDL_BUTTON_LEFT,
                            SDL_TOUCH_MOUSEID)));
  EXPECT_TRUE(Handle(Motion(end, SDL_TOUCH_MOUSEID)));
  EXPECT_TRUE(Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, end, SDL_BUTTON_LEFT,
                            SDL_TOUCH_MOUSEID)));
  ASSERT_TRUE(Current().statistics_panel.has_value());
  EXPECT_FLOAT_EQ(Current().statistics_panel->scroll, 32);
}

TEST_P(DesktopUiStatisticsTest, AnUprightPlayerKeepsTheGraphsBelowTheRows) {
  if (!SetUpThemed("daylight", 390, 693)) {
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

TEST_P(DesktopUiStatisticsTest, EachThemeSetsThePanelOnItsOwnSurface) {
  constexpr std::array<LookCase, 4> kCases = {{
      {.theme = "dawn",
       .surface = StatisticsSurface::kBare,
       .radius = 0,
       .corner_x = 18,
       .corner_y = 14},
      {.theme = "lumen",
       .surface = StatisticsSurface::kBox,
       .radius = 16,
       .corner_x = 18,
       .corner_y = 18},
      {.theme = "opal",
       .surface = StatisticsSurface::kGlass,
       .radius = 20,
       .corner_x = 18,
       .corner_y = 18},
      {.theme = "laser",
       .surface = StatisticsSurface::kCorner,
       .radius = 14,
       .corner_x = 0,
       .corner_y = 0},
  }};
  for (const LookCase& look : kCases) {
    SCOPED_TRACE(look.theme);
    if (!SetUpThemed(look.theme, 960, 540)) {
      return;
    }
    OpenPanel();
    const auto& panel = Current().statistics_panel;
    ASSERT_TRUE(panel.has_value());
    EXPECT_EQ(panel->surface, look.surface);
    EXPECT_FLOAT_EQ(panel->radius, look.radius);
    EXPECT_FLOAT_EQ(panel->panel.x, look.corner_x);
    EXPECT_FLOAT_EQ(panel->panel.y, look.corner_y);
    EXPECT_EQ(Drawn<FadeCommand>(),
              look.surface == StatisticsSurface::kBare ? 1U : 0U);
    ASSERT_TRUE(panel->graphs.has_value());
    EXPECT_EQ(panel->graphs->filled, look.surface != StatisticsSurface::kBare);
    ASSERT_TRUE(panel->copy.has_value());
    EXPECT_TRUE(panel->panel.Contains(panel->close.box.Centre()));
    EXPECT_TRUE(panel->panel.Contains(panel->copy->box.Centre()));
    rig_.reset();
  }
}

TEST_P(DesktopUiStatisticsTest, AGlassThemeFillsTheSquaresDarker) {
  for (const std::string_view theme : {"opal", "lumen"}) {
    SCOPED_TRACE(theme);
    if (!SetUpThemed(theme, 960, 540)) {
      return;
    }
    ShowCode();
    ASSERT_TRUE(Current().statistics_code.has_value());
    EXPECT_EQ(Current().statistics_code->surface,
              theme == std::string_view("opal") ? StatisticsSurface::kGlass
                                                : StatisticsSurface::kBox);
    rig_.reset();
  }
}

TEST_P(DesktopUiStatisticsTest, ABareLookShadesPastThePanelAndFadesOut) {
  if (!SetUpThemed("dawn", 960, 540)) {
    return;
  }
  OpenPanel();
  const auto& panel = Current().statistics_panel;
  ASSERT_TRUE(panel.has_value());
  EXPECT_FLOAT_EQ(panel->shade.x, 0);
  EXPECT_FLOAT_EQ(panel->shade.y, 0);
  EXPECT_FLOAT_EQ(panel->shade.Right(), panel->panel.Right() + 142);
  EXPECT_FLOAT_EQ(panel->shade.Bottom(), panel->panel.Bottom() + 120);
  EXPECT_FLOAT_EQ(panel->shade_fade_right, 170);
  EXPECT_FLOAT_EQ(panel->shade_fade_bottom, 132);
}

TEST_P(DesktopUiStatisticsTest, AGlassLookTurnsSolidWithoutGlass) {
  if (!SetUpThemed("opal", 960, 540)) {
    return;
  }
  rig_->ui->SetGlassSurfaces(true);
  OpenPanel();
  const auto glass_of_the_panel = [this] {
    for (const DrawCommand& command : rig_->ui->GetDrawList().Commands()) {
      if (const auto* glass = std::get_if<GlassCommand>(&command);
          glass != nullptr &&
          glass->rect == Current().statistics_panel->panel) {
        return std::optional<GlassCommand>(*glass);
      }
    }
    return std::optional<GlassCommand>();
  };
  const std::optional<GlassCommand> glass = glass_of_the_panel();
  ASSERT_TRUE(glass.has_value());
  EXPECT_EQ(glass->blur_radius, 22.0F);
  EXPECT_FLOAT_EQ(glass->radius, 20);
  rig_->ui->SetGlassSurfaces(false);
  Wait(20);
  EXPECT_FALSE(glass_of_the_panel().has_value());
}

TEST_P(DesktopUiStatisticsTest, ASmallPlayerUsesThePlainFillInEveryTheme) {
  if (!SetUpThemed("laser", 400, 225)) {
    return;
  }
  OpenPanel();
  const auto& panel = Current().statistics_panel;
  ASSERT_TRUE(panel.has_value());
  EXPECT_TRUE(panel->small);
  EXPECT_EQ(panel->surface, StatisticsSurface::kBox);
  EXPECT_FLOAT_EQ(panel->radius, 0);
  EXPECT_FLOAT_EQ(panel->panel.width, 400);
}

TEST_P(DesktopUiStatisticsTest, ADetailedThemeOpensThePanelFromSettings) {
  if (!SetUpThemed("lumen", 960, 540)) {
    return;
  }
  Send(umbra::ui::OpenMenu{});
  Draw();
  ASSERT_TRUE(Current().menu.has_value());
  const auto& rows = Current().menu->rows;
  ASSERT_FALSE(rows.empty());
  ASSERT_TRUE(rows.back().leading.has_value());
  EXPECT_EQ(rows.back().leading->icon, IconId::kStats);
  const Point entry = rows.back().hit.Centre();
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_DOWN, entry));
  Handle(Button(SDL_EVENT_MOUSE_BUTTON_UP, entry));
  rig_->ui->SetStatistics(SomeReadings());
  Draw();
  EXPECT_FALSE(MenuShown());
  EXPECT_TRUE(rig_->ui->WantsStatistics());
  EXPECT_TRUE(Current().statistics_panel.has_value());
}

TEST_P(DesktopUiStatisticsTest, AScreenReaderCanCopyThePanel) {
  if (!SetUpPlayer(960, 540)) {
    return;
  }
  rig_->ui->SetAccessibilityBridge(std::make_unique<SilentBridge>());
  OpenPanel();
  const AccessibilityTree tree = Tree();
  const AccessibleNode* copy = tree.Find(kAccessibleStatisticsCopyId);
  ASSERT_NE(copy, nullptr);
  EXPECT_EQ(copy->name, "Copy all");
  EXPECT_TRUE(copy->Supports(AccessibleAction::kPress));
  Wait(20);
  EXPECT_TRUE(
      rig_->ui->HandleAccessibilityRequest({.id = kAccessibleStatisticsCopyId,
                                            .action = AccessibleAction::kPress,
                                            .value = std::nullopt}));
  Draw();
  EXPECT_NE(copied_.find("7f3a91c2"), std::string::npos) << copied_;
  EXPECT_EQ(Tree().Find(kAccessibleStatisticsCopyId)->name, "Copied");
}

TEST_P(DesktopUiStatisticsTest, ThePanelMatchesItsReferencePictures) {
  struct Shot {
    std::string_view theme;
    std::int32_t width;
    std::int32_t height;
  };
  constexpr std::array<Shot, 7> kShots = {
      {{.theme = "dawn", .width = 960, .height = 540},
       {.theme = "lumen", .width = 960, .height = 540},
       {.theme = "opal", .width = 960, .height = 540},
       {.theme = "laser", .width = 960, .height = 540},
       {.theme = "lumen", .width = 600, .height = 338},
       {.theme = "lumen", .width = 400, .height = 225},
       {.theme = "lumen", .width = 390, .height = 693}}};
  for (const Shot& shot : kShots) {
    const std::string name =
        absl::StrCat("statistics_", shot.theme, "_", shot.width);
    SCOPED_TRACE(name);
    if (!SetUpThemed(shot.theme, shot.width, shot.height)) {
      return;
    }
    OpenPanel();
    ExpectPicture(name);
    rig_.reset();
  }
}

TEST_P(DesktopUiStatisticsTest, TheSquaresMatchTheirReferencePictures) {
  constexpr std::array<std::pair<std::int32_t, std::int32_t>, 3> kSizes = {
      {{960, 540}, {600, 338}, {390, 693}}};
  for (const auto& [width, height] : kSizes) {
    const std::string name = absl::StrCat("statistics_squares_", width);
    SCOPED_TRACE(name);
    if (!SetUpThemed("lumen", width, height)) {
      return;
    }
    ShowCode();
    Handle(Press(SDLK_UP));
    Wait(400);
    EXPECT_FALSE(Current().volume_hover.has_value());
    ExpectPicture(name);
    rig_.reset();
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
