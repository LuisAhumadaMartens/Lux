#include "penumbra/desktop/video/display_gamut.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "penumbra/desktop/video/overlay_frame.h"

namespace penumbra::desktop {
namespace {

using Gamut = std::array<Chromaticity, 3>;

constexpr Gamut kDisplayP3 = {Chromaticity{.x = 0.680, .y = 0.320},
                              Chromaticity{.x = 0.265, .y = 0.690},
                              Chromaticity{.x = 0.150, .y = 0.060}};
constexpr Gamut kRec2020 = {Chromaticity{.x = 0.708, .y = 0.292},
                            Chromaticity{.x = 0.170, .y = 0.797},
                            Chromaticity{.x = 0.131, .y = 0.046}};
constexpr double kMinimumCoverage = 0.9;
constexpr double kFloatRoundingTolerance =
    std::numeric_limits<float>::epsilon();

bool IsChromaticity(const Chromaticity& value) {
  return value.x >= 0 && value.y >= 0 &&
         value.x + value.y <= 1 + kFloatRoundingTolerance;
}

double Cross(const Chromaticity& from, const Chromaticity& to,
             const Chromaticity& point) {
  return ((to.x - from.x) * (point.y - from.y)) -
         ((to.y - from.y) * (point.x - from.x));
}

double Area(const std::vector<Chromaticity>& polygon) {
  double twice = 0;
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const Chromaticity& from = polygon[i];
    const Chromaticity& to = polygon[(i + 1) % polygon.size()];
    twice += (from.x * to.y) - (to.x * from.y);
  }
  return std::abs(twice) / 2;
}

std::vector<Chromaticity> ClipToLeftOf(const std::vector<Chromaticity>& polygon,
                                       const Chromaticity& from,
                                       const Chromaticity& to) {
  std::vector<Chromaticity> clipped;
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const Chromaticity& start = polygon[i];
    const Chromaticity& end = polygon[(i + 1) % polygon.size()];
    const double start_side = Cross(from, to, start);
    const double end_side = Cross(from, to, end);
    if (start_side >= 0) {
      clipped.push_back(start);
    }
    if ((start_side > 0 && end_side < 0) || (start_side < 0 && end_side > 0)) {
      const double along = start_side / (start_side - end_side);
      clipped.push_back({.x = start.x + (along * (end.x - start.x)),
                         .y = start.y + (along * (end.y - start.y))});
    }
  }
  return clipped;
}

double Coverage(const DisplayPrimaries& display, const Gamut& target) {
  std::vector<Chromaticity> shared = {display.red, display.green, display.blue};
  Chromaticity from = target.back();
  for (const Chromaticity& to : target) {
    shared = ClipToLeftOf(shared, from, to);
    from = to;
  }
  return Area(shared) / Area({target.begin(), target.end()});
}

}

OverlayGamut ClassifyDisplayPrimaries(const DisplayPrimaries& display) {
  if (!IsChromaticity(display.red) || !IsChromaticity(display.green) ||
      !IsChromaticity(display.blue)) {
    return OverlayGamut::kSrgb;
  }
  if (Coverage(display, kRec2020) >= kMinimumCoverage) {
    return OverlayGamut::kRec2020;
  }
  if (Coverage(display, kDisplayP3) >= kMinimumCoverage) {
    return OverlayGamut::kDisplayP3;
  }
  return OverlayGamut::kSrgb;
}

}
