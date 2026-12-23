#ifndef UMBRA_TEXT_VERTICAL_ORIENTATION_H_
#define UMBRA_TEXT_VERTICAL_ORIENTATION_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace umbra::text {

enum class VerticalOrientation : std::uint8_t {
  kRotated,
  kUpright,
  kTransformedUpright,
  kTransformedRotated,
};

struct OrientedRun {
  std::size_t offset = 0;
  std::size_t length = 0;
  bool upright = false;
  friend bool operator==(const OrientedRun&, const OrientedRun&) = default;
};

VerticalOrientation VerticalOrientationOf(char32_t code_point);

std::vector<OrientedRun> SegmentVerticalOrientation(std::string_view utf8);

namespace internal {

struct VerticalOrientationRange {
  char32_t first;
  char32_t last;
  VerticalOrientation value;
};

std::span<const VerticalOrientationRange> VerticalOrientationRanges();

}

}

#endif
