#include "lux/desktop_ui/theme_animator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/vector_pose.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/replay_defaults.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::theme::AnimationProperty;
using umbra::theme::ResolvedAnimation;
using umbra::theme::ResolvedKeyframe;
using umbra::theme::ResolvedTrack;
using umbra::ui::AnimationSlot;

constexpr std::int64_t kMicrosPerMilli = 1000;

std::size_t Index(AnimationSlot slot) { return static_cast<std::size_t>(slot); }

double Lerp(double from, double to, double t) {
  return from + ((to - from) * t);
}

float Channel(double from, double to, double t) {
  return static_cast<float>(std::clamp(Lerp(from, to, t), 0.0, 1.0));
}

std::int64_t StaggerMs(std::int64_t stagger_ms, std::size_t index) {
  return std::min(umbra::theme::kMaxTotalStaggerMs,
                  stagger_ms * static_cast<std::int64_t>(index));
}

bool Targets(const ResolvedTrack& track, std::string_view target) {
  return track.target == target;
}

void Apply(Pose& pose, const ResolvedTrack& track, const TrackValue& value,
           bool mirrored) {
  const auto origin_x =
      static_cast<float>(mirrored ? 1 - track.origin[0] : track.origin[0]);
  const Point origin{origin_x, static_cast<float>(track.origin[1])};
  const auto first = static_cast<float>(value.numbers[0]);
  const auto second = static_cast<float>(value.numbers[1]);
  switch (track.property) {
    case AnimationProperty::kOpacity:
      pose.opacity *= std::clamp(first, 0.0F, 1.0F);
      break;
    case AnimationProperty::kTranslate:
      pose.translate.x += mirrored ? -first : first;
      pose.translate.y += second;
      break;
    case AnimationProperty::kScale:
      pose.scale.x *= std::max(first, 0.0F);
      pose.scale.y *= std::max(second, 0.0F);
      pose.scale_origin = origin;
      break;
    case AnimationProperty::kRotate:
      pose.rotate += mirrored ? -first : first;
      pose.rotate_origin = origin;
      break;
    case AnimationProperty::kFill:
    case AnimationProperty::kStroke:
      pose.colour = value.colour;
      break;
    case AnimationProperty::kPath:
    case AnimationProperty::kTrim:
    case AnimationProperty::kDashOffset:
    case AnimationProperty::kClip:
    case AnimationProperty::kStopColor:
    case AnimationProperty::kStopOffset:
      break;
  }
}

bool ReshapesDrawing(AnimationProperty property) {
  switch (property) {
    case AnimationProperty::kPath:
    case AnimationProperty::kTrim:
    case AnimationProperty::kDashOffset:
    case AnimationProperty::kClip:
    case AnimationProperty::kStopColor:
    case AnimationProperty::kStopOffset:
      return true;
    case AnimationProperty::kOpacity:
    case AnimationProperty::kTranslate:
    case AnimationProperty::kScale:
    case AnimationProperty::kRotate:
    case AnimationProperty::kFill:
    case AnimationProperty::kStroke:
      break;
  }
  return false;
}

std::optional<std::string_view> Named(std::string_view target,
                                      std::string_view kind) {
  if (target.size() > kind.size() + 1 && target.starts_with(kind) &&
      target[kind.size()] == '.') {
    return target.substr(kind.size() + 1);
  }
  return std::nullopt;
}

std::string_view ControlIconName(std::string_view token) {
  const std::size_t dot = token.find('.');
  return dot == std::string_view::npos ? token : token.substr(dot + 1);
}

bool Recolours(AnimationProperty property) {
  return property == AnimationProperty::kFill ||
         property == AnimationProperty::kStroke;
}

std::pair<std::string, std::string> IconPair(IconId from, IconId to) {
  return {std::string(IconName(from)), std::string(IconName(to))};
}

std::pair<std::string, std::string> RestingSources(AnimationSlot slot,
                                                   bool mirrored) {
  switch (slot) {
    case AnimationSlot::kPlayPause:
      return IconPair(IconId::kPlay, IconId::kPause);
    case AnimationSlot::kFullscreenToggle:
      return IconPair(IconId::kFullscreen, IconId::kFullscreenExit);
    case AnimationSlot::kCaptionsToggle:
      return IconPair(IconId::kCaptions, IconId::kCaptions);
    case AnimationSlot::kSeek: {
      const IconId icon = mirrored ? IconId::kSeekBack : IconId::kSeekForward;
      return IconPair(icon, icon);
    }
    case AnimationSlot::kLoading:
    case AnimationSlot::kBuffering:
      return IconPair(IconId::kSpinner, IconId::kSpinner);
    case AnimationSlot::kError:
      return IconPair(IconId::kError, IconId::kError);
    case AnimationSlot::kControlsShow:
    case AnimationSlot::kControlsHide:
    case AnimationSlot::kVolume:
    case AnimationSlot::kScrub:
      break;
  }
  return {};
}

std::pair<std::string, std::string> SourcesFor(
    const umbra::ui::AnimationStart& start) {
  std::string from(ControlIconName(start.from));
  std::string to(ControlIconName(start.to));
  if (from.empty() || to.empty()) {
    return RestingSources(start.slot, start.mirrored);
  }
  if (start.direction == umbra::ui::AnimationDirection::kBackwards) {
    std::swap(from, to);
  }
  return {std::move(from), std::move(to)};
}

std::optional<AnimationSlot> SlotOf(umbra::ui::ControlId id) {
  switch (id) {
    case umbra::ui::ControlId::kPlayPause:
      return AnimationSlot::kPlayPause;
    case umbra::ui::ControlId::kMute:
      return AnimationSlot::kVolume;
    case umbra::ui::ControlId::kFullscreen:
      return AnimationSlot::kFullscreenToggle;
    default:
      return std::nullopt;
  }
}

void Join(Pose& pose, const Pose& other) {
  pose.opacity *= other.opacity;
  pose.translate.x += other.translate.x;
  pose.translate.y += other.translate.y;
  pose.translate_y_px += other.translate_y_px;
  pose.scale.x *= other.scale.x;
  pose.scale.y *= other.scale.y;
  pose.rotate += other.rotate;
  if (other.scale != Point{1, 1}) {
    pose.scale_origin = other.scale_origin;
  }
  if (other.rotate != 0) {
    pose.rotate_origin = other.rotate_origin;
  }
}

std::int64_t Longest(const ResolvedAnimation& animation, std::size_t targets) {
  std::int64_t stagger = 0;
  for (const ResolvedTrack& track : animation.tracks) {
    stagger = std::max(
        stagger, StaggerMs(track.stagger_ms, targets > 0 ? targets - 1 : 0));
  }
  return (animation.delay_ms + animation.duration_ms + stagger) *
         kMicrosPerMilli;
}

}

bool Pose::Still() const {
  return opacity == 1 && translate == Point{} && scale == Point{1, 1} &&
         rotate == 0 && translate_y_px == 0;
}

Affine Pose::Over(const Rect& box) const {
  const auto at = [&box](const Point& origin) {
    return Point{box.x + (box.width * origin.x),
                 box.y + (box.height * origin.y)};
  };
  const Point scaled = at(scale_origin);
  const Affine scaling{.a = scale.x,
                       .b = 0,
                       .c = 0,
                       .d = scale.y,
                       .e = scaled.x * (1 - scale.x),
                       .f = scaled.y * (1 - scale.y)};
  const Point turned = at(rotate_origin);
  const float angle = rotate * std::numbers::pi_v<float> / 180;
  const float cosine = std::cos(angle);
  const float sine = std::sin(angle);
  const Affine rotation{
      .a = cosine,
      .b = sine,
      .c = -sine,
      .d = cosine,
      .e = turned.x - (turned.x * cosine) + (turned.y * sine),
      .f = turned.y - (turned.x * sine) - (turned.y * cosine)};
  return Affine::Translation(translate.x * box.width,
                             translate.y * box.height + translate_y_px)
      .After(rotation.After(scaling));
}

double TrackPosition(const ResolvedAnimation& animation,
                     std::int64_t stagger_ms, std::size_t index,
                     std::int64_t elapsed_us, bool backwards) {
  const std::int64_t wait_us =
      (animation.delay_ms + StaggerMs(stagger_ms, index)) * kMicrosPerMilli;
  const auto duration =
      static_cast<double>(animation.duration_ms * kMicrosPerMilli);
  const double passed =
      std::max<double>(static_cast<double>(elapsed_us - wait_us) / duration, 0);
  if (!animation.is_loop) {
    const double linear = std::min(passed, 1.0);
    return backwards ? 1 - linear : linear;
  }
  const double pass = std::floor(passed);
  const double within = passed - pass;
  const bool reversed = animation.alternate && std::fmod(pass, 2) != 0;
  return reversed ? 1 - within : within;
}

TrackValue SampleTrack(const ResolvedTrack& track, double position) {
  TrackValue value;
  const std::vector<ResolvedKeyframe>& frames = track.keyframes;
  if (frames.empty()) {
    return value;
  }
  std::size_t next = 1;
  while (next + 1 < frames.size() && frames[next].offset <= position) {
    ++next;
  }
  const ResolvedKeyframe& from =
      frames[next - 1 < frames.size() ? next - 1 : 0];
  const ResolvedKeyframe& to = frames[std::min(next, frames.size() - 1)];
  const double span = to.offset - from.offset;
  const double local =
      span > 0 ? std::clamp((position - from.offset) / span, 0.0, 1.0) : 1.0;
  const double eased = umbra::theme::EvaluateEasing(from.easing, local);
  value.numbers = {Lerp(from.numbers[0], to.numbers[0], eased),
                   Lerp(from.numbers[1], to.numbers[1], eased)};
  value.colour = Rgba{Channel(from.colour.red, to.colour.red, eased),
                      Channel(from.colour.green, to.colour.green, eased),
                      Channel(from.colour.blue, to.colour.blue, eased),
                      Channel(from.colour.alpha, to.colour.alpha, eased)};
  value.from = from.source;
  value.to = to.source;
  value.mix = eased;
  return value;
}

void ThemeAnimator::SetTheme(std::shared_ptr<const ThemeSources> theme) {
  transitions_ = {};
  loop_slot_.reset();
  loop_ = {};
  theme_ = std::move(theme);
}

bool ThemeAnimator::Animates(AnimationSlot slot) const {
  return theme_ != nullptr && theme_->slots.contains(std::string(
                                  umbra::ui::AnimationSlotName(slot)));
}

void ThemeAnimator::Update(const umbra::ui::ViewModel& view_model,
                           std::int64_t now_us) {
  if (theme_ == nullptr) {
    return;
  }
  const umbra::ui::ControlView* replay = umbra::ui::FindControl(
      view_model.controls.controls, umbra::ui::ControlId::kReplayCentre);
  if (replay == nullptr || !replay->visible) {
    replay_start_us_.reset();
  } else if (!replay_start_us_.has_value()) {
    replay_start_us_ = now_us;
  }
  const umbra::ui::AnimationSection& section = view_model.animations;
  if (section.give_way) {
    transitions_ = {};
  }
  const std::size_t items = view_model.controls.controls.size() + 2;
  for (const umbra::ui::AnimationStart& start : section.starts) {
    if (start.sequence <= seen_) {
      continue;
    }
    seen_ = start.sequence;
    transitions_.at(Index(start.slot)).reset();
    if (start.slot == AnimationSlot::kControlsShow) {
      transitions_.at(Index(AnimationSlot::kControlsHide)).reset();
    } else if (start.slot == AnimationSlot::kControlsHide) {
      transitions_.at(Index(AnimationSlot::kControlsShow)).reset();
    }
    const auto found = theme_->animations.find(
        std::string(umbra::ui::AnimationSlotName(start.slot)));
    if (start.at_end || start.reduced != theme_->reduced_motion ||
        found == theme_->animations.end()) {
      continue;
    }
    const auto& base = found->second;
    const bool tv = start.tv && !start.reduced && base.tv != nullptr;
    const ResolvedAnimation& animation = tv ? *base.tv : base;
    auto [from, to] = SourcesFor(start);
    transitions_.at(Index(start.slot)) =
        Transition{.animation = &animation,
                   .start_us = start.at_us,
                   .end_us = start.at_us + Longest(animation, items),
                   .tv = tv,
                   .backwards = start.direction ==
                                umbra::ui::AnimationDirection::kBackwards,
                   .mirrored = start.mirrored,
                   .from = std::move(from),
                   .to = std::move(to)};
  }
  for (std::optional<Transition>& transition : transitions_) {
    if (transition.has_value() && now_us >= transition->end_us) {
      transition.reset();
    }
  }
  const auto looping = std::ranges::find_if(
      section.loops, [this](const umbra::ui::AnimationLoop& loop) {
        return Animates(loop.slot);
      });
  if (looping == section.loops.end()) {
    loop_slot_.reset();
    loop_ = {};
    return;
  }
  const auto found = theme_->animations.find(
      std::string(umbra::ui::AnimationSlotName(looping->slot)));
  const bool still = looping->static_icon || found == theme_->animations.end();
  const ResolvedAnimation* animation = still ? nullptr : &found->second;
  if (animation != nullptr && looping->tv && !looping->reduced &&
      animation->tv != nullptr) {
    animation = animation->tv.get();
  }
  if (loop_slot_ != looping->slot || loop_.animation != animation) {
    loop_slot_ = looping->slot;
    loop_ = Loop{.animation = animation, .start_us = now_us, .still = still};
  }
}

std::optional<ThemeAnimator::Playback> ThemeAnimator::At(
    AnimationSlot slot, std::int64_t now_us) const {
  if (loop_slot_ == slot) {
    if (loop_.still) {
      return std::nullopt;
    }
    const std::string_view spinner = IconName(IconId::kSpinner);
    return Playback{.animation = loop_.animation,
                    .elapsed_us = now_us - loop_.start_us,
                    .backwards = false,
                    .mirrored = false,
                    .from = spinner,
                    .to = spinner};
  }
  const std::optional<Transition>& transition = transitions_.at(Index(slot));
  if (!transition.has_value() || now_us >= transition->end_us) {
    return std::nullopt;
  }
  return Playback{.animation = transition->animation,
                  .elapsed_us = now_us - transition->start_us,
                  .tv = transition->tv,
                  .backwards = transition->backwards,
                  .mirrored = transition->mirrored,
                  .from = transition->from,
                  .to = transition->to};
}

bool ThemeAnimator::Playing(AnimationSlot slot, std::int64_t now_us) const {
  return At(slot, now_us).has_value();
}

bool ThemeAnimator::Active(std::int64_t now_us) const {
  if ((loop_slot_.has_value() && !loop_.still) || !Replay(now_us).Still()) {
    return true;
  }
  return std::ranges::any_of(transitions_, [now_us](const auto& transition) {
    return transition.has_value() && now_us < transition->end_us;
  });
}

Pose ThemeAnimator::Replay(std::int64_t now_us) const {
  Pose pose;
  if (theme_ == nullptr || theme_->reduced_motion ||
      !replay_start_us_.has_value()) {
    return pose;
  }
  const std::int64_t elapsed = now_us - *replay_start_us_;
  if (elapsed >= umbra::theme::kReplayEntranceUs) {
    return pose;
  }
  const double fraction =
      static_cast<double>(std::max<std::int64_t>(elapsed, 0)) /
      umbra::theme::kReplayEntranceUs;
  const umbra::theme::ResolvedEasing easing{
      .kind = umbra::theme::EasingKind::kCurve,
      .curve = umbra::theme::kReplayEasing,
      .samples = {}};
  const double progress = umbra::theme::EvaluateEasing(easing, fraction);
  pose.opacity = static_cast<float>(progress);
  const auto scale =
      static_cast<float>(Lerp(umbra::theme::kReplayInitialScale, 1, progress));
  pose.scale = {scale, scale};
  return pose;
}

Pose ThemeAnimator::Target(AnimationSlot slot, std::string_view target,
                           std::size_t index, std::int64_t now_us,
                           float bottom_height) const {
  Pose pose;
  const std::optional<Playback> playback = At(slot, now_us);
  if (!playback.has_value()) {
    return pose;
  }
  for (const ResolvedTrack& track : playback->animation->tracks) {
    if (!Targets(track, target)) {
      continue;
    }
    const double position =
        TrackPosition(*playback->animation, track.stagger_ms, index,
                      playback->elapsed_us, playback->backwards);
    TrackValue value = Shown(SampleTrack(track, position));
    if (track.bottom_height.has_value()) {
      pose.translate_y_px += static_cast<float>(
          value.numbers[1] *
          (bottom_height * track.bottom_height->desktop_scale +
           track.bottom_height->extra_px));
      value.numbers[1] = 0;
    }
    Apply(pose, track, value, playback->mirrored);
  }
  return pose;
}

Pose ThemeAnimator::Items(std::size_t index, std::int64_t now_us) const {
  Pose pose = Target(AnimationSlot::kControlsShow, "items", index, now_us);
  Join(pose, Target(AnimationSlot::kControlsHide, "items", index, now_us));
  return pose;
}

Pose ThemeAnimator::Region(std::string_view name, std::size_t index,
                           std::int64_t now_us, float bottom_height) const {
  const std::string named = "region." + std::string(name);
  Pose pose;
  for (const AnimationSlot slot :
       {AnimationSlot::kControlsShow, AnimationSlot::kControlsHide,
        AnimationSlot::kError}) {
    Join(pose, Target(slot, "region", index, now_us));
    Join(pose, Target(slot, named, index, now_us, bottom_height));
  }
  return pose;
}

std::optional<float> ThemeAnimator::TvCaptionDrop(std::int64_t now_us) const {
  for (const AnimationSlot slot :
       {AnimationSlot::kControlsShow, AnimationSlot::kControlsHide}) {
    const auto playback = At(slot, now_us);
    if (!playback.has_value() || !playback->tv) {
      continue;
    }
    for (const auto& track : playback->animation->tracks) {
      if (track.target == kBottomAnimationTarget &&
          track.bottom_height.has_value()) {
        return static_cast<float>(
            std::clamp(Value(*playback, track).numbers[1], 0.0, 1.0));
      }
    }
  }
  return std::nullopt;
}

Pose ThemeAnimator::Knob(std::int64_t now_us) const {
  return Target(AnimationSlot::kScrub, "knob", 0, now_us);
}

Pose ThemeAnimator::Track(std::int64_t now_us) const {
  return Target(AnimationSlot::kScrub, "track", 0, now_us);
}

TrackValue ThemeAnimator::Value(const Playback& playback,
                                const ResolvedTrack& track) const {
  return Shown(SampleTrack(
      track, TrackPosition(*playback.animation, track.stagger_ms, 0,
                           playback.elapsed_us, playback.backwards)));
}

TrackValue ThemeAnimator::Shown(TrackValue value) const {
  const umbra::theme::Rgba shown = umbra::theme::ToExtendedSrgb(
      umbra::theme::Rgba{.red = value.colour.red,
                         .green = value.colour.green,
                         .blue = value.colour.blue,
                         .alpha = value.colour.alpha},
      theme_->palette);
  value.colour =
      Rgba{static_cast<float>(shown.red), static_cast<float>(shown.green),
           static_cast<float>(shown.blue), static_cast<float>(shown.alpha)};
  return value;
}

const umbra::theme::SvgIcon* ThemeAnimator::Source(
    const Playback& playback, const std::string& name) const {
  std::string_view wanted = name;
  if (name == "from") {
    wanted = playback.from;
  } else if (name == "to") {
    wanted = playback.to;
  }
  const std::string key(wanted);
  if (const auto icon = theme_->icons.find(key); icon != theme_->icons.end()) {
    return &icon->second;
  }
  if (const auto decoration = theme_->decorations.find(key);
      decoration != theme_->decorations.end()) {
    return &decoration->second;
  }
  return nullptr;
}

ShapeEdit ThemeAnimator::Edit(const Playback& playback,
                              const ResolvedTrack& track,
                              const TrackValue& value,
                              std::string_view part) const {
  ShapeEdit edit;
  edit.part = std::string(part);
  edit.property = track.property;
  edit.numbers = value.numbers;
  edit.origin = track.origin;
  edit.stop = track.stop;
  edit.colour = value.colour;
  if (playback.mirrored) {
    if (track.property == AnimationProperty::kTranslate ||
        track.property == AnimationProperty::kRotate) {
      edit.numbers[0] = -edit.numbers[0];
    }
    edit.origin[0] = 1 - edit.origin[0];
  }
  if (track.property == AnimationProperty::kPath ||
      track.property == AnimationProperty::kClip) {
    edit.from = Source(playback, std::string(value.from));
    edit.to = Source(playback, std::string(value.to));
    edit.mix = value.mix;
  }
  return edit;
}

std::vector<DecorationMotion> ThemeAnimator::Decorations(
    const Playback& playback) const {
  struct Decoration {
    std::string name;
    Pose pose;
    std::vector<ShapeEdit> edits;
  };
  std::vector<Decoration> decorations;
  for (const ResolvedTrack& track : playback.animation->tracks) {
    const std::optional<std::string_view> name =
        Named(track.target, "decoration");
    if (!name.has_value()) {
      continue;
    }
    auto found = std::ranges::find(decorations, *name, &Decoration::name);
    if (found == decorations.end()) {
      decorations.push_back(
          Decoration{.name = std::string(*name), .pose = {}, .edits = {}});
      found = std::prev(decorations.end());
    }
    const TrackValue value = Value(playback, track);
    const auto drawing = theme_->decorations.find(std::string(*name));
    const bool one_paint = Recolours(track.property) &&
                           drawing != theme_->decorations.end() &&
                           !PaintsOnly(drawing->second, track.property);
    if (ReshapesDrawing(track.property) || one_paint) {
      found->edits.push_back(Edit(playback, track, value, {}));
    } else {
      Apply(found->pose, track, value, playback.mirrored);
    }
  }
  std::vector<DecorationMotion> motions;
  for (const Decoration& decoration : decorations) {
    const auto base = theme_->decorations.find(decoration.name);
    if (base == theme_->decorations.end()) {
      continue;
    }
    for (IconLayer& layer : PoseShape(base->second, decoration.edits)) {
      Pose pose = decoration.pose;
      if (layer.colour.has_value()) {
        pose.colour = layer.colour;
      }
      motions.push_back(
          DecorationMotion{.shape = std::move(layer.shape), .pose = pose});
    }
  }
  return motions;
}

IconMotion ThemeAnimator::Icon(const Playback& playback,
                               std::string_view icon) const {
  IconMotion motion;
  std::vector<ShapeEdit> edits;
  const auto base = theme_->icons.find(std::string(icon));
  for (const ResolvedTrack& track : playback.animation->tracks) {
    const std::optional<std::string_view> part = Named(track.target, "icon");
    if (!Targets(track, "icon") && !part.has_value()) {
      continue;
    }
    const TrackValue value = Value(playback, track);
    const bool one_paint = Recolours(track.property) &&
                           base != theme_->icons.end() &&
                           !PaintsOnly(base->second, track.property);
    if (part.has_value() || ReshapesDrawing(track.property) || one_paint) {
      edits.push_back(Edit(playback, track, value, part.value_or("")));
    } else {
      Apply(motion.pose, track, value, playback.mirrored);
    }
  }
  if (!edits.empty() && base != theme_->icons.end()) {
    motion.layers = PoseShape(base->second, edits);
  }
  motion.decorations = Decorations(playback);
  return motion;
}

std::optional<IconMotion> ThemeAnimator::Control(umbra::ui::ControlId id,
                                                 IconId icon,
                                                 std::int64_t now_us) const {
  std::optional<AnimationSlot> slot = SlotOf(id);
  if (!slot.has_value() &&
      (icon == IconId::kCaptions || icon == IconId::kCaptionsOn)) {
    slot = AnimationSlot::kCaptionsToggle;
  }
  if (!slot.has_value()) {
    return std::nullopt;
  }
  const std::optional<Playback> playback = At(*slot, now_us);
  if (!playback.has_value()) {
    return std::nullopt;
  }
  return Icon(*playback, IconName(icon));
}

std::optional<IconMotion> ThemeAnimator::Spinner(std::int64_t now_us) const {
  if (!loop_slot_.has_value()) {
    return std::nullopt;
  }
  const std::optional<Playback> playback = At(*loop_slot_, now_us);
  if (!playback.has_value()) {
    return IconMotion{};
  }
  return Icon(*playback, IconName(IconId::kSpinner));
}

std::optional<IconMotion> ThemeAnimator::Error(std::int64_t now_us) const {
  const std::optional<Playback> playback = At(AnimationSlot::kError, now_us);
  if (!playback.has_value()) {
    return std::nullopt;
  }
  return Icon(*playback, IconName(IconId::kError));
}

std::optional<SeekFeedback> ThemeAnimator::Seek(std::int64_t now_us) const {
  const std::optional<Playback> playback = At(AnimationSlot::kSeek, now_us);
  if (!playback.has_value()) {
    return std::nullopt;
  }
  const IconId icon =
      playback->mirrored ? IconId::kSeekBack : IconId::kSeekForward;
  return SeekFeedback{.icon = icon,
                      .backwards = playback->mirrored,
                      .motion = Icon(*playback, IconName(icon))};
}

}
