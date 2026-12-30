#include "lux/desktop_ui/theme_animator.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/vector_pose.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/raster.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::theme::AnimationProperty;
using umbra::theme::ResolvedAnimation;
using umbra::theme::ResolvedKeyframe;
using umbra::theme::ResolvedTrack;
using umbra::theme::SvgIcon;
using umbra::theme::SvgNode;
using umbra::ui::AnimationSlot;

constexpr std::int64_t kStart = 1'000'000;

constexpr std::int64_t Ms(std::int64_t milliseconds) {
  return milliseconds * 1000;
}

SvgIcon Icon(const std::string& body) {
  return umbra::theme::ReadSvgIcon(R"(<svg viewBox="0 0 24 24">)" + body +
                                   "</svg>")
      .value();
}

const char* const kBar =
    R"(<path id="bar" fill="currentColor" d="M 4 4 L 12 4 L 12 8 L 4 8 Z"/>)";
const char* const kTallBar =
    R"(<path id="bar" fill="currentColor" d="M 4 4 L 20 4 L 20 16 L 4 16 Z"/>)";
const char* const kLine =
    R"(<path id="line" fill="none" stroke="currentColor" d="M 2 12 L 22 12"/>)";

ResolvedKeyframe Frame(double offset, double first, double second = 0) {
  ResolvedKeyframe frame;
  frame.offset = offset;
  frame.numbers = {first, second};
  return frame;
}

ResolvedKeyframe SourceFrame(double offset, const std::string& source) {
  ResolvedKeyframe frame;
  frame.offset = offset;
  frame.source = source;
  return frame;
}

ResolvedTrack Ramp(const std::string& target, AnimationProperty property,
                   double from_first, double to_first, double from_second = 0,
                   double to_second = 0) {
  ResolvedTrack track;
  track.target = target;
  track.property = property;
  track.keyframes = {Frame(0, from_first, from_second),
                     Frame(1, to_first, to_second)};
  return track;
}

ResolvedAnimation Animation(std::int64_t duration_ms,
                            std::vector<ResolvedTrack> tracks,
                            bool is_loop = false) {
  ResolvedAnimation animation;
  animation.duration_ms = duration_ms;
  animation.is_loop = is_loop;
  animation.tracks = std::move(tracks);
  return animation;
}

std::shared_ptr<ThemeSources> Sources() {
  auto theme = std::make_shared<ThemeSources>();
  ResolvedTrack items = Ramp("items", AnimationProperty::kOpacity, 0, 1);
  items.stagger_ms = 10;
  theme->animations["controls.show"] = Animation(
      100, {Ramp("region.bottom", AnimationProperty::kTranslate, 0, 0, 1, 0),
            items});
  theme->animations["controls.hide"] =
      Animation(100, {Ramp("region", AnimationProperty::kOpacity, 1, 0)});
  theme->animations["seek"] = Animation(
      200, {Ramp("icon", AnimationProperty::kTranslate, 0, 1),
            Ramp("decoration.ripple", AnimationProperty::kOpacity, 1, 0)});
  theme->animations["scrub"] =
      Animation(100, {Ramp("knob", AnimationProperty::kScale, 1, 2, 1, 2),
                      Ramp("track", AnimationProperty::kScale, 1, 1, 1, 3)});
  theme->animations["loading"] =
      Animation(1000, {Ramp("icon", AnimationProperty::kRotate, 0, 360)}, true);
  theme->animations["playPause"] = Animation(100, {ResolvedTrack{}});
  ResolvedTrack& morph = theme->animations["playPause"].tracks.front();
  morph.target = "icon";
  morph.property = AnimationProperty::kPath;
  morph.keyframes = {SourceFrame(0, "from"), SourceFrame(1, "to")};
  theme->animations["volume"] =
      Animation(100, {Ramp("icon", AnimationProperty::kScale, 2, 1, 2, 1)});
  theme->animations["captionsToggle"] =
      Animation(100, {Ramp("icon", AnimationProperty::kOpacity, 0, 1)});
  theme->animations["fullscreenToggle"] =
      Animation(100, {Ramp("icon", AnimationProperty::kOpacity, 0, 1)});
  theme->animations["error"] = Animation(
      100, {Ramp("icon", AnimationProperty::kOpacity, 0, 1),
            Ramp("region.centre", AnimationProperty::kOpacity, 0, 1)});
  for (const auto& [slot, animation] : theme->animations) {
    theme->slots.insert(slot);
  }
  theme->icons.emplace("play", Icon(kBar));
  theme->icons.emplace("pause", Icon(kTallBar));
  theme->icons.emplace("seek_forward", Icon(kBar));
  theme->icons.emplace("seek_back", Icon(kBar));
  theme->icons.emplace("spinner", Icon(kLine));
  theme->decorations.emplace("ripple", Icon(kBar));
  return theme;
}

umbra::ui::ViewModel Started(std::uint64_t sequence, AnimationSlot slot) {
  umbra::ui::ViewModel view_model;
  umbra::ui::AnimationStart start;
  start.sequence = sequence;
  start.slot = slot;
  start.at_us = kStart;
  view_model.animations.starts.push_back(start);
  return view_model;
}

umbra::ui::ViewModel Looping(bool static_icon = false) {
  umbra::ui::ViewModel view_model;
  view_model.animations.loops.push_back(
      umbra::ui::AnimationLoop{.slot = AnimationSlot::kLoading,
                               .static_icon = static_icon,
                               .reduced = false});
  return view_model;
}

float Width(const SvgIcon& icon) {
  double right = 0;
  double left = 24;
  for (const SvgNode& node : icon.nodes) {
    for (const auto& command : node.commands) {
      right = std::max(right, command.end.x);
      left = std::min(left, command.end.x);
    }
  }
  return static_cast<float>(right - left);
}

TEST(TrackPositionTest, WaitsForTheDelayAndTheStaggerThenHoldsTheEnd) {
  ResolvedAnimation animation = Animation(100, {});
  animation.delay_ms = 20;
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 10, 0, 0, false), 0);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 10, 0, Ms(70), false), 0.5);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 10, 3, Ms(100), false), 0.5);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 10, 0, Ms(900), false), 1);
}

TEST(TrackPositionTest, CapsTheTotalStagger) {
  const ResolvedAnimation animation = Animation(100, {});
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 100, 50, Ms(450), false), 0.5);
}

TEST(TrackPositionTest, PlaysReversibleAnimationsBackwards) {
  const ResolvedAnimation animation = Animation(100, {});
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 0, 0, Ms(25), true), 0.75);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 0, 0, Ms(500), true), 0);
}

TEST(TrackPositionTest, RepeatsAndAlternatesLoops) {
  ResolvedAnimation animation = Animation(100, {}, true);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 0, 0, Ms(125), false), 0.25);
  animation.alternate = true;
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 0, 0, Ms(125), false), 0.75);
  EXPECT_DOUBLE_EQ(TrackPosition(animation, 0, 0, Ms(225), false), 0.25);
}

TEST(SampleTrackTest, InterpolatesBetweenTheSurroundingKeyframes) {
  ResolvedTrack track;
  track.keyframes = {Frame(0, 0, 10), Frame(0.5, 1, 20), Frame(1, 3, 40)};
  EXPECT_DOUBLE_EQ(SampleTrack(track, 0.25).numbers[0], 0.5);
  EXPECT_DOUBLE_EQ(SampleTrack(track, 0.25).numbers[1], 15);
  EXPECT_DOUBLE_EQ(SampleTrack(track, 0.75).numbers[0], 2);
  EXPECT_DOUBLE_EQ(SampleTrack(track, 1).numbers[1], 40);
  EXPECT_DOUBLE_EQ(SampleTrack(track, -1).numbers[0], 0);
}

TEST(SampleTrackTest, MixesColoursAndNamesTheSources) {
  ResolvedTrack track;
  track.keyframes = {SourceFrame(0, "a"), SourceFrame(1, "b")};
  track.keyframes[0].colour = {.red = 0, .green = 0, .blue = 0, .alpha = 1};
  track.keyframes[1].colour = {.red = 1, .green = 0.5, .blue = 0, .alpha = 1};
  const TrackValue value = SampleTrack(track, 0.5);
  EXPECT_EQ(value.from, "a");
  EXPECT_EQ(value.to, "b");
  EXPECT_DOUBLE_EQ(value.mix, 0.5);
  EXPECT_FLOAT_EQ(value.colour.red, 0.5F);
  EXPECT_FLOAT_EQ(value.colour.green, 0.25F);
}

TEST(SampleTrackTest, AnEmptyTrackIsStill) {
  EXPECT_DOUBLE_EQ(SampleTrack(ResolvedTrack{}, 0.5).numbers[0], 0);
}

TEST(PoseTest, ScalesAboutItsOriginAndTranslatesByTheBoxSize) {
  Pose pose;
  pose.scale = {2, 2};
  pose.translate = {0.5F, 0};
  const Affine transform = pose.Over(Rect{10, 10, 20, 20});
  const Point centre = transform.Apply({20, 20});
  EXPECT_FLOAT_EQ(centre.x, 30);
  EXPECT_FLOAT_EQ(centre.y, 20);
  const Point corner = transform.Apply({10, 10});
  EXPECT_FLOAT_EQ(corner.x, 10);
  EXPECT_FLOAT_EQ(corner.y, 0);
}

TEST(PoseTest, TurnsClockwiseAboutItsOrigin) {
  Pose pose;
  pose.rotate = 90;
  const Point turned = pose.Over(Rect{0, 0, 10, 10}).Apply({10, 5});
  EXPECT_NEAR(turned.x, 5, 1e-4);
  EXPECT_NEAR(turned.y, 10, 1e-4);
}

TEST(ThemeAnimatorTest, DoesNothingWithoutATheme) {
  ThemeAnimator animator;
  animator.Update(Started(1, AnimationSlot::kControlsShow), kStart);
  EXPECT_FALSE(animator.Active(kStart));
  EXPECT_FALSE(animator.Animates(AnimationSlot::kControlsShow));
  EXPECT_TRUE(animator.Items(0, kStart).Still());
  EXPECT_FALSE(animator.Spinner(kStart).has_value());
  EXPECT_FALSE(animator.Error(kStart).has_value());
  EXPECT_FALSE(animator.Seek(kStart).has_value());
}

TEST(ThemeAnimatorTest, ReplayEntersOnceFor220Milliseconds) {
  ThemeAnimator animator;
  const auto theme = Sources();
  animator.SetTheme(theme);
  umbra::ui::ViewModel ended;
  umbra::ui::ControlView replay;
  replay.id = umbra::ui::ControlId::kReplayCentre;
  replay.visible = true;
  ended.controls.controls.push_back(replay);
  animator.Update(ended, kStart);
  EXPECT_FLOAT_EQ(animator.Replay(kStart).opacity, 0);
  EXPECT_FLOAT_EQ(animator.Replay(kStart).scale.x, 0.7F);
  animator.Update(ended, kStart + Ms(110));
  EXPECT_GT(animator.Replay(kStart + Ms(110)).opacity, 0.5F);
  EXPECT_TRUE(animator.Active(kStart + Ms(219)));
  EXPECT_TRUE(animator.Replay(kStart + Ms(220)).Still());
  EXPECT_FALSE(animator.Active(kStart + Ms(220)));

  animator.Update({}, kStart + Ms(221));
  auto reduced_theme = Sources();
  reduced_theme->reduced_motion = true;
  animator.SetTheme(std::move(reduced_theme));
  animator.Update(ended, kStart + Ms(222));
  EXPECT_TRUE(animator.Replay(kStart + Ms(222)).Still());
  EXPECT_FALSE(animator.Active(kStart + Ms(222)));
}

TEST(ThemeAnimatorTest, StaggersItemsAndStopsAfterTheLastOne) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kControlsShow), kStart);
  EXPECT_FLOAT_EQ(animator.Items(0, kStart + Ms(50)).opacity, 0.5F);
  EXPECT_FLOAT_EQ(animator.Items(2, kStart + Ms(50)).opacity, 0.3F);
  EXPECT_FLOAT_EQ(animator.Region("bottom", 0, kStart).translate.y, 1);
  EXPECT_TRUE(animator.Region("top", 0, kStart).Still());
  EXPECT_TRUE(animator.Active(kStart + Ms(105)));
  EXPECT_FALSE(animator.Active(kStart + Ms(1000)));
  EXPECT_TRUE(animator.Items(2, kStart + Ms(1000)).Still());
}

TEST(ThemeAnimatorTest, AStartIsPlayedOnceAndShowReplacesHide) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kControlsHide), kStart);
  EXPECT_TRUE(animator.Playing(AnimationSlot::kControlsHide, kStart));
  animator.Update(Started(2, AnimationSlot::kControlsShow), kStart);
  EXPECT_FALSE(animator.Playing(AnimationSlot::kControlsHide, kStart));
  animator.Update(Started(1, AnimationSlot::kControlsHide), kStart);
  EXPECT_FALSE(animator.Playing(AnimationSlot::kControlsHide, kStart));
  EXPECT_TRUE(animator.Playing(AnimationSlot::kControlsShow, kStart));
}

TEST(ThemeAnimatorTest, ASkippedStartShowsTheEndState) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kControlsShow), kStart);
  umbra::ui::ViewModel skipped = Started(2, AnimationSlot::kControlsShow);
  skipped.animations.starts.front().at_end = true;
  animator.Update(skipped, kStart + Ms(10));
  EXPECT_FALSE(animator.Active(kStart + Ms(10)));
  EXPECT_TRUE(animator.Items(0, kStart + Ms(10)).Still());
  EXPECT_TRUE(animator.Region("bottom", 0, kStart + Ms(10)).Still());
}

TEST(ThemeAnimatorTest, GivingWayJumpsToTheEndState) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kControlsShow), kStart);
  umbra::ui::ViewModel view_model;
  view_model.animations.give_way = true;
  animator.Update(view_model, kStart + Ms(10));
  EXPECT_FALSE(animator.Active(kStart + Ms(10)));
  EXPECT_TRUE(animator.Items(1, kStart + Ms(10)).Still());
}

TEST(ThemeAnimatorTest, ScrubMovesTheKnobAndTheTrack) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kScrub), kStart);
  EXPECT_FLOAT_EQ(animator.Knob(kStart + Ms(50)).scale.x, 1.5F);
  EXPECT_FLOAT_EQ(animator.Track(kStart + Ms(50)).scale.y, 2);
}

TEST(ThemeAnimatorTest, ASeekBackwardsIsMirrored) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  umbra::ui::ViewModel view_model = Started(1, AnimationSlot::kSeek);
  view_model.animations.starts.front().mirrored = true;
  animator.Update(view_model, kStart);
  const std::optional<SeekFeedback> feedback = animator.Seek(kStart + Ms(100));
  ASSERT_TRUE(feedback.has_value());
  EXPECT_EQ(feedback->icon, IconId::kSeekBack);
  EXPECT_TRUE(feedback->backwards);
  EXPECT_FLOAT_EQ(feedback->motion.pose.translate.x, -0.5F);
  ASSERT_EQ(feedback->motion.decorations.size(), 1U);
  EXPECT_FLOAT_EQ(feedback->motion.decorations.front().pose.opacity, 0.5F);
  EXPECT_FALSE(animator.Seek(kStart + Ms(200)).has_value());
}

TEST(ThemeAnimatorTest, MorphsBetweenTheIconsTheStartNames) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  umbra::ui::ViewModel view_model = Started(1, AnimationSlot::kPlayPause);
  view_model.animations.starts.front().from = "icon.play";
  view_model.animations.starts.front().to = "icon.pause";
  animator.Update(view_model, kStart);
  const std::optional<IconMotion> motion = animator.Control(
      umbra::ui::ControlId::kPlayPause, IconId::kPause, kStart + Ms(50));
  ASSERT_TRUE(motion.has_value());
  ASSERT_EQ(motion->layers.size(), 1U);
  EXPECT_FLOAT_EQ(Width(*motion->layers.front().shape), 12);
}

TEST(ThemeAnimatorTest, EachControlSlotAnimatesItsOwnControl) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kVolume), kStart);
  animator.Update(Started(2, AnimationSlot::kCaptionsToggle), kStart);
  animator.Update(Started(3, AnimationSlot::kFullscreenToggle), kStart);
  const std::int64_t half = kStart + Ms(50);
  const std::optional<IconMotion> volume =
      animator.Control(umbra::ui::ControlId::kMute, IconId::kVolumeOff, half);
  ASSERT_TRUE(volume.has_value());
  EXPECT_FLOAT_EQ(volume->pose.scale.x, 1.5F);
  EXPECT_TRUE(volume->layers.empty());
  EXPECT_TRUE(
      animator
          .Control(umbra::ui::ControlId::kFirstCustom, IconId::kCaptions, half)
          .has_value());
  EXPECT_TRUE(animator
                  .Control(umbra::ui::ControlId::kFullscreen,
                           IconId::kFullscreenExit, half)
                  .has_value());
  EXPECT_FALSE(
      animator.Control(umbra::ui::ControlId::kPlayPause, IconId::kPause, half)
          .has_value());
  EXPECT_FALSE(
      animator.Control(umbra::ui::ControlId::kSettings, IconId::kSettings, half)
          .has_value());
}

TEST(ThemeAnimatorTest, TheErrorSlotMovesTheIconAndTheCentreRegion) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kError), kStart);
  const std::optional<IconMotion> motion = animator.Error(kStart + Ms(50));
  ASSERT_TRUE(motion.has_value());
  EXPECT_FLOAT_EQ(motion->pose.opacity, 0.5F);
  EXPECT_FLOAT_EQ(animator.Region("centre", 0, kStart + Ms(25)).opacity, 0.25F);
}

TEST(ThemeAnimatorTest, ASeekBackwardsMirrorsNamedPartsToo) {
  auto theme = Sources();
  theme->icons.insert_or_assign("seek_back", Icon(kBar));
  theme->animations["seek"] =
      Animation(200, {Ramp("icon.bar", AnimationProperty::kTranslate, 0, 1)});
  for (const bool mirrored : {false, true}) {
    ThemeAnimator animator;
    animator.SetTheme(theme);
    umbra::ui::ViewModel view_model = Started(1, AnimationSlot::kSeek);
    view_model.animations.starts.front().mirrored = mirrored;
    animator.Update(view_model, kStart);
    const std::optional<SeekFeedback> feedback =
        animator.Seek(kStart + Ms(100));
    ASSERT_TRUE(feedback.has_value());
    ASSERT_EQ(feedback->motion.layers.size(), 1U);
    const SvgNode& bar = feedback->motion.layers.front().shape->nodes.at(1);
    EXPECT_DOUBLE_EQ(bar.commands.front().end.x, mirrored ? 0 : 8);
  }
}

TEST(ThemeAnimatorTest, AMorphPlayedBackwardsStartsFromTheIconItLeaves) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  umbra::ui::ViewModel view_model = Started(1, AnimationSlot::kPlayPause);
  umbra::ui::AnimationStart& start = view_model.animations.starts.front();
  start.direction = umbra::ui::AnimationDirection::kBackwards;
  start.from = "icon.pause";
  start.to = "icon.play";
  animator.Update(view_model, kStart);
  const auto width = [&animator](std::int64_t at_us) {
    const std::optional<IconMotion> motion = animator.Control(
        umbra::ui::ControlId::kPlayPause, IconId::kPlay, at_us);
    return motion.has_value() && !motion->layers.empty()
               ? Width(*motion->layers.front().shape)
               : 0.0F;
  };
  EXPECT_FLOAT_EQ(width(kStart), 16);
  EXPECT_FLOAT_EQ(width(kStart + Ms(75)), 10);
}

TEST(ThemeAnimatorTest, ReservedSourcesResolveWhenTheStartNamesNoIcons) {
  auto theme = Sources();
  theme->icons.emplace("fullscreen_enter", Icon(kBar));
  theme->icons.emplace("fullscreen_exit", Icon(kTallBar));
  theme->animations["fullscreenToggle"] = theme->animations["playPause"];
  for (const bool backwards : {false, true}) {
    ThemeAnimator animator;
    animator.SetTheme(theme);
    umbra::ui::ViewModel view_model =
        Started(1, AnimationSlot::kFullscreenToggle);
    view_model.animations.starts.front().direction =
        backwards ? umbra::ui::AnimationDirection::kBackwards
                  : umbra::ui::AnimationDirection::kForwards;
    animator.Update(view_model, kStart);
    const std::optional<IconMotion> motion =
        animator.Control(umbra::ui::ControlId::kFullscreen,
                         IconId::kFullscreenExit, kStart + Ms(25));
    ASSERT_TRUE(motion.has_value());
    ASSERT_EQ(motion->layers.size(), 1U);
    EXPECT_FLOAT_EQ(Width(*motion->layers.front().shape), backwards ? 14 : 10);
  }
}

TEST(ThemeAnimatorTest, AStartForTheOtherMotionPreferenceShowsTheEndState) {
  for (const bool reduced_theme : {false, true}) {
    for (const bool reduced_start : {false, true}) {
      auto theme = Sources();
      theme->reduced_motion = reduced_theme;
      ThemeAnimator animator;
      animator.SetTheme(theme);
      umbra::ui::ViewModel view_model =
          Started(1, AnimationSlot::kControlsShow);
      view_model.animations.starts.front().reduced = reduced_start;
      animator.Update(view_model, kStart);
      EXPECT_EQ(animator.Active(kStart), reduced_theme == reduced_start)
          << reduced_theme << reduced_start;
    }
  }
}

TEST(ThemeAnimatorTest, AFillTrackOnTheWholeIconLeavesItsStrokeAlone) {
  auto theme = Sources();
  theme->icons.insert_or_assign("error", Icon(std::string(kBar) + kLine));
  theme->icons.emplace("replay", Icon(kBar));
  ResolvedTrack fill;
  fill.target = "icon";
  fill.property = AnimationProperty::kFill;
  fill.keyframes = {Frame(0, 0), Frame(1, 0)};
  fill.keyframes[0].colour =
      umbra::theme::Rgba{.red = 1, .green = 0, .blue = 0, .alpha = 1};
  fill.keyframes[1].colour =
      umbra::theme::Rgba{.red = 1, .green = 0, .blue = 0, .alpha = 1};
  theme->animations["error"] = Animation(100, {fill});
  ThemeAnimator animator;
  animator.SetTheme(theme);
  animator.Update(Started(1, AnimationSlot::kError), kStart);
  const std::optional<IconMotion> motion = animator.Error(kStart + Ms(50));
  ASSERT_TRUE(motion.has_value());
  EXPECT_FALSE(motion->pose.colour.has_value());
  ASSERT_EQ(motion->layers.size(), 2U);
  EXPECT_EQ(motion->layers[0].colour, (Rgba{1, 0, 0, 1}));
  EXPECT_FALSE(motion->layers[1].colour.has_value());
}

TEST(ThemeAnimatorTest, AnimatedColoursAreReadInTheThemesPalette) {
  const umbra::theme::Rgba red{.red = 1, .green = 0, .blue = 0, .alpha = 1};
  const umbra::theme::Rgba expected =
      umbra::theme::ToExtendedSrgb(red, umbra::theme::Palette::kDisplayP3);
  const Rgba shown{
      static_cast<float>(expected.red), static_cast<float>(expected.green),
      static_cast<float>(expected.blue), static_cast<float>(expected.alpha)};
  ASSERT_GT(shown.red, 1.0F);
  ResolvedTrack fill;
  fill.target = "icon";
  fill.property = AnimationProperty::kFill;
  fill.keyframes = {Frame(0, 0), Frame(1, 0)};
  fill.keyframes[0].colour = red;
  fill.keyframes[1].colour = red;
  auto theme = Sources();
  theme->palette = umbra::theme::Palette::kDisplayP3;
  theme->animations["error"] = Animation(100, {fill});

  theme->icons.insert_or_assign("error", Icon(kBar));
  ThemeAnimator whole;
  whole.SetTheme(theme);
  whole.Update(Started(1, AnimationSlot::kError), kStart);
  const std::optional<IconMotion> one = whole.Error(kStart + Ms(50));
  ASSERT_TRUE(one.has_value());
  EXPECT_EQ(one->pose.colour, shown);

  theme->icons.insert_or_assign("error", Icon(std::string(kBar) + kLine));
  ThemeAnimator shapes;
  shapes.SetTheme(theme);
  shapes.Update(Started(1, AnimationSlot::kError), kStart);
  const std::optional<IconMotion> two = shapes.Error(kStart + Ms(50));
  ASSERT_TRUE(two.has_value());
  ASSERT_EQ(two->layers.size(), 2U);
  EXPECT_EQ(two->layers[0].colour, shown);
}

TEST(ThemeAnimatorTest, ALoopRunsFromWhenItFirstAppeared) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Looping(), kStart);
  animator.Update(Looping(), kStart + Ms(250));
  EXPECT_TRUE(animator.Active(kStart + Ms(5000)));
  const std::optional<IconMotion> motion = animator.Spinner(kStart + Ms(1250));
  ASSERT_TRUE(motion.has_value());
  EXPECT_FLOAT_EQ(motion->pose.rotate, 90);
  animator.Update(umbra::ui::ViewModel{}, kStart + Ms(1300));
  EXPECT_FALSE(animator.Active(kStart + Ms(1300)));
  EXPECT_FALSE(animator.Spinner(kStart + Ms(1300)).has_value());
}

TEST(ThemeAnimatorTest, AStaticLoopShowsAStillIcon) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Looping(true), kStart);
  EXPECT_FALSE(animator.Active(kStart + Ms(250)));
  const std::optional<IconMotion> motion = animator.Spinner(kStart + Ms(250));
  ASSERT_TRUE(motion.has_value());
  EXPECT_TRUE(motion->pose.Still());
  EXPECT_TRUE(motion->layers.empty());
}

TEST(ThemeAnimatorTest, ANewThemeForgetsWhatWasPlaying) {
  ThemeAnimator animator;
  animator.SetTheme(Sources());
  animator.Update(Started(1, AnimationSlot::kControlsShow), kStart);
  animator.Update(Looping(), kStart);
  animator.SetTheme(Sources());
  EXPECT_FALSE(animator.Active(kStart));
}

ShapeEdit Edit(const std::string& part, AnimationProperty property,
               double first, double second = 0) {
  ShapeEdit edit;
  edit.part = part;
  edit.property = property;
  edit.numbers = {first, second};
  return edit;
}

std::vector<IconLayer> Posed(const SvgIcon& icon, const ShapeEdit& edit) {
  return PoseShape(icon, std::vector<ShapeEdit>{edit});
}

TEST(PoseShapeTest, MorphsMatchingPartsPointByPoint) {
  const SvgIcon from = Icon(kBar);
  const SvgIcon to = Icon(kTallBar);
  ShapeEdit edit = Edit("", AnimationProperty::kPath, 0);
  edit.from = &from;
  edit.to = &to;
  edit.mix = 0.25;
  EXPECT_FLOAT_EQ(Width(*Posed(from, edit).front().shape), 10);
  edit.mix = 1;
  EXPECT_FLOAT_EQ(Width(*Posed(from, edit).front().shape), 16);
}

TEST(PoseShapeTest, MovesOnlyTheNamedPart) {
  const SvgIcon icon = Icon(std::string(kBar) + kLine);
  const std::vector<IconLayer> layers =
      Posed(icon, Edit("bar", AnimationProperty::kTranslate, 1, 0));
  const SvgIcon& posed = *layers.front().shape;
  ASSERT_EQ(posed.nodes.size(), icon.nodes.size());
  EXPECT_DOUBLE_EQ(posed.nodes[1].commands.front().end.x, 12);
  EXPECT_DOUBLE_EQ(posed.nodes[2].commands.front().end.x, 2);
}

TEST(PoseShapeTest, ScalesRotatesAndFadesAPart) {
  const SvgIcon icon = Icon(kBar);
  const SvgIcon scaled =
      *Posed(icon, Edit("bar", AnimationProperty::kScale, 2, 1)).front().shape;
  EXPECT_FLOAT_EQ(Width(scaled), 16);
  const SvgIcon turned =
      *Posed(icon, Edit("bar", AnimationProperty::kRotate, 90)).front().shape;
  EXPECT_NEAR(Width(turned), 4, 1e-4);
  const SvgIcon faded =
      *Posed(icon, Edit("bar", AnimationProperty::kOpacity, 0.5)).front().shape;
  EXPECT_EQ(faded.nodes[1].attributes.at("opacity"), "0.5");
}

TEST(PoseShapeTest, TrimsTheStrokeAndKeepsTheFill) {
  const SvgIcon icon = Icon(kLine);
  const SvgIcon trimmed =
      *Posed(icon, Edit("line", AnimationProperty::kTrim, 0.25, 0.75))
           .front()
           .shape;
  ASSERT_EQ(trimmed.nodes.size(), icon.nodes.size() + 2);
  EXPECT_EQ(trimmed.nodes[1].element, "g");
  EXPECT_EQ(trimmed.nodes[1].attributes.at("id"), "line");
  const SvgNode& fill = trimmed.nodes[icon.nodes.size()];
  EXPECT_EQ(fill.parent, 1U);
  EXPECT_EQ(fill.attributes.at("stroke"), "none");
  const SvgNode& stroke = trimmed.nodes.back();
  EXPECT_EQ(stroke.parent, 1U);
  EXPECT_EQ(stroke.attributes.at("fill"), "none");
  ASSERT_EQ(stroke.commands.size(), 2U);
  EXPECT_NEAR(stroke.commands.front().end.x, 7, 1e-3);
  EXPECT_NEAR(stroke.commands.back().end.x, 17, 1e-3);
}

TEST(PoseShapeTest, AFullTrimLeavesTheShapeAlone) {
  const SvgIcon icon = Icon(kLine);
  const std::vector<IconLayer> layers =
      Posed(icon, Edit("line", AnimationProperty::kTrim, 0, 1));
  EXPECT_EQ(layers.front().shape->nodes.size(), icon.nodes.size());
}

TEST(PoseShapeTest, ClipsToTheMixedShapeAndStillWritesAnIcon) {
  const SvgIcon icon = Icon(kTallBar);
  const SvgIcon narrow = Icon(kBar);
  ShapeEdit edit = Edit("", AnimationProperty::kClip, 0);
  edit.from = &narrow;
  edit.to = &icon;
  edit.mix = 0.5;
  const std::vector<IconLayer> layers = Posed(icon, edit);
  const SvgIcon& clipped = *layers.front().shape;
  EXPECT_EQ(clipped.nodes.front().attributes.at("clip-path"),
            "url(#lux-motion-clip-0)");
  EXPECT_EQ(clipped.nodes.back().element, "path");
  EXPECT_TRUE(umbra::theme::WriteSvgIcon(clipped).ok());
}

std::vector<std::uint8_t> Coverage(const SvgIcon& icon) {
  return umbra::theme::RasteriseIcon(icon, 24, 24).value().pixels;
}

std::uint8_t At(const std::vector<std::uint8_t>& coverage, int x, int y) {
  return coverage.at((static_cast<std::size_t>(y) * 24) + x);
}

ShapeEdit Colour(const std::string& part, AnimationProperty property,
                 const Rgba& colour) {
  ShapeEdit edit = Edit(part, property, 0);
  edit.colour = colour;
  return edit;
}

constexpr Rgba kRed{1, 0, 0, 1};
constexpr Rgba kBlue{0, 0, 1, 1};

TEST(PoseShapeTest, AColouredPartBecomesItsOwnLayer) {
  const SvgIcon icon = Icon(std::string(kBar) + kLine);
  const std::vector<IconLayer> layers =
      Posed(icon, Colour("bar", AnimationProperty::kFill, kRed));
  ASSERT_EQ(layers.size(), 2U);
  EXPECT_EQ(layers[0].colour, kRed);
  EXPECT_FALSE(layers[1].colour.has_value());
  EXPECT_GT(At(Coverage(*layers[0].shape), 6, 6), 0);
  EXPECT_EQ(At(Coverage(*layers[0].shape), 18, 11), 0);
  EXPECT_EQ(At(Coverage(*layers[1].shape), 6, 6), 0);
  EXPECT_GT(At(Coverage(*layers[1].shape), 18, 11), 0);
}

TEST(PoseShapeTest, ColouredLayersKeepThePaintOrder) {
  const std::string rear =
      R"(<path id="rear" fill="currentColor" d="M 2 2 L 14 2 L 14 14 Z"/>)";
  const std::string front =
      R"(<path id="front" fill="currentColor" d="M 8 2 L 20 2 L 8 14 Z"/>)";
  const std::vector<IconLayer> layers =
      Posed(Icon(rear + front), Colour("rear", AnimationProperty::kFill, kRed));
  ASSERT_EQ(layers.size(), 2U);
  EXPECT_EQ(layers[0].colour, kRed);
  EXPECT_FALSE(layers[1].colour.has_value());
}

TEST(PoseShapeTest, FillAndStrokeTracksColourOnlyTheirOwnPaint) {
  const std::string box =
      R"(<path id="box" fill="currentColor" stroke="currentColor" )"
      R"(stroke-width="2" d="M 6 6 L 18 6 L 18 18 L 6 18 Z"/>)";
  const std::vector<ShapeEdit> edits{
      Colour("box", AnimationProperty::kFill, kRed),
      Colour("box", AnimationProperty::kStroke, kBlue)};
  const std::vector<IconLayer> layers = PoseShape(Icon(box), edits);
  ASSERT_EQ(layers.size(), 2U);
  EXPECT_EQ(layers[0].colour, kRed);
  EXPECT_EQ(layers[1].colour, kBlue);
  EXPECT_GT(At(Coverage(*layers[0].shape), 12, 12), 0);
  EXPECT_EQ(At(Coverage(*layers[0].shape), 5, 12), 0);
  EXPECT_EQ(At(Coverage(*layers[1].shape), 12, 12), 0);
  EXPECT_GT(At(Coverage(*layers[1].shape), 5, 12), 0);
}

TEST(PoseShapeTest, ATrimmedStrokeMovesWithItsPart) {
  const std::vector<ShapeEdit> edits{
      Edit("line", AnimationProperty::kTrim, 0, 0.5),
      Edit("line", AnimationProperty::kTranslate, 0, 0),
      Edit("line", AnimationProperty::kDashOffset, 3)};
  std::vector<ShapeEdit> moved = edits;
  moved[1].numbers = {0.25, 0};
  const SvgIcon posed = *PoseShape(Icon(kLine), moved).front().shape;
  const SvgNode& stroke = posed.nodes.back();
  EXPECT_NEAR(stroke.commands.front().end.x, 7, 1e-3);
  EXPECT_EQ(stroke.attributes.at("stroke-dashoffset"), "3");
}

TEST(PoseShapeTest, ATrimKeepsThePaintOrder) {
  const SvgIcon icon = Icon(std::string(kLine) + kBar);
  const std::vector<IconLayer> layers =
      Posed(icon, Edit("line", AnimationProperty::kTrim, 0, 0.5));
  const std::vector<IconLayer> coloured = PoseShape(
      *layers.front().shape,
      std::vector<ShapeEdit>{Colour("bar", AnimationProperty::kFill, kRed)});
  ASSERT_EQ(coloured.size(), 2U);
  EXPECT_FALSE(coloured[0].colour.has_value());
  EXPECT_EQ(coloured[1].colour, kRed);
}

TEST(PoseShapeTest, EachClippedPartUsesItsOwnClip) {
  const std::string left =
      R"(<path id="left" fill="currentColor" d="M 0 0 L 12 0 L 12 24 L 0 24 Z"/>)";
  const std::string right = R"(<path id="right" fill="currentColor" )"
                            R"(d="M 12 0 L 24 0 L 24 24 L 12 24 Z"/>)";
  const SvgIcon top = Icon(R"(<path d="M 0 0 L 12 0 L 12 6 L 0 6 Z"/>)");
  const SvgIcon bottom =
      Icon(R"(<path d="M 12 18 L 24 18 L 24 24 L 12 24 Z"/>)");
  ShapeEdit first = Edit("left", AnimationProperty::kClip, 0);
  first.from = &top;
  first.to = &top;
  ShapeEdit second = Edit("right", AnimationProperty::kClip, 0);
  second.from = &bottom;
  second.to = &bottom;
  const std::vector<std::uint8_t> drawn = Coverage(
      *PoseShape(Icon(left + right), std::vector<ShapeEdit>{first, second})
           .front()
           .shape);
  EXPECT_GT(At(drawn, 6, 3), 0);
  EXPECT_EQ(At(drawn, 6, 21), 0);
  EXPECT_GT(At(drawn, 18, 21), 0);
  EXPECT_EQ(At(drawn, 18, 3), 0);
}

TEST(PoseShapeTest, AClipKeepsItsSourcesClipRule) {
  const SvgIcon icon =
      Icon(R"(<path fill="currentColor" d="M 0 0 L 24 0 L 24 24 L 0 24 Z"/>)");
  const SvgIcon ring =
      Icon(R"(<g clip-rule="evenodd"><path d="M 2 2 L 22 2 L 22 22 L 2 22 Z )"
           R"(M 8 8 L 16 8 L 16 16 L 8 16 Z"/></g>)");
  ShapeEdit edit = Edit("", AnimationProperty::kClip, 0);
  edit.from = &ring;
  edit.to = &ring;
  const std::vector<std::uint8_t> drawn =
      Coverage(*Posed(icon, edit).front().shape);
  EXPECT_GT(At(drawn, 4, 12), 0);
  EXPECT_EQ(At(drawn, 12, 12), 0);
}

TEST(PoseShapeTest, AStopTrackChangesOnlyItsPartsGradient) {
  const std::string gradients =
      R"(<defs><linearGradient id="g">)"
      R"(<stop offset="0"/><stop offset="1"/></linearGradient>)"
      R"(<linearGradient id="h"><stop offset="0"/><stop offset="1"/>)"
      R"(</linearGradient></defs>)";
  const std::string shapes =
      R"x(<path id="a" fill="url(#g)" d="M 0 0 L 8 0 L 8 8 Z"/>)x"
      R"x(<path id="b" fill="url(#h)" d="M 8 0 L 16 0 L 16 8 Z"/>)x"
      R"x(<path id="c" fill="url(#g)" d="M 16 0 L 24 0 L 24 8 Z"/>)x";
  ShapeEdit edit = Edit("a", AnimationProperty::kStopColor, 0);
  edit.colour = Rgba{0, 0, 0, 0.25F};
  const SvgIcon icon = Icon(gradients + shapes);
  const SvgIcon posed = *Posed(icon, edit).front().shape;
  std::vector<std::string> fills;
  std::vector<std::string> faded;
  for (const SvgNode& node : posed.nodes) {
    if (node.attributes.contains("fill")) {
      fills.push_back(node.attributes.at("fill"));
    }
    if (node.element == "stop" && node.attributes.contains("stop-opacity")) {
      faded.push_back(posed.nodes.at(*node.parent).attributes.at("id"));
    }
  }
  EXPECT_EQ(fills, (std::vector<std::string>{"url(#lux-motion-gradient-0)",
                                             "url(#h)", "url(#g)"}));
  EXPECT_EQ(faded, std::vector<std::string>{"lux-motion-gradient-0"});
}

TEST(IconSpareCellTest, RedrawsAPosedShapeWithoutTouchingTheNamedIcons) {
  IconSet icons;
  for (std::size_t i = 0; i < kIconCount; ++i) {
    icons.emplace(IconName(static_cast<IconId>(i)), Icon(kBar));
  }
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(icons, 1, 2);
  ASSERT_TRUE(atlas.ok()) << atlas.status();
  ASSERT_EQ(atlas->SpareCells(), 2U);
  const std::vector<std::uint8_t> before = atlas->Pixels();
  ASSERT_TRUE(atlas->RedrawSpare(1, Icon(kTallBar)).ok());
  EXPECT_NE(atlas->Pixels(), before);
  ASSERT_TRUE(atlas->DirtyRegion().has_value());
  EXPECT_EQ(atlas->DirtyRegion()->x, atlas->SpareRegion(1).x);
  EXPECT_EQ(atlas->DirtyRegion()->y, atlas->SpareRegion(1).y);
  EXPECT_FALSE(atlas->RedrawSpare(2, Icon(kBar)).ok());
  EXPECT_GE(atlas->Height(),
            atlas->SpareRegion(1).y + atlas->SpareRegion(1).height);
}

}
}
