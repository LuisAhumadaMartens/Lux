#ifndef UMBRA_THEME_ANIMATION_H_
#define UMBRA_THEME_ANIMATION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"

namespace umbra::theme {

inline constexpr size_t kMaxSpringSamples = 64;
inline constexpr int64_t kMaxTotalStaggerMs = 400;
inline constexpr size_t kMaxMorphSegments = 256;
inline constexpr double kColourTolerance = 0.02;
inline constexpr int64_t kMaxFlashesPerSecond = 3;

enum class AnimationProperty {
  kOpacity,
  kTranslate,
  kScale,
  kRotate,
  kPath,
  kTrim,
  kDashOffset,
  kClip,
  kFill,
  kStroke,
  kStopColor,
  kStopOffset
};

[[nodiscard]] std::string_view PropertyName(AnimationProperty property);

[[nodiscard]] std::optional<AnimationProperty> PropertyNamed(
    std::string_view name);

[[nodiscard]] bool IsColourProperty(AnimationProperty property);

enum class EasingKind { kLinear, kCurve, kSamples };

struct ResolvedEasing {
  EasingKind kind = EasingKind::kLinear;
  std::array<double, 4> curve = {0, 0, 1, 1};
  std::vector<double> samples;
};

struct ResolvedKeyframe {
  double offset = 0;
  std::array<double, 2> numbers = {0, 0};
  std::string source;
  Rgba colour;
  ResolvedEasing easing;
};

struct BottomTranslationHeight {
  double desktop_scale = 1;
  double extra_px = 0;
};

struct ResolvedTrack {
  std::string target;
  AnimationProperty property = AnimationProperty::kOpacity;
  std::array<double, 2> origin = {0.5, 0.5};
  int64_t stop = 0;
  int64_t stagger_ms = 0;
  std::vector<ResolvedKeyframe> keyframes;
  std::optional<BottomTranslationHeight> bottom_height = std::nullopt;
};

struct ResolvedAnimation {
  std::string slot;
  bool is_loop = false;
  bool alternate = false;
  int64_t duration_ms = 0;
  int64_t delay_ms = 0;
  std::vector<ResolvedTrack> tracks;
  std::shared_ptr<const ResolvedAnimation> tv = nullptr;
};

[[nodiscard]] double EvaluateBezier(const std::array<double, 4>& curve,
                                    double progress);

[[nodiscard]] std::vector<double> SampleSpring(double stiffness, double damping,
                                               double mass);

[[nodiscard]] double EvaluateEasing(const ResolvedEasing& easing,
                                    double progress);

}

#endif
