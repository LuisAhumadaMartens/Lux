#ifndef UMBRA_THEME_RASTER_H_
#define UMBRA_THEME_RASTER_H_

#include <cstdint>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

inline constexpr int kMaxRasterDimension = 1024;

struct CoverageBitmap {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> pixels;
};

[[nodiscard]] absl::StatusOr<CoverageBitmap> RasteriseIcon(const SvgIcon& icon,
                                                           int width,
                                                           int height);

}

#endif
