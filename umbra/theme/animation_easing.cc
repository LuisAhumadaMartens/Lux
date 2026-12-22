#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "umbra/theme/animation.h"

namespace umbra::theme {
namespace {

struct PropertyEntry {
  std::string_view name;
  AnimationProperty property;
};

constexpr std::array<PropertyEntry, 12> kProperties = {{
    {.name = "opacity", .property = AnimationProperty::kOpacity},
    {.name = "translate", .property = AnimationProperty::kTranslate},
    {.name = "scale", .property = AnimationProperty::kScale},
    {.name = "rotate", .property = AnimationProperty::kRotate},
    {.name = "path", .property = AnimationProperty::kPath},
    {.name = "trim", .property = AnimationProperty::kTrim},
    {.name = "dash_offset", .property = AnimationProperty::kDashOffset},
    {.name = "clip", .property = AnimationProperty::kClip},
    {.name = "fill", .property = AnimationProperty::kFill},
    {.name = "stroke", .property = AnimationProperty::kStroke},
    {.name = "stop_color", .property = AnimationProperty::kStopColor},
    {.name = "stop_offset", .property = AnimationProperty::kStopOffset},
}};

constexpr int kBisectionSteps = 48;
constexpr double kSettledDecades = 7.0;
constexpr double kSampleQuantum = 1000000.0;

double CubicAt(double first, double second, double parameter) {
  const double inverse = 1 - parameter;
  return (3 * inverse * inverse * parameter * first) +
         (3 * inverse * parameter * parameter * second) +
         (parameter * parameter * parameter);
}

double Quantise(double value) {
  return (std::nearbyint(value * kSampleQuantum) / kSampleQuantum) + 0.0;
}

double SpringStep(double stiffness, double damping, double mass, double time) {
  const double natural = std::sqrt(stiffness / mass);
  const double ratio = damping / (2 * std::sqrt(stiffness * mass));
  if (ratio < 1) {
    const double damped = natural * std::sqrt(1 - (ratio * ratio));
    const double decay = std::exp(-ratio * natural * time);
    return 1 - (decay * (std::cos(damped * time) + ((ratio * natural / damped) *
                                                    std::sin(damped * time))));
  }
  if (ratio == 1) {
    return 1 - (std::exp(-natural * time) * (1 + (natural * time)));
  }
  const double root = std::sqrt((ratio * ratio) - 1);
  const double slow = natural * (ratio - root);
  const double fast = natural * (ratio + root);
  return 1 -
         (((fast * std::exp(-slow * time)) - (slow * std::exp(-fast * time))) /
          (fast - slow));
}

double DecayRate(double stiffness, double damping, double mass) {
  const double natural = std::sqrt(stiffness / mass);
  const double ratio = damping / (2 * std::sqrt(stiffness * mass));
  if (ratio < 1) {
    return ratio * natural;
  }
  if (ratio == 1) {
    return natural;
  }
  return natural * (ratio - std::sqrt((ratio * ratio) - 1));
}

}

std::string_view PropertyName(AnimationProperty property) {
  const auto* const found =
      std::ranges::find(kProperties, property, &PropertyEntry::property);
  return found == kProperties.end() ? std::string_view() : found->name;
}

std::optional<AnimationProperty> PropertyNamed(std::string_view name) {
  const auto* const found =
      std::ranges::find(kProperties, name, &PropertyEntry::name);
  if (found == kProperties.end()) {
    return std::nullopt;
  }
  return found->property;
}

bool IsColourProperty(AnimationProperty property) {
  return property == AnimationProperty::kFill ||
         property == AnimationProperty::kStroke ||
         property == AnimationProperty::kStopColor;
}

double EvaluateBezier(const std::array<double, 4>& curve, double progress) {
  if (progress <= 0) {
    return 0;
  }
  if (progress >= 1) {
    return 1;
  }
  double low = 0;
  double high = 1;
  for (int step = 0; step < kBisectionSteps; ++step) {
    const double middle = (low + high) / 2;
    if (CubicAt(curve[0], curve[2], middle) < progress) {
      low = middle;
    } else {
      high = middle;
    }
  }
  return CubicAt(curve[1], curve[3], (low + high) / 2);
}

std::vector<double> SampleSpring(double stiffness, double damping,
                                 double mass) {
  const double settle = kSettledDecades / DecayRate(stiffness, damping, mass);
  std::vector<double> samples;
  samples.reserve(kMaxSpringSamples);
  for (size_t index = 0; index + 1 < kMaxSpringSamples; ++index) {
    const double time = settle * static_cast<double>(index) /
                        static_cast<double>(kMaxSpringSamples - 1);
    samples.push_back(Quantise(SpringStep(stiffness, damping, mass, time)));
  }
  samples.push_back(1);
  return samples;
}

double EvaluateEasing(const ResolvedEasing& easing, double progress) {
  switch (easing.kind) {
    case EasingKind::kLinear:
      return progress;
    case EasingKind::kCurve:
      return EvaluateBezier(easing.curve, progress);
    case EasingKind::kSamples:
      break;
  }
  if (easing.samples.empty()) {
    return progress;
  }
  const double position = std::clamp(progress, 0.0, 1.0) *
                          static_cast<double>(easing.samples.size() - 1);
  const auto index = static_cast<size_t>(position);
  if (index + 1 >= easing.samples.size()) {
    return easing.samples.back();
  }
  const double fraction = position - static_cast<double>(index);
  return easing.samples[index] +
         ((easing.samples[index + 1] - easing.samples[index]) * fraction);
}

}
