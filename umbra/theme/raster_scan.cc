#include "raster_scan.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

#include "raster_geometry.h"

namespace umbra::theme {
namespace {

constexpr size_t kShiftsPerCrossing = 8;

struct Edge {
  double top;
  double bottom;
  double x_at_top;
  double slope;
  int direction;
};

struct Crossing {
  double x;
  const Edge* edge;
  int direction;
};

std::vector<Edge> BuildEdges(const Rings& rings, int height) {
  std::vector<Edge> edges;
  for (const Ring& ring : rings) {
    const size_t count = ring.size();
    for (size_t i = 0; i < count; ++i) {
      Vec2 a = ring[i];
      Vec2 b = ring[(i + 1) % count];
      if (a.y == b.y) {
        continue;
      }
      int direction = 1;
      if (a.y > b.y) {
        std::swap(a, b);
        direction = -1;
      }
      if (b.y <= 0 || a.y >= height) {
        continue;
      }
      edges.push_back({.top = a.y,
                       .bottom = b.y,
                       .x_at_top = a.x,
                       .slope = (b.x - a.x) / (b.y - a.y),
                       .direction = direction});
    }
  }
  std::ranges::sort(edges,
                    [](const Edge& l, const Edge& r) { return l.top < r.top; });
  return edges;
}

class RowAccumulator {
 public:
  explicit RowAccumulator(int width)
      : width_(width),
        first_(width),
        partial_(width + 2, 0.0F),
        runs_(width + 2, 0.0F) {}

  void Span(double from, double to, int samples) {
    from = std::clamp(from, 0.0, static_cast<double>(width_));
    to = std::clamp(to, 0.0, static_cast<double>(width_));
    if (to <= from) {
      return;
    }
    constexpr float kWeight = 1.0F / kRasterSubScanlines;
    const int first = static_cast<int>(from);
    const int last = static_cast<int>(to);
    first_ = std::min(first_, first);
    last_ = std::max(last_, last);
    if (first == last) {
      partial_[first] += static_cast<float>(to - from) * kWeight;
      return;
    }
    const float weight = static_cast<float>(samples) * kWeight;
    partial_[first] += static_cast<float>(first + 1 - from) * weight;
    partial_[last] += static_cast<float>(to - last) * kWeight;
    runs_[first + 1] += weight;
    runs_[last] -= weight;
  }

  void Flush(std::span<float> row, int y, PixelBounds& bounds) {
    if (first_ <= last_) {
      bounds.left = std::min(bounds.left, first_);
      bounds.top = std::min(bounds.top, y);
      bounds.right = std::max(bounds.right, std::min(last_ + 1, width_));
      bounds.bottom = y + 1;
    }
    float run = 0;
    for (int x = first_; x <= last_; ++x) {
      run += runs_[x];
      if (x < width_) {
        row[x] = std::clamp(partial_[x] + run, 0.0F, 1.0F);
      }
      partial_[x] = 0;
      runs_[x] = 0;
    }
    first_ = width_;
    last_ = 0;
  }

 private:
  int width_;
  int first_;
  int last_ = 0;
  std::vector<float> partial_;
  std::vector<float> runs_;
};

void Order(std::vector<Crossing>& crossings) {
  size_t shifts = kShiftsPerCrossing * crossings.size();
  for (size_t i = 1; i < crossings.size(); ++i) {
    if (shifts != 0 && !(crossings[i - 1].x > crossings[i].x)) {
      continue;
    }
    const Crossing moved = crossings[i];
    size_t at = i;
    for (; at > 0 && shifts > 0 && crossings[at - 1].x > moved.x; --at) {
      crossings[at] = crossings[at - 1];
      --shifts;
    }
    crossings[at] = moved;
    if (shifts == 0) {
      std::ranges::sort(crossings, {}, &Crossing::x);
      return;
    }
  }
}

void Advance(std::vector<Crossing>& active, double y) {
  size_t kept = 0;
  for (const Crossing& crossing : active) {
    const Edge& edge = *crossing.edge;
    if (edge.bottom > y) {
      const double x = edge.x_at_top + ((y - edge.top) * edge.slope);
      if (&crossing != &active[kept]) {
        active[kept] = crossing;
      }
      active[kept++].x = x;
    }
  }
  active.resize(kept);
  Order(active);
}

bool AccumulateSpans(const std::vector<Crossing>& crossings, FillRule rule,
                     RowAccumulator& accumulator, int samples) {
  bool touched = false;
  bool inside = false;
  double from = 0;
  int winding = 0;
  for (const Crossing& crossing : crossings) {
    winding += rule == FillRule::kNonZero ? crossing.direction : 1;
    const bool now =
        rule == FillRule::kNonZero ? winding != 0 : (winding & 1) != 0;
    if (now == inside) {
      continue;
    }
    inside = now;
    if (now) {
      from = crossing.x;
    } else {
      accumulator.Span(from, crossing.x, samples);
      touched = true;
    }
  }
  return touched;
}

bool CanReuseCrossings(const std::vector<Crossing>& active, double last_y,
                       int width) {
  return std::ranges::all_of(active, [last_y, width](const Crossing& crossing) {
    if (crossing.edge->bottom <= last_y || crossing.edge->slope != 0) {
      return false;
    }
    const double x = std::clamp(crossing.x, 0.0, static_cast<double>(width));
    return x == static_cast<int>(x);
  });
}

}

PixelBounds ScanRings(const Rings& rings, FillRule rule, int width, int height,
                      std::vector<float>& coverage) {
  coverage.assign(static_cast<size_t>(width) * static_cast<size_t>(height),
                  0.0F);
  const std::vector<Edge> edges = BuildEdges(rings, height);
  if (edges.empty()) {
    return {};
  }
  RowAccumulator accumulator(width);
  std::vector<Crossing> active;
  size_t next = 0;
  const int first_row = static_cast<int>(
      std::clamp(edges.front().top, 0.0, static_cast<double>(height)));
  PixelBounds bounds{.left = width, .top = height, .right = 0, .bottom = 0};
  for (int row = first_row; row < height; ++row) {
    bool touched = false;
    for (int sub = 0; sub < kRasterSubScanlines; ++sub) {
      const double y = row + ((sub + 0.5) / kRasterSubScanlines);
      while (next < edges.size() && edges[next].top <= y) {
        const Edge& edge = edges[next++];
        active.push_back({.x = 0, .edge = &edge, .direction = edge.direction});
      }
      Advance(active, y);
      const double last_y = row + (1.0 - (0.5 / kRasterSubScanlines));
      const bool reuse = sub == 0 &&
                         (next == edges.size() || edges[next].top > last_y) &&
                         CanReuseCrossings(active, last_y, width);
      if (AccumulateSpans(active, rule, accumulator,
                          reuse ? kRasterSubScanlines : 1)) {
        touched = true;
      }
      if (reuse) {
        break;
      }
    }
    if (touched) {
      accumulator.Flush(std::span<float>(coverage).subspan(
                            static_cast<size_t>(row) * width, width),
                        row, bounds);
    }
    if (next >= edges.size() && active.empty()) {
      break;
    }
  }
  return bounds;
}

}
