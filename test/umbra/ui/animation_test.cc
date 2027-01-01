#include "umbra/ui/animation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::ui {
namespace {

UiConfig Animated(std::uint16_t slots = kAllAnimationSlots) {
  UiConfig config;
  config.animated_slots = slots;
  return config;
}

std::vector<AnimationStart> Starts(Harness& harness) {
  return harness.Snapshot()->animations.starts;
}

class AnimationSlots : public testing::Test {
 protected:
  AnimationSlots() : harness_(Animated()) {
    harness_.Prepare(false);
    static_cast<void>(harness_.Snapshot());
  }

  Harness harness_;
};

TEST(AnimationSlotNames, ResolveBackToTheirSlot) {
  for (std::size_t index = 0; index < kAnimationSlotCount; ++index) {
    const auto slot = static_cast<AnimationSlot>(index);
    EXPECT_EQ(AnimationSlotNamed(AnimationSlotName(slot)), slot);
  }
  EXPECT_EQ(AnimationSlotNamed("controls"), std::nullopt);
  EXPECT_EQ(AnimationSlotNamed(""), std::nullopt);
}

TEST(AnimationSlotNames, FollowTheContract) {
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kControlsShow), "controls.show");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kControlsHide), "controls.hide");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kLoading), "loading");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kBuffering), "buffering");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kPlayPause), "playPause");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kVolume), "volume");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kCaptionsToggle),
            "captionsToggle");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kFullscreenToggle),
            "fullscreenToggle");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kSeek), "seek");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kScrub), "scrub");
  EXPECT_EQ(AnimationSlotName(AnimationSlot::kError), "error");
  EXPECT_EQ(AnimationDirectionName(AnimationDirection::kForwards), "forwards");
  EXPECT_EQ(AnimationDirectionName(AnimationDirection::kBackwards),
            "backwards");
}

TEST(AnimationTheme, AThemeWithNoAnimationsPublishesNoSlotStarts) {
  Harness harness(Animated(0));
  harness.Prepare(true);
  harness.Send(ToggleMute{});
  harness.Send(SeekSteps{.steps = -1});
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  harness.Send(CaptionsChanged{.showing = true, .animate = true});
  harness.AdvanceMillis(10'000);
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->animations.starts.empty());
  EXPECT_TRUE(snapshot->animations.loops.empty());
  EXPECT_TRUE(harness.State().animations.empty());
}

TEST(TelevisionChrome, AutoplayWaitsForTheRemote) {
  UiConfig config = Animated(AnimationSlotBit(AnimationSlot::kControlsShow) |
                             AnimationSlotBit(AnimationSlot::kControlsHide));
  config.layout = Layout::kTv;
  config.tv_animation_slots = config.animated_slots;
  Harness harness(config);
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(LoadStarted{.paused = false});
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(DurationChanged{.duration_us = 600'000'000});
  harness.Send(CanPlay{});
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(PlaybackStarted{});
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.chrome_visible);
  EXPECT_TRUE(snapshot->modes.chrome_waiting_for_tv_input);
  EXPECT_TRUE(snapshot->animations.starts.empty());
  harness.AdvanceMillis(5000);
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(Navigate{.direction = Direction::kRight});
  snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->modes.chrome_visible);
  EXPECT_FALSE(snapshot->modes.chrome_waiting_for_tv_input);
  ASSERT_EQ(snapshot->animations.starts.size(), 1U);
  EXPECT_EQ(snapshot->animations.starts.front().slot,
            AnimationSlot::kControlsShow);
  EXPECT_TRUE(snapshot->animations.starts.front().tv);
  harness.Send(Back{});
  snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.chrome_visible);
  ASSERT_EQ(snapshot->animations.starts.size(), 1U);
  EXPECT_EQ(snapshot->animations.starts.front().slot,
            AnimationSlot::kControlsHide);
  EXPECT_TRUE(snapshot->animations.starts.front().tv);
}

TEST(TelevisionChrome, PausedPlaybackOffersControls) {
  UiConfig config;
  config.layout = Layout::kTv;
  Harness harness(config);
  harness.Prepare(false);
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(ActivateFocused{});
  harness.Send(TogglePlay{});
  harness.Send(PlaybackStarted{});
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);

  harness.Send(LoadStarted{.paused = false});
  harness.Send(PlaybackStarted{});
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(PlaybackPaused{});
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
}

TEST(TelevisionChrome, AThemeWithoutAVariantUsesItsOrdinaryShow) {
  UiConfig config = Animated(AnimationSlotBit(AnimationSlot::kControlsShow));
  config.layout = Layout::kTv;
  Harness harness(config);
  harness.Send(LoadStarted{.paused = false});
  harness.Send(PlaybackStarted{});
  ASSERT_FALSE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(ActivateFocused{});
  const auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_FALSE(starts[0].tv);
  EXPECT_FALSE(starts[0].at_end);
}

TEST(TelevisionChrome, ReducedMotionTakesPrecedenceOnTheRemoteWake) {
  const auto show = AnimationSlotBit(AnimationSlot::kControlsShow);
  UiConfig config = Animated(show);
  config.layout = Layout::kTv;
  config.motion = MotionPreference::kReduced;
  config.reduced_animation_slots = show;
  config.tv_animation_slots = show;
  Harness harness(config);
  harness.Send(LoadStarted{.paused = false});
  harness.Send(PlaybackStarted{});
  ASSERT_FALSE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(ActivateFocused{});
  const auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_TRUE(starts[0].reduced);
  EXPECT_FALSE(starts[0].tv);
  EXPECT_FALSE(starts[0].at_end);
}

TEST(AnimationTheme, OnlyTheSlotsTheThemeAssignsStart) {
  Harness harness(Animated(AnimationSlotBit(AnimationSlot::kVolume)));
  harness.Prepare(false);
  static_cast<void>(harness.Snapshot());
  harness.Send(TogglePlay{});
  harness.Send(ToggleMute{});
  const auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kVolume);
}

TEST_F(AnimationSlots,
       PlayPauseRunsForwardsForTheFirstChangeAndBackwardsAfter) {
  harness_.Send(TogglePlay{});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kPlayPause);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_EQ(starts[0].control, ControlId::kPlayPause);
  EXPECT_EQ(starts[0].from, "icon.play");
  EXPECT_EQ(starts[0].to, "icon.pause");
  EXPECT_FALSE(starts[0].mirrored);
  EXPECT_FALSE(starts[0].at_end);
  harness_.Send(Pause{});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
  EXPECT_EQ(starts[0].from, "icon.pause");
  EXPECT_EQ(starts[0].to, "icon.play");
}

TEST_F(AnimationSlots, PlayPauseDoesNotRestartWhenTheIconIsUnchanged) {
  harness_.Send(TogglePlay{});
  static_cast<void>(Starts(harness_));
  harness_.Send(Play{});
  harness_.Send(PlaybackStarted{});
  EXPECT_TRUE(Starts(harness_).empty());
}

TEST_F(AnimationSlots, PlayPauseDirectionFollowsTheAdIconDuringAnAd) {
  harness_.Send(TogglePlay{});
  harness_.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  harness_.Send(AdPlaybackStarted{});
  static_cast<void>(Starts(harness_));
  harness_.Send(AdPlaybackPaused{});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kPlayPause);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
  EXPECT_EQ(starts[0].from, "icon.pause");
  EXPECT_EQ(starts[0].to, "icon.play");
}

TEST_F(AnimationSlots, AnUnreadStartJumpsToTheEndOnceAnimationsGiveWay) {
  harness_.Send(TogglePlay{});
  harness_.Send(FrameLate{});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_TRUE(starts[0].at_end);
}

TEST_F(AnimationSlots, AnUnreadStartIsDroppedWhenItsSlotIsNoLongerAssigned) {
  harness_.Send(TogglePlay{});
  harness_.Machine().SetConfig(Animated(0));
  EXPECT_TRUE(Starts(harness_).empty());
}

TEST_F(AnimationSlots, VolumeAlwaysRunsForwardsBetweenItsIcons) {
  harness_.Send(ToggleMute{});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kVolume);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_EQ(starts[0].control, ControlId::kMute);
  EXPECT_EQ(starts[0].from, "icon.volume_on");
  EXPECT_EQ(starts[0].to, "icon.volume_off");
  harness_.Send(ToggleMute{});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_EQ(starts[0].from, "icon.volume_off");
  EXPECT_EQ(starts[0].to, "icon.volume_on");
}

TEST_F(AnimationSlots, VolumeLevelChangesKeepingTheIconStartNothing) {
  harness_.Send(SetVolume{.volume = 0.8});
  harness_.Send(VolumeSteps{.steps = -2});
  EXPECT_TRUE(Starts(harness_).empty());
}

TEST_F(AnimationSlots, VolumeRunsWhenTheLevelDropsBelowHalf) {
  harness_.Send(SetVolume{.volume = 0.4});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kVolume);
  EXPECT_EQ(starts[0].from, "icon.volume_on");
  EXPECT_EQ(starts[0].to, "icon.volume_low");
}

TEST_F(AnimationSlots, FullscreenRunsForwardsEnteringAndBackwardsLeaving) {
  harness_.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kFullscreenToggle);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_EQ(starts[0].control, ControlId::kFullscreen);
  harness_.Send(PresentationChanged{.mode = PresentationMode::kInline});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
}

TEST_F(AnimationSlots, CaptionsRunForwardsWhenTurnedOnAndBackwardsWhenOff) {
  harness_.Send(CaptionsChanged{.showing = true, .animate = true});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kCaptionsToggle);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_FALSE(starts[0].control.has_value());
  harness_.Send(CaptionsChanged{.showing = true, .animate = true});
  EXPECT_TRUE(Starts(harness_).empty());
  harness_.Send(CaptionsChanged{.showing = false, .animate = true});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
}

TEST_F(AnimationSlots, CaptionsThatAppearWithoutATogglePlayNothing) {
  harness_.Send(CaptionsChanged{.showing = true, .animate = false});
  EXPECT_TRUE(Starts(harness_).empty());
  EXPECT_TRUE(harness_.State().captions);
  harness_.Send(LoadStarted{});
  EXPECT_FALSE(harness_.State().captions);
  EXPECT_TRUE(Starts(harness_).empty());
}

TEST_F(AnimationSlots, ScrubRunsForwardsWhenItStartsAndBackwardsWhenItEnds) {
  harness_.Send(ScrubBegin{.fraction = 0.25});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kScrub);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  harness_.Send(ScrubMove{.fraction = 0.5});
  EXPECT_TRUE(Starts(harness_).empty());
  harness_.Send(ScrubEnd{});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
  harness_.Send(ScrubBegin{.fraction = 0.25});
  static_cast<void>(Starts(harness_));
  harness_.Send(ScrubCancel{});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kBackwards);
}

TEST_F(AnimationSlots, ASeekBackwardsMirrorsAndOneForwardsDoesNot) {
  harness_.Send(SeekSteps{.steps = 1});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kSeek);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_FALSE(starts[0].mirrored);
  harness_.Send(SeekSteps{.steps = -1});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  EXPECT_TRUE(starts[0].mirrored);
}

TEST_F(AnimationSlots, ASeekTheUiRefusesStartsNothing) {
  Harness harness(Animated());
  harness.Send(SeekSteps{.steps = 1});
  EXPECT_TRUE(Starts(harness).empty());
}

TEST_F(AnimationSlots, ControlsHideAndShowRunForwardsEachTime) {
  harness_.Send(TogglePlay{});
  harness_.Send(PlaybackStarted{});
  static_cast<void>(Starts(harness_));
  harness_.AdvanceMillis(3000);
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kControlsHide);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
  harness_.Send(PointerActivity{});
  starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kControlsShow);
  EXPECT_EQ(starts[0].direction, AnimationDirection::kForwards);
}

TEST_F(AnimationSlots, WithTheControlsHiddenOnlyTheAlwaysRunningSlotsStart) {
  harness_.Send(TogglePlay{});
  harness_.Send(PlaybackStarted{});
  harness_.AdvanceMillis(3000);
  static_cast<void>(Starts(harness_));
  ASSERT_FALSE(harness_.Snapshot()->modes.chrome_visible);
  harness_.Send(VolumeChanged{.volume = 1, .muted = true});
  harness_.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  harness_.Send(CaptionsChanged{.showing = true, .animate = true});
  EXPECT_TRUE(Starts(harness_).empty());
  harness_.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 2U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kControlsShow);
  EXPECT_EQ(starts[1].slot, AnimationSlot::kError);
  EXPECT_EQ(starts[1].direction, AnimationDirection::kForwards);
}

TEST_F(AnimationSlots, LoadingAndBufferingLoopOnceTheSpinnerShows) {
  Harness harness(Animated());
  harness.Send(LoadStarted{});
  harness.AdvanceMillis(499);
  EXPECT_TRUE(harness.Snapshot()->animations.loops.empty());
  harness.AdvanceMillis(1);
  auto loops = harness.Snapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_EQ(loops[0].slot, AnimationSlot::kLoading);
  EXPECT_FALSE(loops[0].static_icon);
  harness.Send(DurationChanged{.duration_us = 600'000'000, .live = false});
  harness.Send(CanPlay{});
  harness.Send(TogglePlay{});
  harness.Send(PlaybackStarted{});
  EXPECT_TRUE(harness.Snapshot()->animations.loops.empty());
  harness.Send(Waiting{});
  harness.AdvanceMillis(500);
  loops = harness.Snapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_EQ(loops[0].slot, AnimationSlot::kBuffering);
  harness.Send(PlaybackStarted{});
  EXPECT_TRUE(harness.Snapshot()->animations.loops.empty());
}

TEST_F(AnimationSlots, LoopsRunWhileTheControlsAreHidden) {
  Harness harness(Animated());
  harness.Prepare(true);
  harness.AdvanceMillis(3000);
  ASSERT_FALSE(harness.Snapshot()->modes.chrome_visible);
  harness.Send(Waiting{});
  harness.AdvanceMillis(500);
  const auto loops = harness.Snapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_EQ(loops[0].slot, AnimationSlot::kBuffering);
}

TEST_F(AnimationSlots, AnErrorStartsOnceWhenTheMessageAppears) {
  harness_.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kError);
  harness_.Send(PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout});
  EXPECT_TRUE(Starts(harness_).empty());
}

TEST_F(AnimationSlots, TheStartCarriesTheUiClock) {
  harness_.AdvanceMillis(1234);
  harness_.Send(ToggleMute{});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].at_us, harness_.NowMicros());
}

TEST_F(AnimationSlots, StartsAreDeliveredOnceAndSequenced) {
  harness_.Send(ToggleMute{});
  harness_.Send(SeekSteps{.steps = 1});
  const auto first = harness_.Snapshot();
  ASSERT_EQ(first->animations.starts.size(), 2U);
  EXPECT_LT(first->animations.starts[0].sequence,
            first->animations.starts[1].sequence);
  const auto second = harness_.Snapshot();
  EXPECT_TRUE(second->animations.starts.empty());
  EXPECT_EQ(second->animations.version, first->animations.version);
  harness_.Send(ToggleMute{});
  const auto third = harness_.Snapshot();
  ASSERT_EQ(third->animations.starts.size(), 1U);
  EXPECT_GT(third->animations.starts[0].sequence,
            first->animations.starts[1].sequence);
  EXPECT_GT(third->animations.version, first->animations.version);
}

TEST_F(AnimationSlots, TheQueueKeepsTheNewestStartsWhenNobodyReadsIt) {
  for (std::size_t i = 0; i < 2 * kMaxPendingAnimations; ++i) {
    harness_.Send(ToggleMute{});
  }
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), kMaxPendingAnimations);
  for (std::size_t i = 1; i < starts.size(); ++i) {
    EXPECT_EQ(starts[i].sequence, starts[i - 1].sequence + 1);
  }
  EXPECT_EQ(starts.back().sequence, 2 * kMaxPendingAnimations);
}

TEST_F(AnimationSlots, ABackgroundedPlayerDoesNotAnimateExceptTheAlwaysSlots) {
  harness_.Send(AnimationEnvironmentChanged{.visible = false});
  harness_.Send(TogglePlay{});
  harness_.Send(ToggleMute{});
  harness_.Send(SeekSteps{.steps = 1});
  EXPECT_TRUE(Starts(harness_).empty());
  harness_.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  const auto starts = Starts(harness_);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].slot, AnimationSlot::kError);
  harness_.Send(AnimationEnvironmentChanged{.visible = true});
  harness_.Send(LoadStarted{.paused = false});
  harness_.Send(ToggleMute{});
  EXPECT_EQ(Starts(harness_).size(), 1U);
}

TEST_F(AnimationSlots, AnythingStartedInPictureInPictureWaitsForTheWindow) {
  harness_.Send(TogglePlay{});
  harness_.Send(PlaybackStarted{});
  static_cast<void>(Starts(harness_));
  harness_.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  EXPECT_TRUE(Starts(harness_).empty());
  harness_.Send(ToggleMute{});
  EXPECT_TRUE(Starts(harness_).empty());
}

struct GiveWayCase {
  const char* name;
  AnimationEnvironmentChanged environment;
};

class AnimationGiveWay : public testing::TestWithParam<GiveWayCase> {};

TEST_P(AnimationGiveWay, TransitionsArePublishedAtTheirEndState) {
  Harness harness(Animated());
  harness.Prepare(false);
  static_cast<void>(harness.Snapshot());
  harness.Send(TogglePlay{});
  EXPECT_FALSE(Starts(harness)[0].at_end);
  harness.Send(GetParam().environment);
  harness.Send(Pause{});
  harness.Send(ToggleMute{});
  harness.Send(SeekSteps{.steps = 1});
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->animations.give_way);
  ASSERT_EQ(snapshot->animations.starts.size(), 3U);
  for (const AnimationStart& start : snapshot->animations.starts) {
    EXPECT_TRUE(start.at_end) << AnimationSlotName(start.slot);
  }
  harness.Send(AnimationEnvironmentChanged{});
  harness.Send(Play{});
  const auto after = harness.Snapshot();
  EXPECT_FALSE(after->animations.give_way);
  ASSERT_EQ(after->animations.starts.size(), 1U);
  EXPECT_FALSE(after->animations.starts[0].at_end);
}

TEST_P(AnimationGiveWay, LoopsShowTheStaticIcon) {
  Harness harness(Animated());
  harness.Send(LoadStarted{});
  harness.Send(GetParam().environment);
  harness.AdvanceMillis(500);
  const auto loops = harness.Snapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_TRUE(loops[0].static_icon);
  harness.Send(AnimationEnvironmentChanged{});
  const auto resumed = harness.Snapshot()->animations.loops;
  ASSERT_EQ(resumed.size(), 1U);
  EXPECT_FALSE(resumed[0].static_icon);
}

INSTANTIATE_TEST_SUITE_P(
    Conditions, AnimationGiveWay,
    testing::Values(GiveWayCase{.name = "LowMemory",
                                .environment = {.low_memory = true,
                                                .power_saving = false,
                                                .thermal = false,
                                                .visible = true}},
                    GiveWayCase{.name = "PowerSaving",
                                .environment = {.low_memory = false,
                                                .power_saving = true,
                                                .thermal = false,
                                                .visible = true}},
                    GiveWayCase{.name = "Thermal",
                                .environment = {.low_memory = false,
                                                .power_saving = false,
                                                .thermal = true,
                                                .visible = true}}),
    [](const testing::TestParamInfo<GiveWayCase>& info) {
      return std::string(info.param.name);
    });

TEST(AnimationLateFrame, JumpsToTheEndForAWhileAndThenRecovers) {
  Harness harness(Animated());
  harness.Prepare(false);
  static_cast<void>(harness.Snapshot());
  harness.Send(FrameLate{});
  harness.Send(TogglePlay{});
  auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->animations.give_way);
  ASSERT_EQ(snapshot->animations.starts.size(), 1U);
  EXPECT_TRUE(snapshot->animations.starts[0].at_end);
  harness.AdvanceMillis(1999);
  EXPECT_TRUE(harness.Snapshot()->animations.give_way);
  harness.AdvanceMillis(1);
  snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->animations.give_way);
  harness.Send(Pause{});
  snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->animations.starts.size(), 1U);
  EXPECT_FALSE(snapshot->animations.starts[0].at_end);
}

TEST(AnimationLateFrame, ANewLateFrameExtendsTheHold) {
  Harness harness(Animated());
  harness.Send(FrameLate{});
  harness.AdvanceMillis(1500);
  harness.Send(FrameLate{});
  harness.AdvanceMillis(1500);
  EXPECT_TRUE(harness.Snapshot()->animations.give_way);
  harness.AdvanceMillis(500);
  EXPECT_FALSE(harness.Snapshot()->animations.give_way);
}

TEST(AnimationLateFrame, AStaleTimerDoesNotEndTheHold) {
  Harness harness(Animated());
  harness.Send(FrameLate{});
  harness.Send(TimerFired{.kind = TimerKind::kLateFrame, .generation = 999});
  EXPECT_TRUE(harness.Snapshot()->animations.give_way);
}

UiConfig ReducedVariants(
    std::uint16_t variants,
    MotionPreference motion = MotionPreference::kPlatform) {
  UiConfig config = Animated();
  config.reduced_animation_slots = variants;
  config.motion = motion;
  return config;
}

constexpr std::array<AnimationSlot, kAnimationSlotCount> kEverySlot = {
    AnimationSlot::kControlsShow,   AnimationSlot::kControlsHide,
    AnimationSlot::kLoading,        AnimationSlot::kBuffering,
    AnimationSlot::kPlayPause,      AnimationSlot::kVolume,
    AnimationSlot::kCaptionsToggle, AnimationSlot::kFullscreenToggle,
    AnimationSlot::kSeek,           AnimationSlot::kScrub,
    AnimationSlot::kError};

struct Played {
  std::map<AnimationSlot, AnimationStart> starts;
  std::map<AnimationSlot, AnimationLoop> loops;
};

Played PlayEverySlot(const UiConfig& config, bool system_reduced) {
  Harness harness(config);
  harness.Send(SystemMotionChanged{.reduced = system_reduced});
  Played played;
  const auto read = [&harness, &played] {
    const auto snapshot = harness.Snapshot();
    for (const AnimationStart& start : snapshot->animations.starts) {
      played.starts.insert_or_assign(start.slot, start);
    }
    for (const AnimationLoop& loop : snapshot->animations.loops) {
      played.loops.insert_or_assign(loop.slot, loop);
    }
  };
  harness.Send(LoadStarted{});
  harness.AdvanceMillis(600);
  read();
  harness.Prepare(true);
  read();
  harness.Send(Waiting{});
  harness.AdvanceMillis(600);
  read();
  harness.Send(PlaybackStarted{});
  harness.Send(PointerActivity{});
  read();
  harness.Send(TogglePlay{});
  harness.Send(ToggleMute{});
  harness.Send(SeekSteps{.steps = -1});
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  harness.Send(CaptionsChanged{.showing = true, .animate = true});
  read();
  harness.Send(Play{});
  harness.Send(PlaybackStarted{});
  harness.AdvanceMillis(10'000);
  read();
  harness.Send(PointerActivity{});
  read();
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  read();
  return played;
}

TEST(AnimationReducedMotion, ASlotWithoutAVariantIsPublishedAtItsEndState) {
  const Played played = PlayEverySlot(ReducedVariants(0), true);
  for (const AnimationSlot slot : kEverySlot) {
    SCOPED_TRACE(std::string(AnimationSlotName(slot)));
    if (slot == AnimationSlot::kLoading || slot == AnimationSlot::kBuffering) {
      ASSERT_TRUE(played.loops.contains(slot));
      EXPECT_TRUE(played.loops.at(slot).static_icon);
      EXPECT_FALSE(played.loops.at(slot).reduced);
    } else {
      ASSERT_TRUE(played.starts.contains(slot));
      EXPECT_TRUE(played.starts.at(slot).at_end);
      EXPECT_FALSE(played.starts.at(slot).reduced);
    }
  }
}

TEST(AnimationReducedMotion, ASlotWithAVariantPublishesTheVariant) {
  const Played played =
      PlayEverySlot(ReducedVariants(kAllAnimationSlots), true);
  for (const AnimationSlot slot : kEverySlot) {
    SCOPED_TRACE(std::string(AnimationSlotName(slot)));
    if (slot == AnimationSlot::kLoading || slot == AnimationSlot::kBuffering) {
      ASSERT_TRUE(played.loops.contains(slot));
      EXPECT_FALSE(played.loops.at(slot).static_icon);
      EXPECT_TRUE(played.loops.at(slot).reduced);
    } else {
      ASSERT_TRUE(played.starts.contains(slot));
      EXPECT_FALSE(played.starts.at(slot).at_end);
      EXPECT_TRUE(played.starts.at(slot).reduced);
    }
  }
}

TEST(AnimationReducedMotion, FullMotionNeverAsksForAVariant) {
  const Played played =
      PlayEverySlot(ReducedVariants(kAllAnimationSlots), false);
  EXPECT_EQ(played.starts.size() + played.loops.size(), kAnimationSlotCount);
  for (const auto& [slot, start] : played.starts) {
    SCOPED_TRACE(std::string(AnimationSlotName(slot)));
    EXPECT_FALSE(start.at_end);
    EXPECT_FALSE(start.reduced);
  }
  for (const auto& [slot, loop] : played.loops) {
    SCOPED_TRACE(std::string(AnimationSlotName(slot)));
    EXPECT_FALSE(loop.static_icon);
    EXPECT_FALSE(loop.reduced);
  }
}

struct MotionCase {
  std::string name;
  MotionPreference motion;
  bool system_reduced;
  bool reduced;
};

class AnimationMotionPreference : public testing::TestWithParam<MotionCase> {};

TEST_P(AnimationMotionPreference, DecidesBetweenTheSettingAndTheSystem) {
  const std::uint16_t volume = AnimationSlotBit(AnimationSlot::kVolume);
  Harness harness(ReducedVariants(volume, GetParam().motion));
  harness.Prepare(false);
  harness.Send(SystemMotionChanged{.reduced = GetParam().system_reduced});
  static_cast<void>(harness.Snapshot());
  harness.Send(ToggleMute{});
  const auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_EQ(starts[0].reduced, GetParam().reduced);
  EXPECT_FALSE(starts[0].at_end);
}

INSTANTIATE_TEST_SUITE_P(
    Preferences, AnimationMotionPreference,
    testing::Values(
        MotionCase{"PlatformFull", MotionPreference::kPlatform, false, false},
        MotionCase{"PlatformReduced", MotionPreference::kPlatform, true, true},
        MotionCase{"AlwaysReduced", MotionPreference::kReduced, false, true},
        MotionCase{"NeverReduced", MotionPreference::kFull, true, false}),
    [](const testing::TestParamInfo<MotionCase>& param) {
      return param.param.name;
    });

TEST(AnimationReducedMotion, AToggleTakesEffectOnTheNextSlotStart) {
  Harness harness(ReducedVariants(0));
  harness.Prepare(false);
  static_cast<void>(harness.Snapshot());
  harness.Send(ToggleMute{});
  harness.Send(SystemMotionChanged{.reduced = true});
  auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_FALSE(starts[0].at_end);
  harness.Send(ToggleMute{});
  starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_TRUE(starts[0].at_end);
  harness.Send(SystemMotionChanged{.reduced = false});
  harness.Send(ToggleMute{});
  starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_FALSE(starts[0].at_end);
}

TEST(AnimationReducedMotion, ARunningLoopFollowsTheSettingAtOnce) {
  Harness harness(ReducedVariants(0));
  harness.Send(LoadStarted{});
  harness.AdvanceMillis(600);
  auto snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->animations.loops.size(), 1U);
  EXPECT_FALSE(snapshot->animations.loops[0].static_icon);
  const std::uint64_t version = snapshot->animations.version;
  harness.SetConfig(ReducedVariants(0, MotionPreference::kReduced));
  snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->animations.loops.size(), 1U);
  EXPECT_TRUE(snapshot->animations.loops[0].static_icon);
  EXPECT_GT(snapshot->animations.version, version);
}

TEST(AnimationReducedMotion, GivingWayStillJumpsPastAVariant) {
  Harness harness(ReducedVariants(kAllAnimationSlots));
  harness.Prepare(false);
  harness.Send(SystemMotionChanged{.reduced = true});
  harness.Send(AnimationEnvironmentChanged{.low_memory = true});
  static_cast<void>(harness.Snapshot());
  harness.Send(ToggleMute{});
  const auto starts = Starts(harness);
  ASSERT_EQ(starts.size(), 1U);
  EXPECT_TRUE(starts[0].at_end);
  EXPECT_FALSE(starts[0].reduced);
}

std::vector<std::string> SpokenWhileLoadingAndStalling(bool reduced) {
  Harness harness(ReducedVariants(kAllAnimationSlots));
  harness.Send(SystemMotionChanged{.reduced = reduced});
  std::vector<std::string> spoken;
  const auto read = [&harness, &spoken] {
    const auto snapshot = harness.Snapshot();
    for (const Announcement& announcement : snapshot->announcements.queue) {
      spoken.push_back(announcement.key);
    }
    spoken.emplace_back(snapshot->modes.spinner ? "spinner" : "no spinner");
    spoken.push_back(std::to_string(static_cast<int>(snapshot->modes.phase)));
  };
  harness.Send(LoadStarted{});
  harness.AdvanceMillis(600);
  read();
  harness.Prepare(true);
  read();
  harness.Send(Waiting{});
  harness.AdvanceMillis(600);
  read();
  harness.Send(PlaybackStarted{});
  read();
  return spoken;
}

TEST(AnimationReducedMotion, LoadingAndBufferingSoundTheSame) {
  EXPECT_EQ(SpokenWhileLoadingAndStalling(true),
            SpokenWhileLoadingAndStalling(false));
}

TEST(AnimationJson, WritesStartsAndLoops) {
  Harness harness(Animated());
  harness.Prepare(false);
  static_cast<void>(harness.Snapshot());
  harness.AdvanceMillis(10);
  harness.Send(TogglePlay{});
  harness.Send(SeekSteps{.steps = -1});
  const std::string json = AnimationSectionToJson(*harness.Snapshot());
  EXPECT_NE(json.find("\"give_way\":false"), std::string::npos);
  EXPECT_NE(json.find("\"slot\":\"playPause\",\"direction\":\"forwards\","
                      "\"mirrored\":false,\"at_end\":false,\"reduced\":false,"
                      "\"at_us\":10000,"
                      "\"control\":\"play_pause\",\"from\":\"icon.play\","
                      "\"to\":\"icon.pause\""),
            std::string::npos)
      << json;
  EXPECT_NE(json.find("\"slot\":\"seek\",\"direction\":\"forwards\","
                      "\"mirrored\":true,\"at_end\":false,\"reduced\":false,"
                      "\"at_us\":10000,"
                      "\"control\":null"),
            std::string::npos)
      << json;
  EXPECT_NE(json.find("\"loops\":[]"), std::string::npos);
}

}
}
