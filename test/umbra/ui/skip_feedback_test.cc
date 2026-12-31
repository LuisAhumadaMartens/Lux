#include <cstdint>
#include <memory>
#include <optional>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

UiConfig Numbers() {
  UiConfig config;
  config.skip_feedback = SkipFeedback::kNumber;
  return config;
}

std::optional<SkipView> Skip(Harness& harness) {
  return harness.Snapshot()->modes.skip;
}

std::int64_t Seconds(Harness& harness) {
  const std::optional<SkipView> skip = Skip(harness);
  return skip ? skip->seconds : 0;
}

void Forward(Harness& harness) { harness.Send(SeekSteps{.steps = 1}); }

void Back(Harness& harness) { harness.Send(SeekSteps{.steps = -1}); }

TEST(SkipFeedback, ShowsTheSecondsOfOneSkip) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Forward(harness);
  const std::optional<SkipView> skip = Skip(harness);
  ASSERT_TRUE(skip.has_value());
  EXPECT_FALSE(skip->backwards);
  EXPECT_EQ(skip->seconds, 5);
}

TEST(SkipFeedback, SkipsOneWayAddUpWithANewSequence) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Forward(harness);
  const std::uint64_t first = Skip(harness)->sequence;
  harness.AdvanceMillis(400);
  Forward(harness);
  EXPECT_EQ(Seconds(harness), 10);
  EXPECT_GT(Skip(harness)->sequence, first);
  harness.Send(SeekSteps{.steps = 2});
  EXPECT_EQ(Seconds(harness), 20);
}

TEST(SkipFeedback, ClearsAfterTheHoldFromTheLastSkip) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Forward(harness);
  harness.AdvanceMillis(500);
  Forward(harness);
  harness.AdvanceMillis(719);
  EXPECT_EQ(Seconds(harness), 10);
  harness.AdvanceMillis(1);
  EXPECT_FALSE(Skip(harness).has_value());
  Forward(harness);
  EXPECT_EQ(Seconds(harness), 5);
}

TEST(SkipFeedback, ANewDirectionStartsANewTotal) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Forward(harness);
  Forward(harness);
  Back(harness);
  const std::optional<SkipView> skip = Skip(harness);
  ASSERT_TRUE(skip.has_value());
  EXPECT_TRUE(skip->backwards);
  EXPECT_EQ(skip->seconds, 5);
}

TEST(SkipFeedback, CountsOnlyWhatReallyMoved) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Back(harness);
  EXPECT_FALSE(Skip(harness).has_value());
  harness.Send(SeekToFraction{.fraction = 2.0 / 600.0});
  Back(harness);
  EXPECT_EQ(Seconds(harness), 2);
  Back(harness);
  EXPECT_EQ(Seconds(harness), 2);
}

TEST(SkipFeedback, NothingShowsBeyondTheEnd) {
  Harness harness(Numbers());
  harness.Prepare(false);
  harness.Send(SeekToFraction{.fraction = 1.0});
  Forward(harness);
  EXPECT_FALSE(Skip(harness).has_value());
}

TEST(SkipFeedback, TheIconLookKeepsNoTotal) {
  Harness harness;
  harness.Prepare(false);
  Forward(harness);
  EXPECT_FALSE(Skip(harness).has_value());
}

TEST(SkipFeedback, ATelevisionShowsItOnTheSeekBarOnly) {
  UiConfig config = Numbers();
  config.layout = Layout::kTv;
  Harness harness(config);
  harness.Prepare(false);
  Forward(harness);
  EXPECT_FALSE(Skip(harness).has_value());
}

TEST(SkipFeedback, TheSettingsMenuTakesItAway) {
  Harness harness(Numbers());
  harness.Prepare(false);
  Forward(harness);
  harness.Send(SetMenu{.root = std::make_shared<const MenuNode>(MenuNode{
                           .id = "",
                           .label_key = "",
                           .kind = MenuItemKind::kSubmenu,
                           .selected = false,
                           .children = {MenuNode{.id = "captions",
                                                 .label_key = "menu.captions",
                                                 .kind = MenuItemKind::kToggle,
                                                 .selected = false,
                                                 .children = {},
                                                 .label_args = {}}},
                           .label_args = {}})});
  harness.Send(OpenMenu{});
  EXPECT_FALSE(Skip(harness).has_value());
  Forward(harness);
  EXPECT_FALSE(Skip(harness).has_value());
}

TEST(SkipFeedback, AnAdBreakAFailureAndANewSourceClearIt) {
  for (const Input& input : {Input{AdBreakStarted{}}, Input{PlaybackFailed{}},
                             Input{LoadStarted{}}, Input{SourceCleared{}}}) {
    Harness harness(Numbers());
    harness.Prepare(true);
    Forward(harness);
    ASSERT_TRUE(Skip(harness).has_value());
    harness.Send(input);
    EXPECT_FALSE(Skip(harness).has_value());
  }
}

TEST(SkipFeedback, ALiveStreamThatCannotRewindShowsNothing) {
  Harness harness(Numbers());
  harness.Send(LoadStarted{});
  harness.Send(DurationChanged{.duration_us = 0, .live = true});
  harness.Send(CanPlay{});
  Back(harness);
  EXPECT_FALSE(Skip(harness).has_value());
}

}
}
