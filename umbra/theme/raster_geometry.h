#ifndef UMBRA_THEME_RASTER_GEOMETRY_H_
#define UMBRA_THEME_RASTER_GEOMETRY_H_

#include <cstddef>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

inline constexpr size_t kMaxRasterVertices = size_t{1} << 20;
inline constexpr double kMaxRasterCoordinate = 1.0e6;
inline constexpr double kRasterFlatness = 0.01;

struct Vec2 {
  double x = 0;
  double y = 0;
};

inline Vec2 operator+(Vec2 a, Vec2 b) {
  return {.x = a.x + b.x, .y = a.y + b.y};
}
inline Vec2 operator-(Vec2 a, Vec2 b) {
  return {.x = a.x - b.x, .y = a.y - b.y};
}
inline Vec2 operator*(Vec2 a, double s) { return {.x = a.x * s, .y = a.y * s}; }
inline bool operator==(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }

using Ring = std::vector<Vec2>;
using Rings = std::vector<Ring>;

struct Polyline {
  std::vector<Vec2> points;
  bool closed = false;
  bool zero_length = false;
};

struct Transform {
  double sx = 1;
  double sy = 1;
  double tx = 0;
  double ty = 0;

  [[nodiscard]] Vec2 Apply(Vec2 p) const {
    return {.x = (p.x * sx) + tx, .y = (p.y * sy) + ty};
  }
  [[nodiscard]] Vec2 Invert(Vec2 p) const {
    return {.x = (p.x - tx) / sx, .y = (p.y - ty) / sy};
  }
  [[nodiscard]] Transform Then(const Transform& outer) const {
    return {.sx = sx * outer.sx,
            .sy = sy * outer.sy,
            .tx = (tx * outer.sx) + outer.tx,
            .ty = (ty * outer.sy) + outer.ty};
  }
};

struct Box {
  double x0 = 0;
  double y0 = 0;
  double x1 = 0;
  double y1 = 0;
  bool valid = false;

  void Add(Vec2 p) {
    if (!valid) {
      x0 = x1 = p.x;
      y0 = y1 = p.y;
      valid = true;
      return;
    }
    x0 = p.x < x0 ? p.x : x0;
    y0 = p.y < y0 ? p.y : y0;
    x1 = p.x > x1 ? p.x : x1;
    y1 = p.y > y1 ? p.y : y1;
  }
  void Add(const Box& other) {
    if (other.valid) {
      Add({.x = other.x0, .y = other.y0});
      Add({.x = other.x1, .y = other.y1});
    }
  }
};

[[nodiscard]] absl::StatusOr<std::vector<Polyline>> FlattenCommands(
    const std::vector<SvgCommand>& commands, const Transform& transform);

[[nodiscard]] Rings FillRings(const std::vector<Polyline>& lines);

[[nodiscard]] Box BoundsOf(const std::vector<Polyline>& lines);

}

#endif
