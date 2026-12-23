#include "umbra/ui/animation.h"

#include <cstddef>
#include <cstdint>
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
  harness_.Send(SetVolume{.volume = 0.4});
  harness_.Send(VolumeSteps{.steps = 2});
  EXPECT_TRUE(Starts(harness_).empty());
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
  harness_.Send(LoadStarted{});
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
                      "\"mirrored\":false,\"at_end\":false,\"at_us\":10000,"
                      "\"control\":\"play_pause\",\"from\":\"icon.play\","
                      "\"to\":\"icon.pause\""),
            std::string::npos)
      << json;
  EXPECT_NE(json.find("\"slot\":\"seek\",\"direction\":\"forwards\","
                      "\"mirrored\":true,\"at_end\":false,\"at_us\":10000,"
                      "\"control\":null"),
            std::string::npos)
      << json;
  EXPECT_NE(json.find("\"loops\":[]"), std::string::npos);
}

}
}
