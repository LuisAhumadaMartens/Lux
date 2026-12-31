#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "committed_theme.h"
#include "driver_harness.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/desktop_ui.h"
#include "lux/desktop_ui/playback_pressure.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/ambient_fill.h"
#include "penumbra/desktop/video/presenter.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/player/port_access.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::RgbaImage;
using testing::DriverHarness;
using testing::ExpectGolden;
using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;
using umbra::ui::AnimationSlot;

constexpr int kSettleMillis = 1000;
constexpr int kLoopStepMillis = 300;
constexpr int kSpinnerDelayMillis = 600;
constexpr int kPastLateFrameHoldMillis = 5000;

struct Moment {
  const char* name;
  void (*arrange)(DriverHarness&);
  void (*trigger)(DriverHarness&);
  int at_millis;
};

void Show(DriverHarness& harness) { harness.Send(umbra::ui::FocusChrome{}); }

void SeekForward(DriverHarness& harness) {
  harness.Send(umbra::ui::SeekSteps{.steps = 1});
}

void EnterFullscreen(DriverHarness& harness) {
  harness.Send(umbra::ui::PresentationChanged{
      .mode = umbra::ui::PresentationMode::kFullscreen});
}

void Fail(DriverHarness& harness) {
  harness.Send(umbra::ui::PlaybackFailed{
      .code = umbra::base::ErrorCode::kNetworkTimeout});
}

const Moment kShow{.name = "animation_controls_show",
                   .arrange = testing::ControlsHidden<DriverHarness>,
                   .trigger = Show,
                   .at_millis = 60};
const Moment kSeek{.name = "animation_seek",
                   .arrange = testing::Playing<DriverHarness>,
                   .trigger = SeekForward,
                   .at_millis = 160};
const Moment kFullscreen{.name = "animation_fullscreen",
                         .arrange = testing::Paused<DriverHarness>,
                         .trigger = EnterFullscreen,
                         .at_millis = 60};
const Moment kError{.name = "animation_error",
                    .arrange = testing::Playing<DriverHarness>,
                    .trigger = Fail,
                    .at_millis = 160};

struct Pressure {
  penumbra::desktop::AmbientConditions machine;
  umbra::player::internal::PlaybackPressure playback;
};

struct Signal {
  const char* name;
  void (*set)(Pressure&, bool);
};

constexpr std::array<Signal, 5> kSignals{
    {{.name = "late video frame",
      .set =
          [](Pressure& pressure, bool on) {
            pressure.playback.late_video_reports += on ? 1 : 0;
          }},
     {.name = "constrained player memory",
      .set = [](Pressure& pressure,
                bool on) { pressure.playback.memory_constrained = on; }},
     {.name = "low machine memory",
      .set = [](Pressure& pressure,
                bool on) { pressure.machine.low_memory = on; }},
     {.name = "power saving",
      .set = [](Pressure& pressure,
                bool on) { pressure.machine.power_saving = on; }},
     {.name = "thermal pressure", .set = [](Pressure& pressure, bool on) {
        pressure.machine.thermal_pressure = on;
      }}}};

class PressureSource {
 public:
  void Report(DriverHarness& harness) {
    reporter_.SetConditionsReader([this] { return pressure.machine; });
    reporter_.Report(harness.Driver(), pressure.playback);
  }

  void Apply(const Signal& signal, bool on, DriverHarness& harness) {
    signal.set(pressure, on);
    Report(harness);
  }

  Pressure pressure;

 private:
  PlaybackPressureReporter reporter_{{}};
};

std::string FixtureText(const std::string& name) {
  const std::optional<std::string> text =
      testing::ReadFile(std::string(LUX_UI_ANIMATION_FIXTURE_DIR) + "/" + name);
  EXPECT_TRUE(text.has_value()) << name;
  return text.value_or(std::string{});
}

DesktopTheme EdgeWithLoadingLoop() {
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::optional<std::string> bundle =
      testing::ReadFile(std::string(LUX_UI_THEME_DIR) + "/laser.lux");
  EXPECT_TRUE(bundle.has_value());
  std::optional<umbra::theme::ThemeFiles> files =
      umbra::theme::UnpackBundle(bundle.value_or(std::string{}), diagnostics);
  EXPECT_TRUE(files.has_value());
  if (!files.has_value()) {
    return {};
  }
  const std::string fixture = FixtureText("loading.json");
  const std::string member = R"("loading")";
  const std::size_t first = fixture.find(member);
  const std::size_t last = fixture.rfind('}', fixture.rfind('}') - 1);
  std::string& manifest = (*files)["theme.json"];
  const std::size_t animations = manifest.find(R"("animations")");
  EXPECT_NE(first, std::string::npos);
  EXPECT_NE(animations, std::string::npos);
  if (first == std::string::npos || animations == std::string::npos) {
    return {};
  }
  manifest.insert(manifest.find('{', animations) + 1,
                  fixture.substr(first, last - first) + ",");
  (*files)["icons/spinner.svg"] = FixtureText("icons/spinner.svg");
  EXPECT_TRUE(umbra::theme::NormaliseSvgFiles(*files, diagnostics));
  const std::optional<std::string> packed =
      umbra::theme::PackBundle(*files, diagnostics);
  EXPECT_TRUE(packed.has_value());
  DesktopTheme theme;
  theme.feed = umbra::theme::LoadThemeBundle(packed.value_or(std::string{}),
                                             umbra::theme::EmbeddedContract(),
                                             {}, diagnostics);
  EXPECT_NE(theme.feed, nullptr);
  for (const umbra::theme::Diagnostic& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.severity, umbra::theme::Severity::kError)
        << diagnostic.rule << ' ' << diagnostic.member << ' '
        << diagnostic.message;
  }
  if (theme.feed != nullptr) {
    theme.layout = theme.feed->SelectLayout("desktop", {}, diagnostics);
  }
  return theme;
}

class DesktopUiAnimationTest : public UiGpuTest {
 protected:
  static DesktopTheme Theme(const std::string& name) {
    const std::optional<DesktopTheme> theme = testing::CommittedTheme(name);
    EXPECT_TRUE(theme.has_value()) << name;
    return theme.value_or(DesktopTheme{});
  }

  static RigOptions Options(const DesktopTheme& theme) {
    RigOptions options;
    options.ui.theme = theme.feed;
    options.config.theme_layout = theme.layout;
    return options;
  }

  static RigOptions Edge() { return Options(Theme("laser")); }

  static std::unique_ptr<Rig> PressedRig(const RigOptions& options) {
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig != nullptr) {
      rig->harness.Send(
          umbra::ui::AnimationEnvironmentChanged{.power_saving = true});
    }
    return rig;
  }

  static bool Same(const RgbaImage& first, const RgbaImage& second) {
    return first.size == second.size &&
           testing::Compare(first, second, testing::kPerPixelThreshold)
                   .exceeding_fraction == 0;
  }

  static void ExpectFrames(const Moment& moment) {
    std::unique_ptr<Rig> rig = MakeRig(Edge());
    if (rig == nullptr) {
      return;
    }
    moment.arrange(rig->harness);
    static_cast<void>(rig->Render());
    moment.trigger(rig->harness);
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(moment.at_millis);
    const RgbaImage middle = rig->Render();
    ExpectGolden(moment.name, middle);
    rig->harness.AdvanceMillis(kSettleMillis - moment.at_millis);
    const RgbaImage finished = rig->Render();
    EXPECT_FALSE(Same(middle, finished)) << moment.name;

    std::unique_ptr<Rig> skipping = MakeRig(Edge());
    if (skipping == nullptr) {
      return;
    }
    skipping->harness.Send(
        umbra::ui::AnimationEnvironmentChanged{.power_saving = true});
    moment.arrange(skipping->harness);
    static_cast<void>(skipping->Render());
    moment.trigger(skipping->harness);
    static_cast<void>(skipping->Render());
    skipping->harness.AdvanceMillis(moment.at_millis);
    static_cast<void>(skipping->Render());
    skipping->harness.AdvanceMillis(kSettleMillis - moment.at_millis);
    const RgbaImage settled = skipping->Render();
    EXPECT_TRUE(Same(settled, finished)) << moment.name;
  }
};

TEST_P(DesktopUiAnimationTest, ReportsTheSlotsTheThemeAnimates) {
  std::unique_ptr<Rig> rig = MakeRig(Edge());
  if (rig == nullptr) {
    return;
  }
  const umbra::ui::UiConfig config = rig->harness.Driver().Config();
  for (const AnimationSlot slot :
       {AnimationSlot::kControlsShow, AnimationSlot::kSeek,
        AnimationSlot::kFullscreenToggle, AnimationSlot::kError}) {
    EXPECT_NE(config.animated_slots & umbra::ui::AnimationSlotBit(slot), 0)
        << umbra::ui::AnimationSlotName(slot);
  }
  EXPECT_NE(config.reduced_animation_slots &
                umbra::ui::AnimationSlotBit(AnimationSlot::kControlsShow),
            0);
  EXPECT_EQ(config.reduced_animation_slots &
                umbra::ui::AnimationSlotBit(AnimationSlot::kSeek),
            0);

  rig->ui->SetReducedMotion(true);
  EXPECT_EQ(rig->harness.Driver().Config().animated_slots,
            config.animated_slots);
  EXPECT_EQ(rig->harness.Driver().Config().reduced_animation_slots,
            config.reduced_animation_slots);

  ASSERT_TRUE(rig->ui->SetTheme(Theme("daylight").feed, {}).ok());
  EXPECT_EQ(rig->harness.Driver().Config().animated_slots, 0);
  EXPECT_EQ(rig->harness.Driver().Config().reduced_animation_slots, 0);
}

TEST_P(DesktopUiAnimationTest, AThemeWithSpacingUsesTheUprightBar) {
  for (const bool spaced : {true, false}) {
    SCOPED_TRACE(spaced);
    RigOptions options = Edge();
    options.width = 360;
    options.height = 640;
    if (spaced) {
      options.config.control_spacing = umbra::ui::ControlSpacing{
          .gap_px = 16, .row_gap_px = 12, .side_px = 20, .bottom_px = 14};
    }
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    static_cast<void>(rig->Render());
    EXPECT_EQ(rig->harness.Driver().Config().viewport_controls,
              spaced ? umbra::ui::ViewportControls::kUpright
                     : umbra::ui::ViewportControls::kSmall);
  }
}

TEST_P(DesktopUiAnimationTest, TheMenuFollowsTheThemeInUse) {
  std::unique_ptr<Rig> rig = MakeRig(Edge());
  if (rig == nullptr) {
    return;
  }
  ASSERT_TRUE(rig->ui->SetTheme(Theme("dawn").feed, {}).ok());
  static_cast<void>(rig->Render());
  EXPECT_TRUE(rig->harness.Driver().Config().themed_menu);
  ASSERT_TRUE(rig->ui->SetTheme(Theme("daylight").feed, {}).ok());
  static_cast<void>(rig->Render());
  EXPECT_FALSE(rig->harness.Driver().Config().themed_menu);
}

TEST_P(DesktopUiAnimationTest, ControlsAppearingMatchTheTheme) {
  ExpectFrames(kShow);
}

TEST_P(DesktopUiAnimationTest, ASeekShowsItsFeedback) { ExpectFrames(kSeek); }

TEST_P(DesktopUiAnimationTest, TheFullscreenIconMorphs) {
  ExpectFrames(kFullscreen);
}

TEST_P(DesktopUiAnimationTest, TheErrorIconFadesIn) { ExpectFrames(kError); }

TEST_P(DesktopUiAnimationTest, PressureEndsTheRunningTransition) {
  for (const Signal& signal : kSignals) {
    SCOPED_TRACE(signal.name);
    std::unique_ptr<Rig> rig = MakeRig(Edge());
    std::unique_ptr<Rig> pressed = PressedRig(Edge());
    if (rig == nullptr || pressed == nullptr) {
      return;
    }
    PressureSource source;
    source.Report(rig->harness);
    const auto start = [](Rig& target) {
      kFullscreen.arrange(target.harness);
      static_cast<void>(target.Render());
      kFullscreen.trigger(target.harness);
      static_cast<void>(target.Render());
      target.harness.AdvanceMillis(kFullscreen.at_millis);
      return target.Render();
    };
    const RgbaImage running = start(*rig);
    const RgbaImage end_state = start(*pressed);
    EXPECT_FALSE(Same(running, end_state));

    source.Apply(signal, true, rig->harness);
    EXPECT_TRUE(Same(rig->Render(), end_state));

    source.Apply(signal, false, rig->harness);
    rig->harness.AdvanceMillis(kPastLateFrameHoldMillis);
    static_cast<void>(rig->Render());
    rig->harness.Send(umbra::ui::PresentationChanged{
        .mode = umbra::ui::PresentationMode::kInline});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(kFullscreen.at_millis);
    const RgbaImage resumed = rig->Render();
    rig->harness.AdvanceMillis(kSettleMillis);
    EXPECT_FALSE(Same(resumed, rig->Render()));
  }
}

TEST_P(DesktopUiAnimationTest, PressureLeavesTheLoadingLoopOnItsStillIcon) {
  const DesktopTheme theme = EdgeWithLoadingLoop();
  ASSERT_NE(theme.feed, nullptr);
  for (const Signal& signal : kSignals) {
    SCOPED_TRACE(signal.name);
    std::unique_ptr<Rig> rig = MakeRig(Options(theme));
    std::unique_ptr<Rig> pressed = PressedRig(Options(theme));
    if (rig == nullptr || pressed == nullptr) {
      return;
    }
    PressureSource source;
    source.Report(rig->harness);
    const auto load = [](Rig& target) {
      target.harness.Send(umbra::ui::LoadStarted{});
      target.harness.AdvanceMillis(kSpinnerDelayMillis);
      const RgbaImage first = target.Render();
      target.harness.AdvanceMillis(kLoopStepMillis);
      return std::pair{first, target.Render()};
    };
    const auto [first, turned] = load(*rig);
    EXPECT_FALSE(Same(first, turned));
    const RgbaImage still_icon = load(*pressed).second;

    source.Apply(signal, true, rig->harness);
    const RgbaImage still = rig->Render();
    ExpectGolden("animation_loading_still", still);
    EXPECT_TRUE(Same(still, still_icon));
    EXPECT_FALSE(Same(turned, still));
    rig->harness.AdvanceMillis(kLoopStepMillis);
    EXPECT_TRUE(Same(still, rig->Render()));

    source.Apply(signal, false, rig->harness);
    rig->harness.AdvanceMillis(kPastLateFrameHoldMillis);
    const RgbaImage resumed = rig->Render();
    rig->harness.AdvanceMillis(kLoopStepMillis);
    EXPECT_FALSE(Same(resumed, rig->Render()));
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, DesktopUiAnimationTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
