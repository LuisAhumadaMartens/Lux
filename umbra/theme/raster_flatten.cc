#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "raster_geometry.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr int kMaxCubicSteps = 1 << 15;

bool InRange(Vec2 p) {
  return std::isfinite(p.x) && std::isfinite(p.y) &&
         std::abs(p.x) <= kMaxRasterCoordinate &&
         std::abs(p.y) <= kMaxRasterCoordinate;
}

class Flattener {
 public:
  explicit Flattener(const Transform& transform) : transform_(transform) {}

  absl::StatusOr<std::vector<Polyline>> Run(
      const std::vector<SvgCommand>& commands) {
    for (const SvgCommand& command : commands) {
      const Vec2 end = Map(command.end);
      if (!InRange(end)) {
        return Range();
      }
      switch (command.op) {
        case SvgOp::kMove:
          Finish(false);
          start_ = end;
          current_ = end;
          state_ = State::kPending;
          break;
        case SvgOp::kLine:
          Begin();
          Add(end);
          break;
        case SvgOp::kCubic: {
          const Vec2 c1 = Map(command.control1);
          const Vec2 c2 = Map(command.control2);
          if (!InRange(c1) || !InRange(c2)) {
            return Range();
          }
          Begin();
          Cubic(c1, c2, end);
          break;
        }
        case SvgOp::kClose:
          if (state_ == State::kOpen) {
            collapsed_ = true;
            Finish(true);
          } else if (state_ == State::kPending) {
            Begin();
            collapsed_ = true;
            Finish(true);
          }
          current_ = start_;
          state_ = State::kClosed;
          break;
      }
      if (!status_.ok()) {
        return status_;
      }
    }
    Finish(false);
    if (!status_.ok()) {
      return status_;
    }
    return std::move(lines_);
  }

 private:
  enum class State { kNone, kPending, kOpen, kClosed };

  static absl::Status Range() {
    return absl::InvalidArgumentError("icon geometry is out of range");
  }

  [[nodiscard]] Vec2 Map(SvgPoint p) const {
    return transform_.Apply({.x = p.x, .y = p.y});
  }

  void Begin() {
    if (state_ == State::kOpen) {
      return;
    }
    if (state_ == State::kClosed) {
      start_ = current_;
    }
    line_ = {};
    line_.points.push_back(start_);
    current_ = start_;
    collapsed_ = false;
    state_ = State::kOpen;
    Count();
  }

  void Add(Vec2 p) {
    current_ = p;
    if (p == line_.points.back()) {
      collapsed_ = true;
      return;
    }
    line_.points.push_back(p);
    Count();
  }

  void Cubic(Vec2 c1, Vec2 c2, Vec2 end) {
    const Vec2 p0 = line_.points.back();
    const Vec2 a = p0 - c1 * 2 + c2;
    const Vec2 b = c1 - c2 * 2 + end;
    const double bend = std::max(std::hypot(a.x, a.y), std::hypot(b.x, b.y));
    const int steps = std::clamp(
        static_cast<int>(std::ceil(std::sqrt(0.75 * bend / kRasterFlatness))),
        1, kMaxCubicSteps);
    for (int i = 1; i < steps; ++i) {
      const double t = static_cast<double>(i) / steps;
      const double u = 1 - t;
      Add(p0 * (u * u * u) + c1 * (3 * u * u * t) + c2 * (3 * u * t * t) +
          end * (t * t * t));
      if (!status_.ok()) {
        return;
      }
    }
    Add(end);
  }

  void Count() {
    if (++vertices_ > kMaxRasterVertices) {
      status_ = absl::ResourceExhaustedError("icon geometry is too complex");
    }
  }

  void Finish(bool closed) {
    if (state_ != State::kOpen) {
      return;
    }
    state_ = closed ? State::kClosed : State::kNone;
    if (closed && line_.points.size() > 1 &&
        line_.points.back() == line_.points.front()) {
      line_.points.pop_back();
    }
    line_.closed = closed;
    line_.zero_length = line_.points.size() == 1 && collapsed_;
    if (line_.points.size() > 1 || line_.zero_length) {
      lines_.push_back(std::move(line_));
    }
    line_ = {};
  }

  Transform transform_;
  std::vector<Polyline> lines_;
  Polyline line_;
  Vec2 start_;
  Vec2 current_;
  State state_ = State::kNone;
  bool collapsed_ = false;
  size_t vertices_ = 0;
  absl::Status status_;
};

}

absl::StatusOr<std::vector<Polyline>> FlattenCommands(
    const std::vector<SvgCommand>& commands, const Transform& transform) {
  return Flattener(transform).Run(commands);
}

Rings FillRings(const std::vector<Polyline>& lines) {
  Rings rings;
  for (const Polyline& line : lines) {
    if (line.points.size() >= 3) {
      rings.push_back(line.points);
    }
  }
  return rings;
}

Box BoundsOf(const std::vector<Polyline>& lines) {
  Box box;
  for (const Polyline& line : lines) {
    for (const Vec2 p : line.points) {
      box.Add(p);
    }
  }
  return box;
}

}
