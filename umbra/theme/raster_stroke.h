#ifndef UMBRA_THEME_RASTER_STROKE_H_
#define UMBRA_THEME_RASTER_STROKE_H_

#include <vector>

#include "absl/status/statusor.h"
#include "raster_geometry.h"

namespace umbra::theme {

enum class StrokeCap { kButt, kRound, kSquare };
enum class StrokeJoin { kMiter, kRound, kBevel };

struct StrokeStyle {
  double width = 1;
  StrokeCap cap = StrokeCap::kButt;
  StrokeJoin join = StrokeJoin::kMiter;
  double miter_limit = 4;
  std::vector<double> dashes;
  double dash_offset = 0;
};

[[nodiscard]] absl::StatusOr<Rings> StrokeLines(
    const std::vector<Polyline>& lines, const StrokeStyle& style);

}

#endif
