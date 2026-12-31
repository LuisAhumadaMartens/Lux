#include "lux/desktop_ui/line_pointing.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace lux::desktop_ui {
namespace {

constexpr double kScaleChange = 0.1;

double Residual(std::int64_t since_us) {
  if (since_us >= kLineGlideUs) {
    return 0;
  }
  const double left =
      1 - (static_cast<double>(std::max<std::int64_t>(since_us, 0)) /
           static_cast<double>(kLineGlideUs));
  return left * left * left;
}

}

double LineMotion::GlideOffset(std::int64_t now_us) const {
  return glide_offset_ * Residual(now_us - glide_at_us_);
}

double LineMotion::SoftOffset(std::int64_t now_us) const {
  return soft_offset_ * Residual(now_us - soft_at_us_);
}

LineDrawing LineMotion::Update(const LineSample& sample, std::int64_t now_us) {
  const bool other_line =
      std::abs(sample.fraction_per_unit - fraction_per_unit_) >
      fraction_per_unit_ * kScaleChange;
  if (!seen_ || other_line || sample.still) {
    glide_offset_ = 0;
    soft_offset_ = 0;
  } else {
    const auto since = static_cast<double>(now_us - seen_at_us_);
    const double expected = value_ + (rate_per_us_ * since);
    const bool landed = sample.held && !held_;
    const bool jumped =
        !sample.held && !held_ &&
        std::abs(sample.value - expected) > sample.tolerance &&
        std::abs(sample.value - (value_ + (sample.rate_per_us * since))) >
            sample.tolerance;
    if (landed || jumped) {
      glide_offset_ = GlideOffset(now_us) +
                      ((expected - sample.value) * sample.fraction_per_unit);
      glide_at_us_ = now_us;
    }
  }
  seen_ = true;
  held_ = sample.held;
  value_ = sample.value;
  rate_per_us_ = sample.rate_per_us;
  seen_at_us_ = now_us;
  fraction_per_unit_ = sample.fraction_per_unit;

  LineDrawing drawing;
  drawing.dot = std::clamp(sample.target + GlideOffset(now_us), 0.0, 1.0);
  gliding_ = glide_offset_ != 0 && now_us - glide_at_us_ < kLineGlideUs;

  if (sample.pointer.has_value()) {
    if (!pointing_) {
      pointing_ = true;
      const double from =
          softening_ ? drawing.dot + SoftOffset(now_us) : drawing.dot;
      soft_offset_ = sample.still ? 0 : from - *sample.pointer;
      soft_at_us_ = now_us;
    }
    drawing.soft = std::clamp(*sample.pointer + SoftOffset(now_us), 0.0, 1.0);
    soft_end_ = *drawing.soft;
    softening_ = soft_offset_ != 0 && now_us - soft_at_us_ < kLineGlideUs;
  } else {
    if (pointing_) {
      pointing_ = false;
      soft_offset_ = sample.still ? 0 : soft_end_ - drawing.dot;
      soft_at_us_ = now_us;
    }
    softening_ = soft_offset_ != 0 && now_us - soft_at_us_ < kLineGlideUs;
    if (softening_) {
      drawing.soft = std::clamp(drawing.dot + SoftOffset(now_us), 0.0, 1.0);
    }
  }
  drawing.solid = drawing.soft.has_value()
                      ? std::min(drawing.dot, *drawing.soft)
                      : drawing.dot;
  return drawing;
}

}
