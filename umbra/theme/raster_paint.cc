#include "raster_paint.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "raster_geometry.h"
#include "svg_shape.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr double kMaxGradientCoordinate = 1.0e12;

struct Length {
  double value = 0;
  bool percent = false;
};

std::optional<Length> ReadLength(const SvgNode& node, std::string_view name) {
  const auto found = node.attributes.find(name);
  if (found == node.attributes.end()) {
    return std::nullopt;
  }
  std::string_view text = found->second;
  const bool percent = text.ends_with('%');
  if (percent) {
    text.remove_suffix(1);
  }
  const auto number = ParseSvgNumber(text);
  if (!number) {
    return std::nullopt;
  }
  return Length{.value = percent ? *number / 100 : *number, .percent = percent};
}

double Resolve(const std::optional<Length>& length, double fallback,
               bool object_units, double origin, double extent) {
  if (!length) {
    return fallback;
  }
  if (length->percent && !object_units) {
    return origin + (length->value * extent);
  }
  return length->value;
}

double ApplySpread(double t, GradientSpread spread) {
  switch (spread) {
    case GradientSpread::kPad:
      return std::clamp(t, 0.0, 1.0);
    case GradientSpread::kRepeat:
      return t - std::floor(t);
    case GradientSpread::kReflect: {
      const double phase = std::fmod(std::abs(t), 2.0);
      return phase > 1 ? 2 - phase : phase;
    }
  }
  return 0;
}

double StopsAt(const std::vector<GradientStop>& stops, double t) {
  if (stops.empty()) {
    return 0;
  }
  if (t <= stops.front().offset) {
    return stops.front().alpha;
  }
  const auto high =
      std::ranges::upper_bound(stops, t, {}, &GradientStop::offset);
  if (high == stops.end()) {
    return stops.back().alpha;
  }
  const GradientStop& low = *std::prev(high);
  const double span = high->offset - low.offset;
  return low.alpha + ((high->alpha - low.alpha) * (t - low.offset) / span);
}

GradientSpread ReadSpread(const SvgNode& node) {
  const auto spread = node.attributes.find("spreadMethod");
  if (spread == node.attributes.end()) {
    return GradientSpread::kPad;
  }
  if (spread->second == "repeat") {
    return GradientSpread::kRepeat;
  }
  if (spread->second == "reflect") {
    return GradientSpread::kReflect;
  }
  return GradientSpread::kPad;
}

struct ViewBox {
  double ox;
  double oy;
  double w;
  double h;
  double diagonal;
};

void ReadRadial(const SvgNode& node, const ViewBox& v, Gradient& gradient) {
  const bool object = gradient.object_units;
  const double cx = Resolve(ReadLength(node, "cx"),
                            object ? 0.5 : v.ox + (v.w / 2), object, v.ox, v.w);
  const double cy = Resolve(ReadLength(node, "cy"),
                            object ? 0.5 : v.oy + (v.h / 2), object, v.oy, v.h);
  gradient.x1 = cx;
  gradient.y1 = cy;
  gradient.x2 = Resolve(ReadLength(node, "r"), object ? 0.5 : v.diagonal / 2,
                        object, 0, v.diagonal);
  gradient.fx = Resolve(ReadLength(node, "fx"), cx, object, v.ox, v.w);
  gradient.fy = Resolve(ReadLength(node, "fy"), cy, object, v.oy, v.h);
  gradient.fr = Resolve(ReadLength(node, "fr"), 0, object, 0, v.diagonal);
}

void ReadLinear(const SvgNode& node, const ViewBox& v, Gradient& gradient) {
  const bool object = gradient.object_units;
  gradient.x1 =
      Resolve(ReadLength(node, "x1"), object ? 0 : v.ox, object, v.ox, v.w);
  gradient.y1 =
      Resolve(ReadLength(node, "y1"), object ? 0 : v.oy, object, v.oy, v.h);
  gradient.x2 = Resolve(ReadLength(node, "x2"), object ? 1 : v.ox + v.w, object,
                        v.ox, v.w);
  gradient.y2 =
      Resolve(ReadLength(node, "y2"), object ? 0 : v.oy, object, v.oy, v.h);
}

}

absl::StatusOr<Gradient> ReadGradient(const SvgIcon& icon,
                                      const std::vector<size_t>& stops,
                                      size_t node_index) {
  const SvgNode& node = icon.nodes[node_index];
  Gradient gradient;
  gradient.radial = node.element == "radialGradient";
  const auto units = node.attributes.find("gradientUnits");
  gradient.object_units =
      units == node.attributes.end() || units->second == "objectBoundingBox";
  gradient.spread = ReadSpread(node);
  const double w = icon.view_box[2];
  const double h = icon.view_box[3];
  const ViewBox view{.ox = icon.view_box[0],
                     .oy = icon.view_box[1],
                     .w = w,
                     .h = h,
                     .diagonal = std::sqrt(((w * w) + (h * h)) / 2)};
  if (gradient.radial) {
    ReadRadial(node, view, gradient);
  } else {
    ReadLinear(node, view, gradient);
  }
  const std::array coordinates = {gradient.x1, gradient.y1, gradient.x2,
                                  gradient.y2, gradient.fx, gradient.fy,
                                  gradient.fr};
  if (!std::ranges::all_of(coordinates, [](double value) {
        return std::abs(value) <= kMaxGradientCoordinate;
      })) {
    return absl::InvalidArgumentError("icon gradient is out of range");
  }
  double previous = 0;
  for (const size_t stop_index : stops) {
    const SvgNode& stop = icon.nodes[stop_index];
    const auto offset = ReadLength(stop, "offset");
    const auto opacity = ReadLength(stop, "stop-opacity");
    GradientStop entry;
    entry.offset = std::clamp(offset ? offset->value : 0.0, previous, 1.0);
    entry.alpha = std::clamp(opacity ? opacity->value : 1.0, 0.0, 1.0);
    previous = entry.offset;
    gradient.stops.push_back(entry);
  }
  return gradient;
}

double GradientAlpha(const Gradient& gradient, Vec2 point) {
  if (gradient.stops.empty()) {
    return 0;
  }
  const double last = gradient.stops.back().alpha;
  if (!gradient.radial) {
    const Vec2 axis{.x = gradient.x2 - gradient.x1,
                    .y = gradient.y2 - gradient.y1};
    const double span = (axis.x * axis.x) + (axis.y * axis.y);
    if (span == 0) {
      return last;
    }
    const Vec2 from = point - Vec2{.x = gradient.x1, .y = gradient.y1};
    const double t = ((from.x * axis.x) + (from.y * axis.y)) / span;
    return StopsAt(gradient.stops, ApplySpread(t, gradient.spread));
  }
  const double radius = gradient.x2;
  const double delta = radius - gradient.fr;
  Vec2 focus{.x = gradient.fx, .y = gradient.fy};
  Vec2 const centre{.x = gradient.x1, .y = gradient.y1};
  Vec2 shift = centre - focus;
  const double reach = std::hypot(shift.x, shift.y);
  const double limit = std::max(0.0, radius - gradient.fr) * 0.999;
  if (reach > limit) {
    focus = centre - shift * (reach == 0 ? 0 : limit / reach);
    shift = centre - focus;
  }
  const double a = (shift.x * shift.x) + (shift.y * shift.y) - (delta * delta);
  if (a == 0) {
    return last;
  }
  const Vec2 p = point - focus;
  const double b = (p.x * shift.x) + (p.y * shift.y) + (gradient.fr * delta);
  const double c = (p.x * p.x) + (p.y * p.y) - (gradient.fr * gradient.fr);
  const double discriminant = (b * b) - (a * c);
  if (discriminant < 0) {
    return 0;
  }
  const double root = std::sqrt(discriminant);
  const double first = (b + root) / a;
  const double second = (b - root) / a;
  const double high = std::max(first, second);
  const double low = std::min(first, second);
  double t = high;
  if (gradient.fr + (high * delta) < 0) {
    if (gradient.fr + (low * delta) < 0) {
      return 0;
    }
    t = low;
  }
  return StopsAt(gradient.stops, ApplySpread(t, gradient.spread));
}

}
