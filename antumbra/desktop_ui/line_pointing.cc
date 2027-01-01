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

void LineMotion::Glide(const LineSample& sample, std::int64_t now_us,
                       bool fresh) {
  if (fresh || sample.still) {
    glide_offset_ = 0;
    soft_offset_ = 0;
  } else if (sample.held && held_ && sample.value != value_) {
    glide_offset_ = 0;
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
}

std::optional<double> LineMotion::Soften(const LineSample& sample, double dot,
                                         std::int64_t now_us, bool fresh) {
  const bool still = fresh || sample.still;
  if (sample.pointer.has_value() && !pointing_) {
    const double from = softening_ ? dot + SoftOffset(now_us) : dot;
    soft_offset_ = still ? 0 : from - *sample.pointer;
    soft_at_us_ = now_us;
  } else if (!sample.pointer.has_value() && pointing_) {
    soft_offset_ = still ? 0 : soft_end_ - dot;
    soft_at_us_ = now_us;
  }
  pointing_ = sample.pointer.has_value();
  softening_ = soft_offset_ != 0 && now_us - soft_at_us_ < kLineGlideUs;
  if (!pointing_ && !softening_) {
    return std::nullopt;
  }
  soft_end_ =
      std::clamp(sample.pointer.value_or(dot) + SoftOffset(now_us), 0.0, 1.0);
  return soft_end_;
}

LineDrawing LineMotion::Update(const LineSample& sample, std::int64_t now_us) {
  const bool other_line =
      std::abs(sample.fraction_per_unit - fraction_per_unit_) >
      fraction_per_unit_ * kScaleChange;
  const bool fresh = !seen_ || other_line;
  Glide(sample, now_us, fresh);

  LineDrawing drawing;
  drawing.dot = std::clamp(sample.target + GlideOffset(now_us), 0.0, 1.0);
  gliding_ = glide_offset_ != 0 && now_us - glide_at_us_ < kLineGlideUs;
  drawing.soft = Soften(sample, drawing.dot, now_us, fresh);
  drawing.solid = drawing.soft.has_value()
                      ? std::min(drawing.dot, *drawing.soft)
                      : drawing.dot;
  return drawing;
}

}
