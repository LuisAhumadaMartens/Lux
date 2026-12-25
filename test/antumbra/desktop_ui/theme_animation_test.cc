#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>

#include "committed_theme.h"
#include "driver_harness.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/desktop_ui.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/base/error_catalogue.h"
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

class DesktopUiAnimationTest : public UiGpuTest {
 protected:
  static DesktopTheme Theme(const std::string& name) {
    const std::optional<DesktopTheme> theme = testing::CommittedTheme(name);
    EXPECT_TRUE(theme.has_value()) << name;
    return theme.value_or(DesktopTheme{});
  }

  static RigOptions Edge() {
    const DesktopTheme theme = Theme("edge");
    RigOptions options;
    options.ui.theme = theme.feed;
    options.config.theme_layout = theme.layout;
    return options;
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

  ASSERT_TRUE(rig->ui->SetTheme(Theme("classic").feed, {}).ok());
  EXPECT_EQ(rig->harness.Driver().Config().animated_slots, 0);
  EXPECT_EQ(rig->harness.Driver().Config().reduced_animation_slots, 0);
}

TEST_P(DesktopUiAnimationTest, ControlsAppearingMatchTheTheme) {
  ExpectFrames(kShow);
}

TEST_P(DesktopUiAnimationTest, ASeekShowsItsFeedback) { ExpectFrames(kSeek); }

TEST_P(DesktopUiAnimationTest, TheFullscreenIconMorphs) {
  ExpectFrames(kFullscreen);
}

TEST_P(DesktopUiAnimationTest, TheErrorIconFadesIn) { ExpectFrames(kError); }

INSTANTIATE_TEST_SUITE_P(
    Presenters, DesktopUiAnimationTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
