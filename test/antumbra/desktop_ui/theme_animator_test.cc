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
  ASSERT_EQ(trimmed.nodes.size(), icon.nodes.size() + 1);
  EXPECT_EQ(trimmed.nodes[1].attributes.at("stroke"), "none");
  const SvgNode& stroke = trimmed.nodes.back();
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
            "url(#lux-motion-clip)");
  EXPECT_EQ(clipped.nodes.back().element, "path");
  EXPECT_TRUE(umbra::theme::WriteSvgIcon(clipped).ok());
}

TEST(PoseShapeTest, AColouredPartBecomesItsOwnLayer) {
  const SvgIcon icon = Icon(std::string(kBar) + kLine);
  ShapeEdit edit = Edit("bar", AnimationProperty::kFill, 0);
  edit.colour = Rgba{1, 0, 0, 1};
  const std::vector<IconLayer> layers = Posed(icon, edit);
  ASSERT_EQ(layers.size(), 2U);
  EXPECT_FALSE(layers[0].colour.has_value());
  EXPECT_TRUE(layers[0].shape->nodes[1].commands.empty());
  EXPECT_FALSE(layers[0].shape->nodes[2].commands.empty());
  EXPECT_EQ(layers[1].colour, (Rgba{1, 0, 0, 1}));
  EXPECT_TRUE(layers[1].shape->nodes[2].commands.empty());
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
