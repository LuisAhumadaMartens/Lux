#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "animation_spec.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/contract.h"

namespace umbra::theme {
namespace {

constexpr double kBezierMinimumY = -1;
constexpr double kBezierMaximumY = 2;
constexpr double kSpringStiffnessMaximum = 1000;
constexpr double kSpringDampingMaximum = 100;
constexpr double kSpringMassMinimum = 0.1;
constexpr double kSpringMassMaximum = 10;
constexpr int64_t kMaxStopIndex = 7;

struct Range {
  double minimum;
  double maximum;
};

bool Within(double value, Range range) {
  return value >= range.minimum && value <= range.maximum;
}

class AnimationReader {
 public:
  explicit AnimationReader(ManifestContext& context)
      : context_(&context), contract_(context.contract) {}

  AnimationSet Read(const base::JsonValue::Object& manifest) {
    AnimationSet set;
    const base::JsonValue* value = Member(manifest, "animations");
    if (value == nullptr) {
      return set;
    }
    const base::JsonValue::Object* slots = AsObject(value);
    if (slots == nullptr) {
      Error("theme.manifest.type", "/animations",
            "animations must be an object");
      return set;
    }
    if (const auto* requires_contract =
            AsObject(Member(manifest, "requires"))) {
      required_contract_ =
          AsInteger(Member(*requires_contract, "contract")).value_or(1);
    }
    for (const base::JsonMember& slot : *slots) {
      const std::string pointer = Child("/animations", slot.key);
      const auto known = contract_->animation_slots.find(slot.key);
      if (known == contract_->animation_slots.end()) {
        Error("theme.animation.slot", pointer,
              absl::StrCat("the contract has no animation slot ", slot.key));
        continue;
      }
      if (std::optional<SlotAnimation> parsed =
              ReadSlot(pointer, slot.value, known->second)) {
        set.emplace(slot.key, std::move(*parsed));
      }
    }
    return set;
  }

 private:
  void Error(std::string rule, const std::string& pointer,
             std::string message) {
    context_->Error(std::move(rule), pointer, std::move(message));
  }

  bool OnlyMembers(const std::string& pointer,
                   const base::JsonValue::Object& object,
                   std::initializer_list<std::string_view> allowed) {
    bool clean = true;
    for (const base::JsonMember& member : object) {
      if (std::ranges::find(allowed, member.key) == allowed.end()) {
        clean = false;
        Error(
            "theme.animation.member", Child(pointer, member.key),
            absl::StrCat(member.key, " is not a member of an animation here"));
      }
    }
    return clean;
  }

  std::optional<int64_t> Integer(const std::string& pointer,
                                 const base::JsonValue::Object& object,
                                 std::string_view key, int64_t minimum,
                                 int64_t maximum) {
    const base::JsonValue* value = Member(object, key);
    const std::optional<int64_t> number = AsInteger(value);
    if (!number.has_value() || *number < minimum || *number > maximum) {
      Error("theme.animation.timing", Child(pointer, key),
            absl::StrCat(key, " is a whole number from ", minimum, " to ",
                         maximum));
      return std::nullopt;
    }
    return number;
  }

  std::optional<SlotAnimation> ReadSlot(const std::string& pointer,
                                        const base::JsonValue& value,
                                        const AnimationSlot& slot) {
    const base::JsonValue::Object* object = AsObject(&value);
    if (object == nullptr) {
      Error("theme.animation.type", pointer,
            "an animation is an object with tracks");
      return std::nullopt;
    }
    SlotAnimation result;
    const std::optional<AnimationSpec> main =
        ReadAnimation(pointer, *object, slot.is_loop, false, true);
    if (!main.has_value()) {
      return std::nullopt;
    }
    result.main = *main;
    if (const base::JsonValue* reduced = Member(*object, "reduced")) {
      const std::string reduced_pointer = Child(pointer, "reduced");
      if (!slot.allows_reduced) {
        Error("theme.animation.reduced", reduced_pointer,
              "this slot plays no animation with reduced motion");
        return std::nullopt;
      }
      const base::JsonValue::Object* body = AsObject(reduced);
      if (body == nullptr) {
        Error("theme.animation.type", reduced_pointer,
              "a reduced variant is an object with tracks");
        return std::nullopt;
      }
      result.reduced =
          ReadAnimation(reduced_pointer, *body, slot.is_loop, true);
      if (!result.reduced.has_value()) {
        return std::nullopt;
      }
    }
    if (const base::JsonValue* tv = Member(*object, "tv")) {
      const std::string tv_pointer = Child(pointer, "tv");
      if (!slot.allows_tv ||
          required_contract_ < contract_->tv_animation_contract) {
        Error("theme.animation.tv", tv_pointer,
              "this slot needs television variants enabled by the declared "
              "contract");
        return std::nullopt;
      }
      const base::JsonValue::Object* body = AsObject(tv);
      if (body == nullptr) {
        Error("theme.animation.type", tv_pointer,
              "a television variant is an object with tracks");
        return std::nullopt;
      }
      result.tv = ReadAnimation(tv_pointer, *body, slot.is_loop, false);
      if (!result.tv.has_value()) {
        return std::nullopt;
      }
    }
    return result;
  }

  std::optional<AnimationSpec> ReadAnimation(
      const std::string& pointer, const base::JsonValue::Object& object,
      bool is_loop, bool reduced, bool base = false) {
    AnimationSpec spec;
    spec.pointer = pointer;
    spec.is_loop = is_loop;
    bool valid = CheckMembers(pointer, object, is_loop, reduced, base);
    valid = ReadTiming(pointer, object, reduced, spec) && valid;
    valid = ReadTracks(pointer, object, reduced, spec) && valid;
    if (!valid) {
      return std::nullopt;
    }
    return spec;
  }

  bool CheckMembers(const std::string& pointer,
                    const base::JsonValue::Object& object, bool is_loop,
                    bool reduced, bool base) {
    if (base) {
      return is_loop
                 ? OnlyMembers(
                       pointer, object,
                       {"duration_ms", "direction", "tracks", "reduced", "tv"})
                 : OnlyMembers(
                       pointer, object,
                       {"duration_ms", "delay_ms", "tracks", "reduced", "tv"});
    }
    if (is_loop) {
      return OnlyMembers(pointer, object,
                         {"duration_ms", "direction", "tracks"});
    }
    return reduced ? OnlyMembers(pointer, object, {"duration_ms", "tracks"})
                   : OnlyMembers(pointer, object,
                                 {"duration_ms", "delay_ms", "tracks"});
  }

  bool ReadTiming(const std::string& pointer,
                  const base::JsonValue::Object& object, bool reduced,
                  AnimationSpec& spec) {
    int64_t minimum = 1;
    int64_t maximum = contract_->max_transition_ms;
    if (spec.is_loop) {
      minimum =
          reduced ? contract_->reduced_loop_min_ms : contract_->loop_min_ms;
      maximum = contract_->loop_max_ms;
    } else if (reduced) {
      maximum = contract_->reduced_transition_ms;
    }
    const std::optional<int64_t> duration =
        Integer(pointer, object, "duration_ms", minimum, maximum);
    bool valid = duration.has_value();
    spec.duration_ms = duration.value_or(0);
    if (!spec.is_loop && !reduced && Member(object, "delay_ms") != nullptr) {
      const std::optional<int64_t> delay =
          Integer(pointer, object, "delay_ms", 0, contract_->max_delay_ms);
      valid = delay.has_value() && valid;
      spec.delay_ms = delay.value_or(0);
    }
    if (valid && !spec.is_loop &&
        spec.delay_ms + spec.duration_ms > contract_->max_transition_ms) {
      Error(
          "theme.animation.timing", pointer,
          absl::StrCat("the delay and duration of a transition total at most ",
                       contract_->max_transition_ms, " ms"));
      valid = false;
    }
    if (spec.is_loop) {
      valid = ReadDirection(pointer, object, spec) && valid;
    }
    return valid;
  }

  bool ReadDirection(const std::string& pointer,
                     const base::JsonValue::Object& object,
                     AnimationSpec& spec) {
    const base::JsonValue* direction = Member(object, "direction");
    if (direction == nullptr) {
      return true;
    }
    const std::string* text = AsString(direction);
    if (text == nullptr || (*text != "normal" && *text != "alternate")) {
      Error("theme.animation.timing", Child(pointer, "direction"),
            "a loop runs normal or alternate");
      return false;
    }
    spec.alternate = *text == "alternate";
    return true;
  }

  bool ReadTracks(const std::string& pointer,
                  const base::JsonValue::Object& object, bool reduced,
                  AnimationSpec& spec) {
    const std::string tracks_pointer = Child(pointer, "tracks");
    const base::JsonValue::Array* tracks = AsArray(Member(object, "tracks"));
    if (tracks == nullptr || tracks->empty() ||
        std::cmp_greater(tracks->size(), contract_->max_tracks)) {
      Error("theme.animation.track", tracks_pointer,
            absl::StrCat("an animation has one to ", contract_->max_tracks,
                         " tracks"));
      return false;
    }
    bool valid = true;
    for (size_t index = 0; index < tracks->size(); ++index) {
      std::optional<TrackSpec> track =
          ReadTrack(Child(tracks_pointer, index), (*tracks)[index], reduced);
      if (track.has_value()) {
        spec.tracks.push_back(std::move(*track));
      } else {
        valid = false;
      }
    }
    return valid;
  }

  std::optional<TrackSpec> ReadTrack(const std::string& pointer,
                                     const base::JsonValue& value,
                                     bool reduced) {
    const base::JsonValue::Object* object = AsObject(&value);
    if (object == nullptr) {
      Error("theme.animation.track", pointer, "a track is an object");
      return std::nullopt;
    }
    TrackSpec track;
    track.pointer = pointer;
    bool valid = OnlyMembers(pointer, *object,
                             {"target", "property", "keyframes", "origin",
                              "stop", "stagger_ms", "bottom_height"});
    valid = ReadTarget(pointer, *object, track) && valid;
    const bool has_property = ReadProperty(pointer, *object, reduced, track);
    valid = has_property && valid;
    valid = ReadTrackOptions(pointer, *object, track, has_property) && valid;
    if (const auto* height = Member(*object, "bottom_height")) {
      valid =
          ReadBottomHeight(Child(pointer, "bottom_height"), *height, track) &&
          valid;
    }
    if (has_property) {
      valid = ReadKeyframes(pointer, *object, track) && valid;
    }
    if (!valid) {
      return std::nullopt;
    }
    return track;
  }

  bool ReadTarget(const std::string& pointer,
                  const base::JsonValue::Object& object, TrackSpec& track) {
    const std::string* target = AsString(Member(object, "target"));
    if (target == nullptr || target->empty() || target->size() > 96) {
      Error("theme.animation.target", Child(pointer, "target"),
            "a track names the target it animates");
      return false;
    }
    size_t segments = 1;
    size_t start = 0;
    while (true) {
      const size_t dot = target->find('.', start);
      const std::string_view part = std::string_view(*target).substr(
          start, dot == std::string::npos ? std::string::npos : dot - start);
      if (!IsThemeName(part)) {
        Error("theme.animation.target", Child(pointer, "target"),
              "a target is lower-case names joined by dots");
        return false;
      }
      if (dot == std::string::npos) {
        break;
      }
      ++segments;
      start = dot + 1;
    }
    if (segments > 3) {
      Error("theme.animation.target", Child(pointer, "target"),
            "a target has at most three parts");
      return false;
    }
    track.target = *target;
    return true;
  }

  bool ReadProperty(const std::string& pointer,
                    const base::JsonValue::Object& object, bool reduced,
                    TrackSpec& track) {
    const std::string* name = AsString(Member(object, "property"));
    const std::set<std::string>& allowed =
        reduced ? contract_->reduced_animation_properties
                : contract_->animation_properties;
    const std::optional<AnimationProperty> property =
        name == nullptr ? std::nullopt : PropertyNamed(*name);
    if (name == nullptr || !property.has_value() ||
        !contract_->animation_properties.contains(*name)) {
      Error("theme.animation.property", Child(pointer, "property"),
            "a track animates opacity, translate, scale, rotate, path, trim, "
            "dash_offset, clip, fill, stroke, stop_color or stop_offset");
      return false;
    }
    if (!allowed.contains(*name)) {
      Error("theme.animation.reduced", Child(pointer, "property"),
            "a reduced variant animates only opacity and colour");
      return false;
    }
    track.property = *property;
    return true;
  }

  bool ReadTrackOptions(const std::string& pointer,
                        const base::JsonValue::Object& object, TrackSpec& track,
                        bool has_property) {
    bool valid = true;
    const bool is_stop = track.property == AnimationProperty::kStopColor ||
                         track.property == AnimationProperty::kStopOffset;
    if (has_property && is_stop) {
      const std::optional<int64_t> stop = AsInteger(Member(object, "stop"));
      if (!stop.has_value() || *stop < 0 || *stop > kMaxStopIndex) {
        Error("theme.animation.stop", Child(pointer, "stop"),
              "a gradient stop track names the stop, from 0 to 7");
        valid = false;
      } else {
        track.stop = *stop;
      }
    } else if (Member(object, "stop") != nullptr) {
      Error("theme.animation.stop", Child(pointer, "stop"),
            "only a gradient stop track names a stop");
      valid = false;
    }
    if (const base::JsonValue* stagger = Member(object, "stagger_ms")) {
      const std::optional<int64_t> amount = AsInteger(stagger);
      if (!amount.has_value() || *amount < 0 ||
          *amount > contract_->max_stagger_ms) {
        Error("theme.animation.stagger", Child(pointer, "stagger_ms"),
              absl::StrCat("a stagger is from 0 to ", contract_->max_stagger_ms,
                           " ms"));
        valid = false;
      } else {
        track.stagger_ms = *amount;
      }
    }
    if (const base::JsonValue* origin = Member(object, "origin")) {
      std::array<double, 2> pair = {0, 0};
      if (!ReadPair(*origin, Range{.minimum = 0, .maximum = 1}, pair)) {
        Error("theme.animation.origin", Child(pointer, "origin"),
              "an origin is two fractions from 0 to 1");
        valid = false;
      } else {
        track.origin = pair;
      }
    }
    return valid;
  }

  bool ReadBottomHeight(const std::string& pointer,
                        const base::JsonValue& value, TrackSpec& track) {
    const auto* object = AsObject(&value);
    if (required_contract_ < contract_->tv_animation_contract ||
        object == nullptr || track.property != AnimationProperty::kTranslate ||
        (track.target != "region.bottom" && track.target != "region.edge")) {
      Error("theme.animation.bottom_height", pointer,
            "a bottom height needs contract 3 and a bottom or edge translate "
            "track");
      return false;
    }
    const auto scale = AsNumber(Member(*object, "desktop_scale"));
    const auto extra = AsNumber(Member(*object, "extra_px"));
    if (!OnlyMembers(pointer, *object, {"desktop_scale", "extra_px"}) ||
        (Member(*object, "desktop_scale") != nullptr &&
         (!scale || *scale < 0.01 || *scale > 4)) ||
        (Member(*object, "extra_px") != nullptr &&
         (!extra || *extra < 0 || *extra > 1000))) {
      Error("theme.animation.bottom_height", pointer,
            "the desktop scale is from 0.01 to 4, and the extra height is from "
            "0 to 1000 pixels");
      return false;
    }
    track.bottom_height = BottomTranslationHeight{
        .desktop_scale = scale.value_or(1), .extra_px = extra.value_or(0)};
    return true;
  }

  static bool ReadPair(const base::JsonValue& value, Range range,
                       std::array<double, 2>& pair) {
    const base::JsonValue::Array* array = AsArray(&value);
    if (array == nullptr || array->size() != 2) {
      return false;
    }
    for (size_t index = 0; index < 2; ++index) {
      const std::optional<double> number = AsNumber(&(*array)[index]);
      if (!number.has_value() || !Within(*number, range)) {
        return false;
      }
      pair.at(index) = *number;
    }
    return true;
  }

  bool ReadKeyframes(const std::string& pointer,
                     const base::JsonValue::Object& object, TrackSpec& track) {
    const std::string keyframes_pointer = Child(pointer, "keyframes");
    const base::JsonValue::Array* keyframes =
        AsArray(Member(object, "keyframes"));
    if (keyframes == nullptr || keyframes->size() < 2 ||
        std::cmp_greater(keyframes->size(), contract_->max_keyframes)) {
      Error("theme.animation.keyframe", keyframes_pointer,
            absl::StrCat("a track has two to ", contract_->max_keyframes,
                         " keyframes"));
      return false;
    }
    bool valid = true;
    for (size_t index = 0; index < keyframes->size(); ++index) {
      KeyframeSpec keyframe;
      if (ReadKeyframe(Child(keyframes_pointer, index), (*keyframes)[index],
                       track.property, keyframe)) {
        track.keyframes.push_back(std::move(keyframe));
      } else {
        valid = false;
      }
    }
    if (!valid) {
      return false;
    }
    return CheckOffsets(keyframes_pointer, track);
  }

  bool CheckOffsets(const std::string& pointer, const TrackSpec& track) {
    bool valid =
        track.keyframes.front().at == 0 && track.keyframes.back().at == 1;
    for (size_t index = 1; index < track.keyframes.size(); ++index) {
      valid =
          valid && track.keyframes[index].at > track.keyframes[index - 1].at;
    }
    if (!valid) {
      Error("theme.animation.keyframe", pointer,
            "keyframe offsets rise from 0 to 1");
    }
    return valid;
  }

  bool ReadKeyframe(const std::string& pointer, const base::JsonValue& value,
                    AnimationProperty property, KeyframeSpec& keyframe) {
    const base::JsonValue::Object* object = AsObject(&value);
    if (object == nullptr) {
      Error("theme.animation.keyframe", pointer, "a keyframe is an object");
      return false;
    }
    bool valid = OnlyMembers(pointer, *object, {"at", "value", "easing"});
    const std::optional<double> at = AsNumber(Member(*object, "at"));
    if (!at.has_value() || !Within(*at, Range{.minimum = 0, .maximum = 1})) {
      Error("theme.animation.keyframe", Child(pointer, "at"),
            "a keyframe offset is from 0 to 1");
      valid = false;
    } else {
      keyframe.at = *at;
    }
    valid = ReadValue(Child(pointer, "value"), Member(*object, "value"),
                      property, keyframe) &&
            valid;
    if (const base::JsonValue* easing = Member(*object, "easing")) {
      valid = ReadEasing(Child(pointer, "easing"), *easing, keyframe.easing) &&
              valid;
    }
    return valid;
  }

  bool ReadValue(const std::string& pointer, const base::JsonValue* value,
                 AnimationProperty property, KeyframeSpec& keyframe) {
    bool valid = false;
    switch (property) {
      case AnimationProperty::kOpacity:
      case AnimationProperty::kStopOffset:
        valid = ReadNumber(value, Range{.minimum = 0, .maximum = 1}, keyframe);
        break;
      case AnimationProperty::kRotate:
        valid = ReadNumber(value, Range{.minimum = -1080, .maximum = 1080},
                           keyframe);
        break;
      case AnimationProperty::kDashOffset:
        valid = ReadNumber(value, Range{.minimum = -1000, .maximum = 1000},
                           keyframe);
        break;
      case AnimationProperty::kTranslate:
        valid = value != nullptr &&
                ReadPair(*value, Range{.minimum = -2, .maximum = 2},
                         keyframe.numbers);
        break;
      case AnimationProperty::kScale:
        valid = value != nullptr &&
                ReadPair(*value, Range{.minimum = 0, .maximum = 4},
                         keyframe.numbers);
        break;
      case AnimationProperty::kTrim:
        valid = value != nullptr &&
                ReadPair(*value, Range{.minimum = 0, .maximum = 1},
                         keyframe.numbers);
        break;
      case AnimationProperty::kPath:
      case AnimationProperty::kClip: {
        const std::string* text = AsString(value);
        valid = text != nullptr && IsThemeName(*text);
        if (valid) {
          keyframe.text = *text;
        }
        break;
      }
      case AnimationProperty::kFill:
      case AnimationProperty::kStroke:
      case AnimationProperty::kStopColor: {
        const std::string* text = AsString(value);
        valid = text != nullptr && IsTokenReference(*text);
        if (valid) {
          keyframe.text = text->substr(1, text->size() - 2);
        }
        break;
      }
    }
    if (!valid) {
      Error("theme.animation.value", pointer,
            absl::StrCat("the value of a ", PropertyName(property),
                         " keyframe is out of its type or bounds"));
    }
    return valid;
  }

  static bool ReadNumber(const base::JsonValue* value, Range range,
                         KeyframeSpec& keyframe) {
    const std::optional<double> number = AsNumber(value);
    if (!number.has_value() || !Within(*number, range)) {
      return false;
    }
    keyframe.numbers[0] = *number;
    return true;
  }

  bool ReadEasing(const std::string& pointer, const base::JsonValue& value,
                  EasingSpec& easing) {
    if (const std::string* text = AsString(&value)) {
      if (*text == "linear") {
        easing.kind = EasingSpec::Kind::kLinear;
        return true;
      }
      if (IsTokenReference(*text)) {
        easing.kind = EasingSpec::Kind::kToken;
        easing.token = text->substr(1, text->size() - 2);
        return true;
      }
    } else if (const base::JsonValue::Array* array = AsArray(&value)) {
      if (ReadCurve(*array, easing)) {
        return true;
      }
    } else if (const base::JsonValue::Object* object = AsObject(&value)) {
      if (ReadSpring(*object, easing)) {
        return true;
      }
    }
    Error("theme.animation.easing", pointer,
          "an easing is linear, a motion token, four Bézier numbers or a "
          "spring within its bounds");
    return false;
  }

  static bool ReadCurve(const base::JsonValue::Array& array,
                        EasingSpec& easing) {
    if (array.size() != 4) {
      return false;
    }
    std::array<double, 4> curve = {0, 0, 0, 0};
    for (size_t index = 0; index < 4; ++index) {
      const std::optional<double> number = AsNumber(&array[index]);
      const Range range = index % 2 == 0 ? Range{.minimum = 0, .maximum = 1}
                                         : Range{.minimum = kBezierMinimumY,
                                                 .maximum = kBezierMaximumY};
      if (!number.has_value() || !Within(*number, range)) {
        return false;
      }
      curve.at(index) = *number;
    }
    easing.kind = EasingSpec::Kind::kCurve;
    easing.curve = curve;
    return true;
  }

  static bool ReadSpring(const base::JsonValue::Object& object,
                         EasingSpec& easing) {
    if (object.size() != 1 || object.front().key != "spring") {
      return false;
    }
    const base::JsonValue::Object* spring = AsObject(&object.front().value);
    if (spring == nullptr) {
      return false;
    }
    for (const base::JsonMember& member : *spring) {
      if (member.key != "stiffness" && member.key != "damping" &&
          member.key != "mass") {
        return false;
      }
    }
    const std::optional<double> stiffness =
        AsNumber(Member(*spring, "stiffness"));
    const std::optional<double> damping = AsNumber(Member(*spring, "damping"));
    if (!stiffness.has_value() || !damping.has_value() ||
        !Within(*stiffness,
                Range{.minimum = 1, .maximum = kSpringStiffnessMaximum}) ||
        !Within(*damping,
                Range{.minimum = 1, .maximum = kSpringDampingMaximum})) {
      return false;
    }
    double mass = 1;
    if (const base::JsonValue* declared = Member(*spring, "mass")) {
      const std::optional<double> number = AsNumber(declared);
      if (!number.has_value() ||
          !Within(*number, Range{.minimum = kSpringMassMinimum,
                                 .maximum = kSpringMassMaximum})) {
        return false;
      }
      mass = *number;
    }
    easing.kind = EasingSpec::Kind::kSpring;
    easing.stiffness = *stiffness;
    easing.damping = *damping;
    easing.mass = mass;
    return true;
  }

  ManifestContext* context_;
  const Contract* contract_;
  int64_t required_contract_ = 1;
};

}

AnimationSet ReadAnimations(ManifestContext& context,
                            const base::JsonValue::Object& manifest) {
  return AnimationReader(context).Read(manifest);
}

}
