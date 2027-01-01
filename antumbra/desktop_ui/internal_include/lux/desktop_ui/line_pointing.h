#ifndef LUX_DESKTOP_UI_LINE_POINTING_H_
#define LUX_DESKTOP_UI_LINE_POINTING_H_

#include <cstdint>
#include <optional>

namespace lux::desktop_ui {

inline constexpr std::int64_t kLineGlideUs = 170'000;
inline constexpr float kLineSoftOpacity = 0.5F;
inline constexpr double kSeekJumpUs = 750'000;
inline constexpr double kVolumeJump = 1.0 / 1000;

struct LineSample {
  double target = 0;
  double value = 0;
  double rate_per_us = 0;
  double tolerance = 0;
  double fraction_per_unit = 1;
  std::optional<double> pointer;
  bool held = false;
  bool still = false;
};

struct LineDrawing {
  double dot = 0;
  double solid = 0;
  std::optional<double> soft;
};

class LineMotion {
 public:
  LineDrawing Update(const LineSample& sample, std::int64_t now_us);

  [[nodiscard]] bool Active() const { return gliding_ || softening_; }

 private:
  [[nodiscard]] double GlideOffset(std::int64_t now_us) const;
  [[nodiscard]] double SoftOffset(std::int64_t now_us) const;
  void Glide(const LineSample& sample, std::int64_t now_us, bool fresh);
  std::optional<double> Soften(const LineSample& sample, double dot,
                               std::int64_t now_us, bool fresh);

  bool seen_ = false;
  bool held_ = false;
  bool pointing_ = false;
  bool gliding_ = false;
  bool softening_ = false;
  double value_ = 0;
  double rate_per_us_ = 0;
  double fraction_per_unit_ = 1;
  std::int64_t seen_at_us_ = 0;
  double glide_offset_ = 0;
  std::int64_t glide_at_us_ = 0;
  double soft_offset_ = 0;
  double soft_end_ = 0;
  std::int64_t soft_at_us_ = 0;
};

}

#endif
