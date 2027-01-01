#ifndef UMBRA_THEME_ANIMATION_SPEC_H_
#define UMBRA_THEME_ANIMATION_SPEC_H_

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"

namespace umbra::theme {

struct EasingSpec {
  enum class Kind { kLinear, kToken, kCurve, kSpring };

  Kind kind = Kind::kLinear;
  std::string token;
  std::array<double, 4> curve = {0, 0, 1, 1};
  double stiffness = 0;
  double damping = 0;
  double mass = 1;
};

struct KeyframeSpec {
  double at = 0;
  std::array<double, 2> numbers = {0, 0};
  std::string text;
  EasingSpec easing;
};

struct TrackSpec {
  std::string pointer;
  std::string target;
  AnimationProperty property = AnimationProperty::kOpacity;
  std::array<double, 2> origin = {0.5, 0.5};
  int64_t stop = 0;
  int64_t stagger_ms = 0;
  std::vector<KeyframeSpec> keyframes;
  std::optional<BottomTranslationHeight> bottom_height;
};

struct AnimationSpec {
  std::string pointer;
  bool is_loop = false;
  bool alternate = false;
  int64_t duration_ms = 0;
  int64_t delay_ms = 0;
  std::vector<TrackSpec> tracks;
};

struct SlotAnimation {
  AnimationSpec main;
  std::optional<AnimationSpec> reduced;
  std::optional<AnimationSpec> tv;
};

using AnimationSet = std::map<std::string, SlotAnimation>;

[[nodiscard]] AnimationSet ReadAnimations(
    ManifestContext& context, const base::JsonValue::Object& manifest);

void CheckAnimationAssets(ManifestContext& context,
                          const base::JsonValue::Object& manifest,
                          const AnimationSet& animations);

}

#endif
