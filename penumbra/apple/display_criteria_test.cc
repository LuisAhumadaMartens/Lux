#include "penumbra/apple/display_criteria.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

class FakeDisplayManager : public DisplayManager {
 public:
  [[nodiscard]] bool IsCriteriaMatchingEnabled() const override {
    return enabled;
  }

  void SetPreferredCriteria(
      const std::optional<DisplayCriteria>& criteria) override {
    calls.push_back(criteria);
    current = criteria;
  }

  bool enabled = true;
  std::optional<DisplayCriteria> current;
  std::vector<std::optional<DisplayCriteria>> calls;
};

DisplayCriteria Value(const std::optional<DisplayCriteria>& criteria) {
  return criteria.has_value() ? *criteria : DisplayCriteria{};
}

StreamInfo VideoStream(int64_t rate_numerator, int64_t rate_denominator,
                       uint8_t transfer = 1, bool dolby_vision = false) {
  StreamInfo stream;
  stream.codec = CodecId::kHevc;
  VideoInfo video;
  video.coded_width = 3840;
  video.coded_height = 2160;
  video.display_width = 3840;
  video.display_height = 2160;
  const std::optional<Rational> rate =
      Rational::Create(rate_numerator, rate_denominator);
  if (rate.has_value()) {
    video.frame_rate = *rate;
  }
  video.color.transfer = transfer;
  if (dolby_vision) {
    video.dolby_vision = DolbyVisionConfig{
        .profile = 8, .level = 6, .base_layer_compatibility_id = 1};
  }
  stream.format = video;
  return stream;
}

TEST(DisplayCriteriaTest, DynamicRangeFollowsTransferAndDolbyVision) {
  EXPECT_EQ(DynamicRangeOf(std::get<VideoInfo>(VideoStream(24, 1).format)),
            DynamicRange::kSdr);
  EXPECT_EQ(DynamicRangeOf(std::get<VideoInfo>(VideoStream(24, 1, 16).format)),
            DynamicRange::kHdr10);
  EXPECT_EQ(DynamicRangeOf(std::get<VideoInfo>(VideoStream(24, 1, 18).format)),
            DynamicRange::kHlg);
  EXPECT_EQ(
      DynamicRangeOf(std::get<VideoInfo>(VideoStream(24, 1, 16, true).format)),
      DynamicRange::kDolbyVision);
}

TEST(DisplayCriteriaTest, PlanCarriesRateRangeAndSize) {
  const auto plan = PlanDisplayCriteria(VideoStream(24000, 1001, 16), {});
  ASSERT_TRUE(plan.has_value());
  EXPECT_NEAR(Value(plan).refresh_rate_hz, 23.976, 0.001);
  EXPECT_EQ(Value(plan).dynamic_range, DynamicRange::kHdr10);
  EXPECT_EQ(Value(plan).codec, CodecId::kHevc);
  EXPECT_EQ(Value(plan).width, 3840);
  EXPECT_EQ(Value(plan).height, 2160);
}

TEST(DisplayCriteriaTest, EachSettingRemovesItsPart) {
  const StreamInfo stream = VideoStream(25, 1, 18);
  const auto rate_only = PlanDisplayCriteria(
      stream, {.match_frame_rate = true, .match_dynamic_range = false});
  ASSERT_TRUE(rate_only.has_value());
  EXPECT_DOUBLE_EQ(Value(rate_only).refresh_rate_hz, 25.0);
  EXPECT_EQ(Value(rate_only).dynamic_range, DynamicRange::kSdr);
  const auto range_only = PlanDisplayCriteria(
      stream, {.match_frame_rate = false, .match_dynamic_range = true});
  ASSERT_TRUE(range_only.has_value());
  EXPECT_DOUBLE_EQ(Value(range_only).refresh_rate_hz, 0.0);
  EXPECT_EQ(Value(range_only).dynamic_range, DynamicRange::kHlg);
  EXPECT_FALSE(PlanDisplayCriteria(stream, {.match_frame_rate = false,
                                            .match_dynamic_range = false})
                   .has_value());
}

TEST(DisplayCriteriaTest, NothingToMatchGivesNoPlan) {
  EXPECT_FALSE(PlanDisplayCriteria(VideoStream(0, 1), {}).has_value());
  StreamInfo audio;
  audio.format = AudioInfo{.sample_rate = 48000, .channel_count = 2};
  EXPECT_FALSE(PlanDisplayCriteria(audio, {}).has_value());
}

TEST(DisplayCriteriaTest, SizeFallsBackToDisplayDimensions) {
  StreamInfo stream = VideoStream(30, 1);
  auto& video = std::get<VideoInfo>(stream.format);
  video.coded_width = 0;
  video.coded_height = 0;
  video.display_width = 1280;
  video.display_height = 720;
  const auto plan = PlanDisplayCriteria(stream, {});
  ASSERT_TRUE(plan.has_value());
  EXPECT_EQ(Value(plan).width, 1280);
  EXPECT_EQ(Value(plan).height, 720);
}

TEST(DisplayCriteriaControllerTest, CriteriaAreSetOnPlayAndClearedOnStop) {
  auto manager = std::make_shared<FakeDisplayManager>();
  DisplayCriteriaController controller(manager);
  controller.OnPlay(VideoStream(24, 1, 16), {});
  ASSERT_TRUE(manager->current.has_value());
  EXPECT_DOUBLE_EQ(Value(manager->current).refresh_rate_hz, 24.0);
  EXPECT_EQ(controller.Applied(), manager->current);
  controller.OnStop();
  EXPECT_FALSE(manager->current.has_value());
  EXPECT_FALSE(controller.Applied().has_value());
  ASSERT_EQ(manager->calls.size(), 2U);
}

TEST(DisplayCriteriaControllerTest, StopWithoutPlayTouchesNothing) {
  auto manager = std::make_shared<FakeDisplayManager>();
  DisplayCriteriaController controller(manager);
  controller.OnStop();
  EXPECT_TRUE(manager->calls.empty());
}

TEST(DisplayCriteriaControllerTest, RepeatedPlayWithTheSamePlanSetsOnce) {
  auto manager = std::make_shared<FakeDisplayManager>();
  DisplayCriteriaController controller(manager);
  controller.OnPlay(VideoStream(24, 1), {});
  controller.OnPlay(VideoStream(24, 1), {});
  EXPECT_EQ(manager->calls.size(), 1U);
  controller.OnPlay(VideoStream(50, 1), {});
  EXPECT_EQ(manager->calls.size(), 2U);
  EXPECT_DOUBLE_EQ(Value(manager->current).refresh_rate_hz, 50.0);
}

TEST(DisplayCriteriaControllerTest, DisabledSystemMatchingSetsNothing) {
  auto manager = std::make_shared<FakeDisplayManager>();
  manager->enabled = false;
  DisplayCriteriaController controller(manager);
  controller.OnPlay(VideoStream(24, 1, 16), {});
  EXPECT_TRUE(manager->calls.empty());
  EXPECT_FALSE(controller.Applied().has_value());
}

TEST(DisplayCriteriaControllerTest, DisablingMatchingMidwayClearsTheCriteria) {
  auto manager = std::make_shared<FakeDisplayManager>();
  DisplayCriteriaController controller(manager);
  controller.OnPlay(VideoStream(24, 1), {});
  manager->enabled = false;
  controller.OnPlay(VideoStream(24, 1), {});
  EXPECT_FALSE(manager->current.has_value());
  EXPECT_FALSE(controller.Applied().has_value());
}

TEST(DisplayCriteriaControllerTest, SettingsOffClearsPreviousCriteria) {
  auto manager = std::make_shared<FakeDisplayManager>();
  DisplayCriteriaController controller(manager);
  controller.OnPlay(VideoStream(24, 1), {});
  controller.OnPlay(VideoStream(24, 1),
                    {.match_frame_rate = false, .match_dynamic_range = false});
  EXPECT_FALSE(manager->current.has_value());
}

TEST(DisplayCriteriaControllerTest, DestructionClearsAppliedCriteria) {
  auto manager = std::make_shared<FakeDisplayManager>();
  {
    DisplayCriteriaController controller(manager);
    controller.OnPlay(VideoStream(24, 1), {});
    ASSERT_TRUE(manager->current.has_value());
  }
  EXPECT_FALSE(manager->current.has_value());
}

}
}
