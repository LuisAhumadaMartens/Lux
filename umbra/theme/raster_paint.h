#ifndef UMBRA_THEME_RASTER_PAINT_H_
#define UMBRA_THEME_RASTER_PAINT_H_

#include <cstddef>
#include <vector>

#include "absl/status/statusor.h"
#include "raster_geometry.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

enum class GradientSpread { kPad, kRepeat, kReflect };

struct GradientStop {
  double offset = 0;
  double alpha = 1;
};

struct Gradient {
  bool radial = false;
  bool object_units = true;
  GradientSpread spread = GradientSpread::kPad;
  double x1 = 0;
  double y1 = 0;
  double x2 = 0;
  double y2 = 0;
  double fx = 0;
  double fy = 0;
  double fr = 0;
  std::vector<GradientStop> stops;
};

[[nodiscard]] absl::StatusOr<Gradient> ReadGradient(
    const SvgIcon& icon, const std::vector<size_t>& stops, size_t node);

[[nodiscard]] double GradientAlpha(const Gradient& gradient, Vec2 point);

}

#endif
