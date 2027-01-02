#ifndef LUX_DESKTOP_UI_ANIMATION_H_
#define LUX_DESKTOP_UI_ANIMATION_H_

#include <cstdint>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/style.h"

namespace lux::desktop_ui {

[[nodiscard]] float EvaluateEasing(const CubicBezier& curve, float progress);
[[nodiscard]] float SpinnerPhase(std::int64_t now_us, std::int64_t period_us);

class ChromeFade {
 public:
  [[nodiscard]] float Advance(bool visible, std::int64_t now_us,
                              const Style& style);
  [[nodiscard]] float Advance(bool visible, std::int64_t now_us,
                              std::int64_t duration_us,
                              const CubicBezier& easing);
  [[nodiscard]] bool Settled() const { return settled_; }
  void Snap(bool visible) {
    initialised_ = true;
    target_ = visible;
    value_ = visible ? 1.0F : 0.0F;
    from_ = value_;
    settled_ = true;
  }

 private:
  bool initialised_ = false;
  bool target_ = false;
  bool settled_ = true;
  float from_ = 0;
  float value_ = 0;
  std::int64_t start_us_ = 0;
};

class ChromeTransition {
 public:
  ChromeTransition();
  explicit ChromeTransition(CubicBezier easing);
  [[nodiscard]] float Advance(float target, std::int64_t now_us,
                              std::int64_t duration_us);
  [[nodiscard]] float Current(float initial, std::int64_t now_us) const;
  [[nodiscard]] bool Active() const { return active_; }

 private:
  std::int64_t start_us_ = 0;
  std::int64_t duration_us_ = 0;
  float from_ = 0;
  float target_ = 0;
  CubicBezier easing_;
  bool initialised_ = false;
  bool active_ = false;
};

}

#endif
