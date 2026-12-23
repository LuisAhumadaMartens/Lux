#include "raster_scan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include "raster_geometry.h"

namespace umbra::theme {
namespace {

struct Edge {
  double top;
  double bottom;
  double x_at_top;
  double slope;
  int direction;
};

struct Crossing {
  double x;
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
      : width_(width), partial_(width + 2, 0.0F), runs_(width + 2, 0.0F) {}

  void Span(double from, double to) {
    from = std::clamp(from, 0.0, static_cast<double>(width_));
    to = std::clamp(to, 0.0, static_cast<double>(width_));
    if (to <= from) {
      return;
    }
    constexpr float kWeight = 1.0F / kRasterSubScanlines;
    const int first = static_cast<int>(std::floor(from));
    const int last = static_cast<int>(std::floor(to));
    if (first == last) {
      partial_[first] += static_cast<float>(to - from) * kWeight;
      return;
    }
    partial_[first] += static_cast<float>(first + 1 - from) * kWeight;
    partial_[last] += static_cast<float>(to - last) * kWeight;
    runs_[first + 1] += kWeight;
    runs_[last] -= kWeight;
  }

  void Flush(std::span<float> row) {
    float run = 0;
    for (size_t x = 0; x < row.size(); ++x) {
      run += runs_[x];
      row[x] = std::clamp(row[x] + partial_[x] + run, 0.0F, 1.0F);
    }
    std::ranges::fill(partial_, 0.0F);
    std::ranges::fill(runs_, 0.0F);
  }

 private:
  int width_;
  std::vector<float> partial_;
  std::vector<float> runs_;
};

void CollectCrossings(const std::vector<Edge>& edges,
                      std::vector<size_t>& active, double y,
                      std::vector<Crossing>& crossings) {
  crossings.clear();
  for (size_t i = 0; i < active.size();) {
    const Edge& edge = edges[active[i]];
    if (edge.bottom <= y) {
      active[i] = active.back();
      active.pop_back();
      continue;
    }
    crossings.push_back({.x = edge.x_at_top + ((y - edge.top) * edge.slope),
                         .direction = edge.direction});
    ++i;
  }
  std::ranges::sort(crossings, [](const Crossing& l, const Crossing& r) {
    return l.x < r.x;
  });
}

bool AccumulateSpans(const std::vector<Crossing>& crossings, FillRule rule,
                     RowAccumulator& accumulator) {
  bool touched = false;
  int winding = 0;
  for (size_t i = 0; i + 1 < crossings.size(); ++i) {
    bool inside = false;
    if (rule == FillRule::kNonZero) {
      winding += crossings[i].direction;
      inside = winding != 0;
    } else {
      ++winding;
      inside = (winding & 1) != 0;
    }
    if (inside) {
      accumulator.Span(crossings[i].x, crossings[i + 1].x);
      touched = true;
    }
  }
  return touched;
}

}

void ScanRings(const Rings& rings, FillRule rule, int width, int height,
               std::vector<float>& coverage) {
  coverage.assign(static_cast<size_t>(width) * static_cast<size_t>(height),
                  0.0F);
  const std::vector<Edge> edges = BuildEdges(rings, height);
  if (edges.empty()) {
    return;
  }
  RowAccumulator accumulator(width);
  std::vector<size_t> active;
  std::vector<Crossing> crossings;
  size_t next = 0;
  for (int row = 0; row < height; ++row) {
    bool touched = false;
    for (int sub = 0; sub < kRasterSubScanlines; ++sub) {
      const double y = row + ((sub + 0.5) / kRasterSubScanlines);
      while (next < edges.size() && edges[next].top <= y) {
        active.push_back(next++);
      }
      CollectCrossings(edges, active, y, crossings);
      if (crossings.size() >= 2 &&
          AccumulateSpans(crossings, rule, accumulator)) {
        touched = true;
      }
    }
    if (touched) {
      accumulator.Flush(std::span<float>(coverage).subspan(
          static_cast<size_t>(row) * width, width));
    }
    if (next >= edges.size() && active.empty()) {
      break;
    }
  }
}

}
