#include "raster_stroke.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "raster_geometry.h"

namespace umbra::theme {
namespace {

constexpr size_t kMaxDashPieces = size_t{1} << 16;
constexpr size_t kMaxDashSwitches = 4 * kMaxDashPieces;
constexpr double kPi = std::numbers::pi;
constexpr double kMinArcStep = 0.01;
constexpr double kParallel = 1.0e-9;

double Dot(Vec2 a, Vec2 b) { return (a.x * b.x) + (a.y * b.y); }
double Cross(Vec2 a, Vec2 b) { return (a.x * b.y) - (a.y * b.x); }
double Length(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 Left(Vec2 d) { return {.x = -d.y, .y = d.x}; }

bool Measurable(double value) {
  return std::isfinite(value) && std::abs(value) <= kMaxRasterCoordinate;
}

Vec2 Direction(Vec2 from, Vec2 to) {
  const Vec2 d = to - from;
  const double length = Length(d);
  return length == 0 ? Vec2{.x = 1, .y = 0}
                     : Vec2{.x = d.x / length, .y = d.y / length};
}

double SignedArea(const Ring& ring) {
  double sum = 0;
  for (size_t i = 0; i < ring.size(); ++i) {
    sum += Cross(ring[i], ring[(i + 1) % ring.size()]);
  }
  return sum / 2;
}

class Outline {
 public:
  [[nodiscard]] const absl::Status& Result() const { return status_; }
  Rings Take() { return std::move(rings_); }

  bool Fits(size_t pending) {
    if (vertices_ + pending > kMaxRasterVertices) {
      status_ = TooComplex();
    }
    return status_.ok();
  }

  void Emit(Ring ring) {
    if (!status_.ok() || ring.size() < 3) {
      return;
    }
    const double area = SignedArea(ring);
    if (std::abs(area) < 1.0e-12) {
      return;
    }
    if (area < 0) {
      std::ranges::reverse(ring);
    }
    if (!Fits(ring.size())) {
      return;
    }
    vertices_ += ring.size();
    rings_.push_back(std::move(ring));
  }

 private:
  static absl::Status TooComplex() {
    return absl::ResourceExhaustedError("stroke geometry is too complex");
  }

  Rings rings_;
  size_t vertices_ = 0;
  absl::Status status_;
};

int ArcSteps(double radius, double sweep) {
  const double ratio = std::min(kRasterFlatness / radius, 1.0);
  const double step = std::max(2 * std::acos(1 - ratio), kMinArcStep);
  return std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / step)));
}

Vec2 OnCircle(Vec2 centre, double radius, double angle) {
  return {.x = centre.x + (radius * std::cos(angle)),
          .y = centre.y + (radius * std::sin(angle))};
}

void AppendArc(Ring& ring, Vec2 centre, double radius, double from,
               double sweep) {
  const int count = ArcSteps(radius, sweep);
  for (int i = 0; i <= count; ++i) {
    ring.push_back(OnCircle(centre, radius, from + (sweep * i / count)));
  }
}

class Stroker {
 public:
  Stroker(const StrokeStyle& style, Outline& outline)
      : style_(&style), half_(style.width / 2), outline_(&outline) {}

  void Line(const Polyline& line) {
    if (line.points.size() == 1) {
      Single(line.points.front());
      return;
    }
    const size_t count = line.points.size();
    const size_t segments = line.closed ? count : count - 1;
    const Vec2 first = Left(Direction(line.points[0], line.points[1])) * half_;
    Band band{.left = {line.points[0] + first},
              .right = {line.points[0] - first}};
    for (size_t i = 0; i < segments; ++i) {
      const Vec2 a = line.points[i];
      const Vec2 b = line.points[(i + 1) % count];
      const Vec2 n = Left(Direction(a, b)) * half_;
      band.left.push_back(b + n);
      band.right.push_back(b - n);
      if (line.closed || i + 1 < segments) {
        Join(a, b, line.points[(i + 2) % count], i + 1 == count, band);
      }
      if (!outline_->Fits(band.left.size() + band.right.size())) {
        return;
      }
    }
    Ring ring = std::move(band.left);
    ring.insert(ring.end(), band.right.rbegin(), band.right.rend());
    outline_->Emit(std::move(ring));
    if (!line.closed) {
      Cap(line.points[1], line.points[0]);
      Cap(line.points[count - 2], line.points[count - 1]);
    }
  }

 private:
  struct Band {
    Ring left;
    Ring right;
  };

  void Single(Vec2 at) {
    if (style_->cap == StrokeCap::kRound) {
      Ring ring;
      AppendArc(ring, at, half_, 0, 2 * kPi);
      ring.pop_back();
      outline_->Emit(std::move(ring));
    } else if (style_->cap == StrokeCap::kSquare) {
      outline_->Emit({{.x = at.x - half_, .y = at.y - half_},
                      {.x = at.x + half_, .y = at.y - half_},
                      {.x = at.x + half_, .y = at.y + half_},
                      {.x = at.x - half_, .y = at.y + half_}});
    }
  }

  void Cap(Vec2 from, Vec2 end) {
    const Vec2 d = Direction(from, end);
    const Vec2 n = Left(d) * half_;
    if (style_->cap == StrokeCap::kSquare) {
      const Vec2 push = d * half_;
      outline_->Emit({end + n, end + n + push, end - n + push, end - n});
    } else if (style_->cap == StrokeCap::kRound) {
      Ring ring;
      AppendArc(ring, end, half_, std::atan2(n.y, n.x), -kPi);
      outline_->Emit(std::move(ring));
    }
  }

  void Join(Vec2 before, Vec2 at, Vec2 after, bool closing, Band& band) {
    const Vec2 d0 = Direction(before, at);
    const Vec2 d1 = Direction(at, after);
    const double cross = Cross(d0, d1);
    const double dot = Dot(d0, d1);
    if (std::abs(cross) < kParallel && dot > 0) {
      return;
    }
    const double side = cross > 0 ? -1.0 : 1.0;
    Ring& outer = side > 0 ? band.left : band.right;
    Ring& inner = side > 0 ? band.right : band.left;
    const double room = std::min(Length(at - before), Length(after - at)) / 2;
    if (dot > 0 && half_ * std::abs(cross) < room) {
      inner.back() = at - (Left(d0) + Left(d1)) * (half_ * side / (1 + dot));
      if (closing) {
        inner.front() = inner.back();
      }
    } else {
      inner.push_back(at);
      inner.push_back(at - Left(d1) * (half_ * side));
    }
    OuterJoin(at, d0, d1, side, outer);
    outer.push_back(at + Left(d1) * (half_ * side));
  }

  void OuterJoin(Vec2 at, Vec2 d0, Vec2 d1, double side, Ring& outer) const {
    if (style_->join == StrokeJoin::kRound) {
      const Vec2 a = Left(d0) * (half_ * side);
      const Vec2 b = Left(d1) * (half_ * side);
      const double sweep = std::abs(Cross(d0, d1)) < kParallel
                               ? -kPi * side
                               : std::atan2(Cross(a, b), Dot(a, b));
      const double from = std::atan2(a.y, a.x);
      const int count = ArcSteps(half_, sweep);
      for (int i = 1; i < count; ++i) {
        outer.push_back(OnCircle(at, half_, from + (sweep * i / count)));
      }
      return;
    }
    if (style_->join == StrokeJoin::kMiter) {
      const double cosine = (1 + Dot(Left(d0), Left(d1))) / 2;
      if (cosine > 0 && 1 / std::sqrt(cosine) <= style_->miter_limit) {
        outer.push_back(at +
                        (Left(d0) + Left(d1)) * (half_ * side / (2 * cosine)));
      }
    }
  }

  const StrokeStyle* style_;
  double half_;
  Outline* outline_;
};

class Dasher {
 public:
  Dasher(std::vector<double> pattern, double offset)
      : pattern_(std::move(pattern)) {
    double total = 0;
    for (const double value : pattern_) {
      total += value;
    }
    total_ = total;
    offset_ = std::fmod(offset, total);
    if (offset_ < 0) {
      offset_ += total;
    }
  }

  absl::StatusOr<std::vector<Polyline>> Run(
      const std::vector<Polyline>& lines) {
    for (const Polyline& line : lines) {
      if (line.points.size() < 2) {
        pieces_.push_back(line);
        continue;
      }
      Walk(line);
      if (!status_.ok()) {
        return status_;
      }
    }
    return std::move(pieces_);
  }

 private:
  void Reset() {
    index_ = 0;
    double offset = offset_;
    for (size_t guard = 0; guard < 2 * pattern_.size(); ++guard) {
      if (offset > pattern_[index_] ||
          (offset == pattern_[index_] && offset > 0)) {
        offset -= pattern_[index_];
        index_ = (index_ + 1) % pattern_.size();
      } else {
        break;
      }
    }
    remaining_ = pattern_[index_] - offset;
    on_ = index_ % 2 == 0;
  }

  void Open(Vec2 at) {
    piece_.points.assign(1, at);
    piece_.closed = false;
    piece_.zero_length = false;
    piece_dot_ = remaining_ == 0;
  }

  void Push(Vec2 at) {
    if (piece_.points.empty() || !(piece_.points.back() == at)) {
      piece_.points.push_back(at);
    }
  }

  void Close() {
    if (piece_.points.size() == 1) {
      if (!piece_dot_) {
        return;
      }
      piece_.zero_length = true;
    }
    if (pieces_.size() >= kMaxDashPieces) {
      status_ = absl::ResourceExhaustedError("dash pattern is too fine");
      return;
    }
    pieces_.push_back(std::move(piece_));
    piece_ = {};
  }

  void Traverse(Vec2 a, Vec2 b) {
    const double length = Length(b - a);
    const Vec2 d = Direction(a, b);
    double position = 0;
    while (status_.ok()) {
      const double left = length - position;
      if (remaining_ > left) {
        remaining_ -= left;
        if (on_) {
          Push(b);
        }
        return;
      }
      if (++switches_ > kMaxDashSwitches) {
        status_ = absl::ResourceExhaustedError("dash pattern is too fine");
        return;
      }
      position += remaining_;
      const Vec2 at = position >= length ? b : a + d * position;
      if (on_) {
        Push(at);
        Close();
      }
      switched_ = true;
      on_ = !on_;
      index_ = (index_ + 1) % pattern_.size();
      remaining_ = pattern_[index_];
      if (on_) {
        Open(at);
      }
    }
  }

  void Finish(const Polyline& line, bool on_at_start, size_t first_piece) {
    if (line.closed && !switched_) {
      Polyline whole = line;
      pieces_.push_back(std::move(whole));
      return;
    }
    if (line.closed && on_at_start && pieces_.size() > first_piece) {
      Polyline& head = pieces_[first_piece];
      piece_.points.insert(piece_.points.end(), head.points.begin() + 1,
                           head.points.end());
      head = std::move(piece_);
      piece_ = {};
      return;
    }
    Close();
  }

  void Walk(const Polyline& line) {
    std::vector<Vec2> path = line.points;
    if (line.closed) {
      path.push_back(path.front());
    }
    Reset();
    const bool on_at_start = on_;
    const size_t first_piece = pieces_.size();
    switched_ = false;
    piece_ = {};
    if (on_) {
      Open(path.front());
    }
    for (size_t i = 0; i + 1 < path.size() && status_.ok(); ++i) {
      Traverse(path[i], path[i + 1]);
    }
    if (status_.ok() && on_) {
      Finish(line, on_at_start, first_piece);
    }
  }

  std::vector<double> pattern_;
  double total_ = 0;
  double offset_ = 0;
  size_t index_ = 0;
  double remaining_ = 0;
  bool on_ = true;
  bool piece_dot_ = false;
  bool switched_ = false;
  size_t switches_ = 0;
  Polyline piece_;
  std::vector<Polyline> pieces_;
  absl::Status status_;
};

}

absl::StatusOr<Rings> StrokeLines(const std::vector<Polyline>& lines,
                                  const StrokeStyle& style) {
  if (!(style.width > 0)) {
    return Rings{};
  }
  if (!Measurable(style.width) || !std::isfinite(style.dash_offset) ||
      !std::ranges::all_of(style.dashes, Measurable)) {
    return absl::InvalidArgumentError("stroke geometry is out of range");
  }
  std::vector<Polyline> source = lines;
  std::vector<double> pattern = style.dashes;
  double total = 0;
  for (const double value : pattern) {
    total += value;
  }
  if (!pattern.empty() && total > 0) {
    if (pattern.size() % 2 == 1) {
      pattern.insert(pattern.end(), style.dashes.begin(), style.dashes.end());
    }
    absl::StatusOr<std::vector<Polyline>> dashed =
        Dasher(std::move(pattern), style.dash_offset).Run(lines);
    if (!dashed.ok()) {
      return dashed.status();
    }
    source = std::move(*dashed);
  }
  Outline outline;
  Stroker stroker(style, outline);
  for (const Polyline& line : source) {
    stroker.Line(line);
  }
  if (!outline.Result().ok()) {
    return outline.Result();
  }
  return outline.Take();
}

}
