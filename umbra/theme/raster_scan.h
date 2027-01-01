#ifndef UMBRA_THEME_RASTER_SCAN_H_
#define UMBRA_THEME_RASTER_SCAN_H_

#include <vector>

#include "raster_geometry.h"

namespace umbra::theme {

inline constexpr int kRasterSubScanlines = 32;

enum class FillRule { kNonZero, kEvenOdd };

struct PixelBounds {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
};

PixelBounds ScanRings(const Rings& rings, FillRule rule, int width, int height,
                      std::vector<float>& coverage);

}

#endif
