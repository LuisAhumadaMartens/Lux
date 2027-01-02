#include "lux/desktop_ui/animation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"

namespace lux::desktop_ui {
namespace {

float Axis(float first, float second, float t) {
  const float inverse = 1 - t;
  return (3 * inverse * inverse * t * first) + (3 * inverse * t * t * second) +
         (t * t * t);
}

}

float EvaluateEasing(const CubicBezier& curve, float progress) {
  const float x = std::clamp(progress, 0.0F, 1.0F);
  if (x == 0.0F || x == 1.0F) {
    return x;
  }
  float low = 0;
  float high = 1;
  const auto x1 = static_cast<float>(curve.x1);
  const auto x2 = static_cast<float>(curve.x2);
  while (high - low > kBezierEpsilon) {
    const float middle = (low + high) / 2;
    if (Axis(x1, x2, middle) < x) {
      low = middle;
    } else {
      high = middle;
    }
  }
  const float t = (low + high) / 2;
  return Axis(static_cast<float>(curve.y1), static_cast<float>(curve.y2), t);
}

float SpinnerPhase(std::int64_t now_us, std::int64_t period_us) {
  if (period_us <= 0) {
    return 0;
  }
  const std::int64_t within = now_us % period_us;
  return static_cast<float>(within) / static_cast<float>(period_us);
}

float ChromeFade::Advance(bool visible, std::int64_t now_us,
                          const Style& style) {
  return Advance(visible, now_us, style.fade_us, style.easing);
}

float ChromeFade::Advance(bool visible, std::int64_t now_us,
                          std::int64_t duration_us, const CubicBezier& easing) {
  const float goal = visible ? 1.0F : 0.0F;
  if (!initialised_) {
    initialised_ = true;
    target_ = visible;
    value_ = goal;
    from_ = goal;
    start_us_ = now_us;
    settled_ = true;
    return value_;
  }
  if (visible != target_) {
    target_ = visible;
    from_ = value_;
    start_us_ = now_us;
  }
  float progress = 1;
  if (duration_us > 0) {
    progress = std::clamp(static_cast<float>(now_us - start_us_) /
                              static_cast<float>(duration_us),
                          0.0F, 1.0F);
  }
  settled_ = progress >= 1 || from_ == goal;
  value_ = from_ + ((goal - from_) * EvaluateEasing(easing, progress));
  if (settled_) {
    value_ = goal;
  }
  return value_;
}

ChromeTransition::ChromeTransition() : ChromeTransition(kChromeEase) {}

ChromeTransition::ChromeTransition(CubicBezier easing) : easing_(easing) {}

float ChromeTransition::Advance(float target, std::int64_t now_us,
                                std::int64_t duration_us) {
  if (!initialised_ || duration_us <= 0) {
    initialised_ = true;
    active_ = false;
    from_ = target_ = target;
    return target;
  }
  const float value = Current(target, now_us);
  if (now_us - start_us_ >= duration_us_) {
    active_ = false;
  }
  if (target != target_) {
    from_ = value;
    target_ = target;
    start_us_ = now_us;
    duration_us_ = duration_us;
    active_ = from_ != target_;
  }
  return value;
}

float ChromeTransition::Current(float initial, std::int64_t now_us) const {
  if (!initialised_) {
    return initial;
  }
  if (!active_ || now_us - start_us_ >= duration_us_) {
    return target_;
  }
  const float fraction =
      static_cast<float>(now_us - start_us_) / static_cast<float>(duration_us_);
  return std::lerp(from_, target_, EvaluateEasing(easing_, fraction));
}

}
