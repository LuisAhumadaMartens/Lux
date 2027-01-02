#include "umbra/ui/sizing.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "fake_ui_player.h"
#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/base/test_support/fake_tick_clock.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"
#include "umbra/ui/view_model.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::ui {
namespace {

UiConfig DynamicConfig() {
  UiConfig config;
  config.size.mode = SizeMode::kDynamic;
  return config;
}

PictureGeometry Picture(std::int32_t width, std::int32_t height,
                        std::uint64_t period = 1) {
  return PictureGeometry{.display_width = width,
                         .display_height = height,
                         .sar_width = 1,
                         .sar_height = 1,
                         .rotation_degrees = 0,
                         .period = period};
}

AspectRatio Ratio(Harness& harness) { return harness.Snapshot()->size.ratio; }

TEST(AspectRatioTest, ParsesTwoPositiveComponents) {
  EXPECT_EQ(ParseAspectRatio("16:9"), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(ParseAspectRatio("10000:1"),
            (AspectRatio{.width = 10000, .height = 1}));
}

TEST(AspectRatioTest, RejectsMalformedText) {
  for (const char* text :
       {"", "16", "16:", ":9", "0:9", "16:0", "016:9", "10001:9", "16:9:1",
        "1.5:1", "-16:9", "16 :9", "100000:1"}) {
    EXPECT_FALSE(ParseAspectRatio(text).has_value()) << text;
  }
}

TEST(AspectRatioTest, ReducesAPictureRatioAfterTheSampleAspectRatio) {
  PictureGeometry anamorphic = Picture(720, 576);
  anamorphic.sar_width = 16;
  anamorphic.sar_height = 15;
  EXPECT_EQ(PictureAspectRatio(anamorphic),
            (AspectRatio{.width = 4, .height = 3}));
  EXPECT_EQ(PictureAspectRatio(Picture(1920, 1080)),
            (AspectRatio{.width = 16, .height = 9}));
}

TEST(AspectRatioTest, SwapsTheComponentsForAQuarterTurn) {
  for (const std::int32_t degrees : {90, 270, -90, 450}) {
    PictureGeometry rotated = Picture(1920, 1080);
    rotated.rotation_degrees = degrees;
    EXPECT_EQ(PictureAspectRatio(rotated),
              (AspectRatio{.width = 9, .height = 16}))
        << degrees;
  }
  for (const std::int32_t degrees : {0, 180, 360}) {
    PictureGeometry upright = Picture(1920, 1080);
    upright.rotation_degrees = degrees;
    EXPECT_EQ(PictureAspectRatio(upright),
              (AspectRatio{.width = 16, .height = 9}))
        << degrees;
  }
}

TEST(AspectRatioTest, IgnoresAnUnusablePicture) {
  EXPECT_FALSE(PictureAspectRatio(Picture(0, 1080)).has_value());
  EXPECT_FALSE(PictureAspectRatio(Picture(1920, -1)).has_value());
  PictureGeometry no_sar = Picture(1920, 1080);
  no_sar.sar_height = 0;
  EXPECT_FALSE(PictureAspectRatio(no_sar).has_value());
}

TEST(AspectRatioTest, TreatsRatiosWithinOnePercentAsTheSame) {
  const AspectRatio base{.width = 16, .height = 9};
  EXPECT_TRUE(SameAspectRatio(base, AspectRatio{.width = 1600, .height = 900}));
  EXPECT_TRUE(
      SameAspectRatio(base, AspectRatio{.width = 1910, .height = 1080}));
  EXPECT_FALSE(SameAspectRatio(base, AspectRatio{.width = 4, .height = 3}));
  EXPECT_FALSE(
      SameAspectRatio(base, AspectRatio{.width = 1820, .height = 1000}));
}

TEST(SizingTest, FixedModeUsesTheConfiguredRatioWhateverThePictureIs) {
  UiConfig config;
  config.size.aspect_ratio = AspectRatio{.width = 4, .height = 3};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->size.mode, SizeMode::kFixed);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 4, .height = 3}));
  EXPECT_FALSE(snapshot->size.latched);
}

TEST(SizingTest, DynamicModeReservesThePlaceholderBeforeTheFirstFrame) {
  UiConfig config = DynamicConfig();
  config.size.aspect_ratio = AspectRatio{.width = 21, .height = 9};
  Harness harness(config);
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->size.mode, SizeMode::kDynamic);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 21, .height = 9}));
  EXPECT_FALSE(snapshot->size.latched);
}

TEST(SizingTest, DynamicModeLatchesTheFirstFrame) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
  EXPECT_TRUE(snapshot->size.latched);
}

TEST(SizingTest, ARenditionSwitchKeepsTheLatch) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  const std::uint64_t version = harness.Snapshot()->size.version;
  harness.Send(
      PictureChanged{.geometry = Picture(1440, 1080), .new_period = false});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(snapshot->size.version, version);
}

TEST(SizingTest, ADifferenceUnderOnePercentIsTheSameRatio) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1600, 900), .new_period = true});
  const std::uint64_t version = harness.Snapshot()->size.version;
  harness.Send(
      PictureChanged{.geometry = Picture(1604, 900), .new_period = true});
  EXPECT_EQ(harness.Snapshot()->size.version, version);
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(SizingTest, ANewPeriodWithADifferentRatioProducesOneTransition) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  const std::uint64_t version = harness.Snapshot()->size.version;
  harness.Send(
      PictureChanged{.geometry = Picture(1440, 1080, 2), .new_period = true});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 4, .height = 3}));
  EXPECT_EQ(snapshot->size.version, version + 1);
  harness.Send(
      PictureChanged{.geometry = Picture(1440, 1080, 2), .new_period = false});
  EXPECT_EQ(harness.Snapshot()->size.version, version + 1);
}

TEST(SizingTest, ANewSourceLatchesAgain) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  harness.Send(LoadStarted{});
  EXPECT_FALSE(harness.Snapshot()->size.latched);
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920), .new_period = true});
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->size.latched);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 9, .height = 16}));
}

TEST(SizingTest, ClearingTheSourceReturnsToThePlaceholder) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920), .new_period = true});
  harness.Send(SourceCleared{});
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->size.latched);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
}

TEST(SizingTest, AnAdInPortraitDoesNotChangeTheRatio) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  const std::uint64_t version = harness.Snapshot()->size.version;
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920, 7), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(harness.Snapshot()->size.version, version);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(harness.Snapshot()->size.version, version);
}

TEST(SizingTest, FollowAdsTakesTheAdRatioForTheBreakOnly) {
  UiConfig config = DynamicConfig();
  config.size.follow_ads = true;
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920, 7), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 9, .height = 16}));
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(SizingTest, TheSecondAdOfAPodLatchesItsOwnRatio) {
  UiConfig config = DynamicConfig();
  config.size.follow_ads = true;
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920, 7), .new_period = true});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .pod_index = 1});
  harness.Send(
      PictureChanged{.geometry = Picture(640, 480, 8), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 4, .height = 3}));
}

TEST(SizingTest, BoundsClampAWidePicture) {
  UiConfig config = DynamicConfig();
  config.size.max_aspect_ratio = AspectRatio{.width = 21, .height = 9};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(3840, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 21, .height = 9}));
}

TEST(SizingTest, BoundsClampANarrowPicture) {
  UiConfig config = DynamicConfig();
  config.size.min_aspect_ratio = AspectRatio{.width = 4, .height = 5};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 4, .height = 5}));
}

TEST(SizingTest, APictureInsideTheBoundsIsUntouched) {
  UiConfig config = DynamicConfig();
  config.size.min_aspect_ratio = AspectRatio{.width = 4, .height = 5};
  config.size.max_aspect_ratio = AspectRatio{.width = 21, .height = 9};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(SizingTest, ContradictoryBoundsAreIgnored) {
  UiConfig config = DynamicConfig();
  config.size.min_aspect_ratio = AspectRatio{.width = 21, .height = 9};
  config.size.max_aspect_ratio = AspectRatio{.width = 4, .height = 3};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(SizingTest, ALiveBoundChangeReclampsTheLatch) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(3840, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 32, .height = 9}));
  UiConfig config = DynamicConfig();
  config.size.max_aspect_ratio = AspectRatio{.width = 21, .height = 9};
  harness.Machine().SetConfig(config);
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 21, .height = 9}));
}

TEST(SizingTest, ALiveModeChangeSwitchesBetweenTheLatchAndTheConfiguredRatio) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 9, .height = 16}));
  harness.Machine().SetConfig(UiConfig{});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  harness.Machine().SetConfig(DynamicConfig());
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 9, .height = 16}));
}

TEST(SizingTest, FullScreenAndPictureInPictureIgnoreSizing) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  EXPECT_TRUE(harness.Snapshot()->size.active);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  EXPECT_FALSE(harness.Snapshot()->size.active);
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_TRUE(harness.Snapshot()->size.active);
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  EXPECT_FALSE(harness.Snapshot()->size.active);
}

TEST(SizingTest, AnUnusablePictureLeavesThePlaceholder) {
  Harness harness(DynamicConfig());
  harness.Send(PictureChanged{.geometry = Picture(0, 0), .new_period = true});
  EXPECT_FALSE(harness.Snapshot()->size.latched);
}

TEST(SizingTest, AMissingLatchTakesARenditionPicture) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = false});
  EXPECT_TRUE(harness.Snapshot()->size.latched);
}

TEST(SizingTest, TheSectionSerialisesAsCanonicalJson) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  EXPECT_EQ(SizeSectionToJson(*harness.Snapshot()),
            "{\"version\":2,\"active\":true,\"mode\":\"dynamic\","
            "\"latched\":true,\"aspect_ratio\":{\"width\":16,"
            "\"height\":9}}");
}

std::optional<AspectRatio> Shown(Harness& harness) {
  return harness.Snapshot()->modes.picture_aspect_ratio;
}

TEST(PictureRatioTest, IsEmptyBeforeTheFirstPicture) {
  Harness harness;
  EXPECT_FALSE(Shown(harness).has_value());
  harness.Send(PictureChanged{.geometry = Picture(0, 0), .new_period = true});
  EXPECT_FALSE(Shown(harness).has_value());
}

TEST(PictureRatioTest, FixedModePublishesItBesideTheConfiguredRatio) {
  Harness harness;
  harness.Send(
      PictureChanged{.geometry = Picture(1440, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_FALSE(harness.Snapshot()->size.latched);
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 4, .height = 3}));
}

TEST(PictureRatioTest, FollowsARenditionSwitchThatKeepsTheLatch) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  const std::uint64_t size_version = harness.Snapshot()->size.version;
  const std::uint64_t modes_version = harness.Snapshot()->modes.version;
  harness.Send(
      PictureChanged{.geometry = Picture(1440, 1080), .new_period = false});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(harness.Snapshot()->size.version, size_version);
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 4, .height = 3}));
  EXPECT_GT(harness.Snapshot()->modes.version, modes_version);
}

TEST(PictureRatioTest, KeepsARatioThatDiffersByUnderOnePercent) {
  Harness harness;
  harness.Send(
      PictureChanged{.geometry = Picture(1600, 900), .new_period = true});
  const std::uint64_t version = harness.Snapshot()->modes.version;
  harness.Send(
      PictureChanged{.geometry = Picture(1604, 900), .new_period = false});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(harness.Snapshot()->modes.version, version);
  harness.Send(
      PictureChanged{.geometry = Picture(1640, 900), .new_period = false});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 82, .height = 45}));
}

TEST(PictureRatioTest, AppliesTheSampleAspectRatioAndTheRotation) {
  Harness harness;
  PictureGeometry anamorphic = Picture(720, 576);
  anamorphic.sar_width = 16;
  anamorphic.sar_height = 15;
  harness.Send(PictureChanged{.geometry = anamorphic, .new_period = true});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 4, .height = 3}));
  PictureGeometry turned = Picture(1920, 1080, 2);
  turned.rotation_degrees = 90;
  harness.Send(PictureChanged{.geometry = turned, .new_period = true});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 9, .height = 16}));
}

TEST(PictureRatioTest, FollowsAnAdWhileThePreferredRatioStays) {
  Harness harness(DynamicConfig());
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = true});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920, 7), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 9, .height = 16}));
  harness.Send(AdBreakEnded{});
  harness.Send(
      PictureChanged{.geometry = Picture(1920, 1080), .new_period = false});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(PictureRatioTest, IsNotLimitedByTheDynamicBounds) {
  UiConfig config = DynamicConfig();
  config.size.max_aspect_ratio = AspectRatio{.width = 21, .height = 9};
  Harness harness(config);
  harness.Send(
      PictureChanged{.geometry = Picture(3840, 1080), .new_period = true});
  EXPECT_EQ(Ratio(harness), (AspectRatio{.width = 21, .height = 9}));
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 32, .height = 9}));
}

TEST(PictureRatioTest, AnUnusablePictureKeepsTheLastOne) {
  Harness harness;
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  harness.Send(PictureChanged{.geometry = Picture(0, 720), .new_period = true});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 16, .height = 9}));
}

TEST(PictureRatioTest, StaysInFullScreenAndPictureInPicture) {
  Harness harness;
  harness.Send(
      PictureChanged{.geometry = Picture(1080, 1920), .new_period = true});
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  EXPECT_FALSE(harness.Snapshot()->size.active);
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 9, .height = 16}));
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  EXPECT_EQ(Shown(harness), (AspectRatio{.width = 9, .height = 16}));
}

TEST(PictureRatioTest, ANewLoadAndAClearedSourceEmptyIt) {
  Harness harness;
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  harness.Send(LoadStarted{});
  EXPECT_FALSE(Shown(harness).has_value());
  harness.Send(
      PictureChanged{.geometry = Picture(1280, 720), .new_period = true});
  harness.Send(SourceCleared{});
  EXPECT_FALSE(Shown(harness).has_value());
}

class SizingDriverTest : public testing::Test {
 protected:
  void Create() {
    UiDriver::Options options;
    options.post_delayed_task = [](const std::function<void()>&, Micros) {};
    options.request_frame = [] {};
    driver_ = std::make_unique<UiDriver>(clock_, player_, std::move(options));
    driver_->SetConfig(DynamicConfig());
  }

  base::FakeTickClock clock_;
  FakeUiPlayer player_;
  std::unique_ptr<UiDriver> driver_;
};

TEST_F(SizingDriverTest, ASampledPictureLatchesOnTheFirstResize) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  const auto snapshot = driver_->TakeSnapshot();
  EXPECT_TRUE(snapshot->size.latched);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, ASameResizeInTheSamePeriodKeepsTheLatch) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture = Picture(960, 720, 1);
  player_.Emit(PlayerSignal::kResize);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, ANewPeriodWithADifferentPictureRelatches) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture = Picture(960, 720, 2);
  player_.Emit(PlayerSignal::kResize);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 4, .height = 3}));
}

TEST_F(SizingDriverTest, APictureSampledDuringAPrerollLatchesAfterTheBreak) {
  player_.sample.has_source = true;
  Create();
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.sample.picture = Picture(1920, 1080);
  player_.Emit(PlayerSignal::kResize);
  EXPECT_FALSE(driver_->TakeSnapshot()->size.latched);
  driver_->Dispatch(EngineEvent{AdBreakEnded{}});
  player_.Emit(PlayerSignal::kTimeUpdate);
  const auto snapshot = driver_->TakeSnapshot();
  EXPECT_TRUE(snapshot->size.latched);
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, ASecondAdWithTheSamePictureLatchesAgain) {
  player_.sample.has_source = true;
  Create();
  UiConfig following = DynamicConfig();
  following.size.follow_ads = true;
  driver_->SetConfig(following);
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture = Picture(960, 720);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(
      EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi, .pod_index = 1}});
  player_.Emit(PlayerSignal::kTimeUpdate);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 4, .height = 3}));
}

TEST_F(SizingDriverTest, ARefreshLatchesAnAdPictureThatNoSignalReported) {
  player_.sample.has_source = true;
  Create();
  UiConfig following = DynamicConfig();
  following.size.follow_ads = true;
  driver_->SetConfig(following);
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.sample.picture = Picture(960, 720);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 16, .height = 9}));
  driver_->RefreshPicture();
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 4, .height = 3}));
}

TEST_F(SizingDriverTest, TheNextAdKeepsTheRatioUntilItsPictureArrives) {
  player_.sample.has_source = true;
  Create();
  UiConfig following = DynamicConfig();
  following.size.follow_ads = true;
  driver_->SetConfig(following);
  player_.sample.picture = Picture(1920, 1080);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.sample.picture = Picture(960, 720);
  driver_->RefreshPicture();
  driver_->Dispatch(
      EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi, .pod_index = 2}});
  player_.sample.picture.reset();
  driver_->RefreshPicture();
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 4, .height = 3}));
  player_.sample.picture = Picture(1080, 1080);
  driver_->RefreshPicture();
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 1, .height = 1}));
  player_.sample.picture = Picture(960, 720);
  driver_->RefreshPicture();
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 1, .height = 1}));
  driver_->Dispatch(EngineEvent{AdBreakEnded{}});
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, AnAdBreakLatchesThePictureAlreadyOnScreen) {
  player_.sample.has_source = true;
  Create();
  UiConfig following = DynamicConfig();
  following.size.follow_ads = true;
  driver_->SetConfig(following);
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture = Picture(960, 720, 1);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.Emit(PlayerSignal::kTimeUpdate);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 4, .height = 3}));
}

TEST_F(SizingDriverTest, AnAdPeriodDoesNotRelatchTheContent) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.sample.picture = Picture(640, 480, 0);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakEnded{}});
  player_.sample.picture = Picture(960, 720, 1);
  player_.Emit(PlayerSignal::kTimeUpdate);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, TheShownRatioFollowsTheSampledPicture) {
  player_.sample.has_source = true;
  Create();
  EXPECT_FALSE(driver_->TakeSnapshot()->modes.picture_aspect_ratio.has_value());
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture = Picture(960, 720, 1);
  player_.Emit(PlayerSignal::kResize);
  const auto snapshot = driver_->TakeSnapshot();
  EXPECT_EQ(snapshot->size.ratio, (AspectRatio{.width = 16, .height = 9}));
  EXPECT_EQ(snapshot->modes.picture_aspect_ratio,
            (AspectRatio{.width = 4, .height = 3}));
}

TEST_F(SizingDriverTest, TheShownRatioReturnsToTheContentAfterABreak) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  driver_->Dispatch(EngineEvent{AdBreakStarted{.owner = AdInputOwner::kUi}});
  player_.sample.picture = Picture(1080, 1920, 0);
  player_.Emit(PlayerSignal::kResize);
  EXPECT_EQ(driver_->TakeSnapshot()->modes.picture_aspect_ratio,
            (AspectRatio{.width = 9, .height = 16}));
  driver_->Dispatch(EngineEvent{AdBreakEnded{}});
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kTimeUpdate);
  EXPECT_EQ(driver_->TakeSnapshot()->modes.picture_aspect_ratio,
            (AspectRatio{.width = 16, .height = 9}));
}

TEST_F(SizingDriverTest, ANewSourceForgetsThePreviousPicture) {
  player_.sample.has_source = true;
  Create();
  player_.sample.picture = Picture(1920, 1080, 1);
  player_.Emit(PlayerSignal::kResize);
  player_.sample.picture.reset();
  player_.Emit(PlayerSignal::kLoadStart);
  EXPECT_FALSE(driver_->TakeSnapshot()->size.latched);
  player_.sample.picture = Picture(1080, 1920, 1);
  player_.Emit(PlayerSignal::kResize);
  EXPECT_EQ(driver_->TakeSnapshot()->size.ratio,
            (AspectRatio{.width = 9, .height = 16}));
}

}
}
