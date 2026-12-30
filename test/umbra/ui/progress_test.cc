#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::ui {
namespace {

UiConfig ProgressConfig(ProgressWake wake) {
  UiConfig config;
  config.progress_wake = wake;
  config.progress_rest = ProgressRest::kHidden;
  config.progress_proximity_px = 24;
  return config;
}

bool Awake(Harness& harness) { return harness.Snapshot()->progress.awake; }

bool Visible(Harness& harness) { return harness.Snapshot()->progress.visible; }

void Distance(Harness& harness, double distance_px) {
  harness.Send(PointerTrackDistance{.distance_px = distance_px});
}

TEST(ProgressWake, AlwaysKeepsAVisibleTrackAwake) {
  Harness harness(ProgressConfig(ProgressWake::kAlways));
  harness.Prepare(true);
  EXPECT_TRUE(Visible(harness));
  EXPECT_TRUE(Awake(harness));
  Distance(harness, 500);
  EXPECT_TRUE(Awake(harness));
}

TEST(ProgressWake, HoverWakesOnlyWhileThePointerIsOverTheTrack) {
  Harness harness(ProgressConfig(ProgressWake::kHover));
  harness.Prepare(true);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 1);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 0.5);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 0);
  EXPECT_TRUE(Awake(harness));
  Distance(harness, -3);
  EXPECT_TRUE(Awake(harness));
  Distance(harness, 2);
  EXPECT_FALSE(Awake(harness));
}

TEST(ProgressWake, ProximityWakesWithinTheConfiguredDistance) {
  Harness harness(ProgressConfig(ProgressWake::kProximity));
  harness.Prepare(true);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 25);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 24.5);
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 24);
  EXPECT_TRUE(Awake(harness));
  Distance(harness, 0);
  EXPECT_TRUE(Awake(harness));
  Distance(harness, 100);
  EXPECT_FALSE(Awake(harness));
}

TEST(ProgressWake, ProximityFollowsTheConfiguredPixels) {
  UiConfig config = ProgressConfig(ProgressWake::kProximity);
  config.progress_proximity_px = 60;
  Harness harness(config);
  harness.Prepare(true);
  Distance(harness, 59);
  EXPECT_TRUE(Awake(harness));
  Distance(harness, 61);
  EXPECT_FALSE(Awake(harness));
  config.progress_proximity_px = 80;
  harness.Machine().SetConfig(config);
  EXPECT_TRUE(harness.Snapshot()->progress.awake);
  EXPECT_EQ(harness.Snapshot()->progress.proximity_px, 80);
}

TEST(ProgressWake, LeavingForgetsTheDistance) {
  Harness harness(ProgressConfig(ProgressWake::kProximity));
  harness.Prepare(true);
  Distance(harness, 0);
  EXPECT_TRUE(Awake(harness));
  harness.Send(PointerLeft{});
  EXPECT_FALSE(Awake(harness));
  EXPECT_FALSE(harness.State().track_distance_px.has_value());
}

TEST(ProgressWake, NonFiniteDistancesChangeNothing) {
  Harness harness(ProgressConfig(ProgressWake::kProximity));
  harness.Prepare(true);
  Distance(harness, 10);
  Distance(harness, std::numeric_limits<double>::quiet_NaN());
  Distance(harness, std::numeric_limits<double>::infinity());
  EXPECT_TRUE(Awake(harness));
  EXPECT_EQ(harness.State().track_distance_px, 10);
}

TEST(ProgressWake, AScrubAndSeekBarFocusAlsoWakeTheTrack) {
  Harness harness(ProgressConfig(ProgressWake::kProximity));
  harness.Prepare(true);
  harness.Send(BufferedChanged{
      .ranges = {TimeRange{.start_us = 0, .end_us = 30'000'000}}});
  harness.Send(DurationChanged{.duration_us = 60'000'000});
  harness.Send(ScrubBegin{.fraction = 0.25});
  EXPECT_TRUE(Awake(harness));
  harness.Send(ScrubEnd{});
  EXPECT_FALSE(Awake(harness));
  harness.Send(FocusControl{.id = ControlId::kSeekBar});
  EXPECT_TRUE(Awake(harness));
  harness.Send(FocusControl{.id = ControlId::kPlayPause});
  EXPECT_FALSE(Awake(harness));
}

class PointerlessLayouts : public testing::TestWithParam<Layout> {};

TEST_P(PointerlessLayouts, ATrackIsAwakeWheneverTheControlsAreVisible) {
  for (const ProgressWake wake :
       {ProgressWake::kHover, ProgressWake::kProximity}) {
    UiConfig config = ProgressConfig(wake);
    config.layout = GetParam();
    Harness harness(config);
    harness.Prepare(true);
    EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
    EXPECT_TRUE(Awake(harness));
    harness.AdvanceMillis(3000);
    EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
    EXPECT_FALSE(Awake(harness));
    harness.Send(ShowControls{});
    EXPECT_TRUE(Awake(harness));
  }
}

INSTANTIATE_TEST_SUITE_P(Layouts, PointerlessLayouts,
                         testing::Values(Layout::kMobile, Layout::kTv),
                         [](const testing::TestParamInfo<Layout>& info) {
                           return info.param == Layout::kMobile
                                      ? std::string("Mobile")
                                      : std::string("Tv");
                         });

TEST(ProgressWake, ADesktopTrackIsNotAwakeJustBecauseTheControlsAreShown) {
  Harness harness(ProgressConfig(ProgressWake::kHover));
  harness.Prepare(true);
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  EXPECT_FALSE(Awake(harness));
}

TEST(ControlsIdle, HiddenHidesTheTrackWithTheControls) {
  UiConfig config = ProgressConfig(ProgressWake::kAlways);
  config.controls_idle = IdleMode::kHidden;
  Harness harness(config);
  harness.Prepare(true);
  EXPECT_TRUE(Visible(harness));
  harness.AdvanceMillis(3000);
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
  EXPECT_FALSE(Visible(harness));
  EXPECT_FALSE(Awake(harness));
}

TEST(ControlsIdle, ProgressKeepsTheTrackVisibleAtRest) {
  UiConfig config = ProgressConfig(ProgressWake::kProximity);
  config.controls_idle = IdleMode::kProgress;
  Harness harness(config);
  harness.Prepare(true);
  harness.AdvanceMillis(3000);
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
  EXPECT_TRUE(Visible(harness));
  EXPECT_FALSE(Awake(harness));
  Distance(harness, 4);
  EXPECT_TRUE(Awake(harness));
}

TEST(ControlsIdle, TheTrackNeverShowsInAnAdBreakOrPictureInPicture) {
  UiConfig config = ProgressConfig(ProgressWake::kAlways);
  config.controls_idle = IdleMode::kProgress;
  Harness harness(config);
  harness.Prepare(true);
  harness.AdvanceMillis(3000);
  EXPECT_TRUE(Visible(harness));
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  EXPECT_FALSE(Visible(harness));
  harness.Send(AdBreakEnded{});
  EXPECT_TRUE(Visible(harness));
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  EXPECT_FALSE(Visible(harness));
}

UiConfig TimeConfig(TimeMode mode, std::vector<TimeMode> toggle) {
  UiConfig config;
  config.time_mode = mode;
  config.time_toggle = std::move(toggle);
  return config;
}

TimeMode Mode(Harness& harness) {
  return harness.Snapshot()->progress.time_mode;
}

TEST(TimeToggle, ClicksCycleThroughTheListInOrderAndWrap) {
  Harness harness(TimeConfig(
      TimeMode::kElapsedTotal,
      {TimeMode::kElapsedTotal, TimeMode::kRemaining, TimeMode::kSplitTotal}));
  harness.Prepare(true);
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kSplitTotal);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
}

TEST(TimeToggle, AModeOutsideTheListStartsAtTheFirstEntry) {
  Harness harness(TimeConfig(TimeMode::kSplitRemaining,
                             {TimeMode::kRemaining, TimeMode::kElapsedTotal}));
  harness.Prepare(true);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
}

TEST(TimeToggle, ASingleEntryListStaysPut) {
  Harness harness(TimeConfig(TimeMode::kRemaining, {TimeMode::kRemaining}));
  harness.Prepare(true);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
}

TEST(TimeToggle, AnEmptyListMakesTheClickInert) {
  Harness harness(TimeConfig(TimeMode::kElapsedRemaining, {}));
  harness.Prepare(true);
  EXPECT_FALSE(harness.Snapshot()->progress.time_toggle);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedRemaining);
  EXPECT_FALSE(harness.State().time_choice.has_value());
}

TEST(TimeToggle, TheChoiceLastsUntilTheConfiguredModeChanges) {
  UiConfig config = TimeConfig(TimeMode::kElapsedTotal,
                               {TimeMode::kElapsedTotal, TimeMode::kRemaining});
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  harness.Send(PointerActivity{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  config.time_toggle = {TimeMode::kRemaining, TimeMode::kSplitTotal};
  harness.Machine().SetConfig(config);
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  config.time_mode = TimeMode::kSplitRemaining;
  harness.Machine().SetConfig(config);
  EXPECT_EQ(Mode(harness), TimeMode::kSplitRemaining);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
}

TEST(TimeToggle, RepeatedEntriesStillAdvanceThroughTheList) {
  Harness harness(TimeConfig(TimeMode::kElapsedTotal,
                             {TimeMode::kElapsedTotal, TimeMode::kElapsedTotal,
                              TimeMode::kRemaining}));
  harness.Prepare(true);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kRemaining);
  harness.Send(CycleTimeMode{});
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
}

TEST(TimeToggle, ChangingTheModeAndBackForgetsTheChoice) {
  UiConfig config = TimeConfig(TimeMode::kElapsedTotal,
                               {TimeMode::kElapsedTotal, TimeMode::kRemaining});
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(CycleTimeMode{});
  config.time_mode = TimeMode::kSplitRemaining;
  harness.Machine().SetConfig(config);
  config.time_mode = TimeMode::kElapsedTotal;
  harness.Machine().SetConfig(config);
  EXPECT_EQ(Mode(harness), TimeMode::kElapsedTotal);
}

TEST(TimeToggle, AClickCountsAsActivityForTheAutoHideTimer) {
  Harness harness(TimeConfig(TimeMode::kElapsedTotal,
                             {TimeMode::kElapsedTotal, TimeMode::kRemaining}));
  harness.Prepare(true);
  harness.AdvanceMillis(2000);
  harness.Send(CycleTimeMode{});
  harness.AdvanceMillis(2000);
  EXPECT_TRUE(harness.Snapshot()->modes.chrome_visible);
  harness.AdvanceMillis(1000);
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
}

TEST(ProgressSection, VersionsOnlyWhenItsContentChanges) {
  Harness harness(ProgressConfig(ProgressWake::kHover));
  harness.Prepare(true);
  const std::uint64_t before = harness.Snapshot()->progress.version;
  harness.Send(PointerActivity{});
  EXPECT_EQ(harness.Snapshot()->progress.version, before);
  Distance(harness, 0);
  EXPECT_GT(harness.Snapshot()->progress.version, before);
}

TEST(ProgressSection, ProjectsRestingTrackAndShadeStylingWhenEnabled) {
  UiConfig config = ProgressConfig(ProgressWake::kHover);
  Harness harness(config);
  harness.Prepare(true);
  const auto before = harness.Snapshot();
  const auto legacy_json = ProgressSectionToJson(*before);
  EXPECT_EQ(legacy_json.find("\"rest_height_px\""), std::string::npos);
  EXPECT_EQ(legacy_json.find("\"bottom_shade\""), std::string::npos);

  config.progress_style = ProgressStyle{
      .rest_height_px = 4,
      .awake_height_px = 8,
      .rest_opacity = 0,
      .near_opacity = 0.2,
      .show_buffered = false,
  };
  config.bottom_shade = BottomShade{
      .height = 0.42,
      .rest_strength = 0.85,
      .near_strength = 1,
      .smallest_height = 0.6,
  };
  harness.Machine().SetConfig(config);
  const auto after = harness.Snapshot();
  EXPECT_GT(after->progress.version, before->progress.version);
  EXPECT_EQ(after->progress.style, config.progress_style);
  EXPECT_EQ(after->progress.bottom_shade, config.bottom_shade);
  const auto json = ProgressSectionToJson(*after);
  EXPECT_NE(json.find("\"rest_height_px\":4"), std::string::npos) << json;
  EXPECT_NE(json.find("\"awake_height_px\":8"), std::string::npos) << json;
  EXPECT_NE(json.find("\"rest_opacity\":0"), std::string::npos) << json;
  EXPECT_NE(json.find("\"near_opacity\":0.2"), std::string::npos) << json;
  EXPECT_NE(json.find("\"show_buffered\":false"), std::string::npos) << json;
  EXPECT_NE(
      json.find("\"bottom_shade\":{\"height\":0.42,\"rest_strength\":0.85,"
                "\"near_strength\":1,\"smallest_height\":0.6}"),
      std::string::npos)
      << json;
}

TEST(ProgressSection, SerialisesEveryParameter) {
  UiConfig config = ProgressConfig(ProgressWake::kProximity);
  config.progress_knob = ProgressKnob::kAwake;
  config.progress_segments = ProgressSegments::kChapters;
  config.progress_preview = ProgressPreview::kThumbnail;
  config.time_mode = TimeMode::kSplitRemaining;
  config.time_toggle = {TimeMode::kSplitRemaining, TimeMode::kRemaining};
  config.controls_idle = IdleMode::kProgress;
  Harness harness(config);
  harness.Prepare(true);
  Distance(harness, 10);
  const std::string json = ProgressSectionToJson(*harness.Snapshot());
  EXPECT_NE(json.find("\"visible\":true"), std::string::npos) << json;
  EXPECT_NE(json.find("\"awake\":true"), std::string::npos) << json;
  EXPECT_NE(json.find("\"rest\":\"hidden\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"wake\":\"proximity\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"proximity_px\":24"), std::string::npos) << json;
  EXPECT_NE(json.find("\"knob\":\"awake\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"segments\":\"chapters\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"preview\":\"thumbnail\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"idle\":\"progress\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"time_mode\":\"split_remaining\""), std::string::npos)
      << json;
  EXPECT_NE(json.find("\"time_toggle\":true"), std::string::npos) << json;
}

}
}
