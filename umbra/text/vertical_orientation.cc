#include "umbra/text/vertical_orientation.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <vector>

namespace umbra::text {
namespace {

constexpr char32_t kInvalid = 0x110000;

struct Decoded {
  char32_t code_point;
  std::size_t length;
};

bool IsContinuation(std::string_view text, std::size_t index) {
  return index < text.size() &&
         (static_cast<unsigned char>(text[index]) & 0xC0U) == 0x80U;
}

Decoded DecodeAt(std::string_view text, std::size_t offset) {
  const auto lead = static_cast<unsigned char>(text[offset]);
  if (lead < 0x80U) {
    return {.code_point = lead, .length = 1};
  }
  std::size_t length = 0;
  char32_t code_point = 0;
  char32_t minimum = 0;
  if (lead >= 0xC2U && lead <= 0xDFU) {
    length = 2;
    code_point = lead & 0x1FU;
    minimum = 0x80;
  } else if (lead >= 0xE0U && lead <= 0xEFU) {
    length = 3;
    code_point = lead & 0x0FU;
    minimum = 0x800;
  } else if (lead >= 0xF0U && lead <= 0xF4U) {
    length = 4;
    code_point = lead & 0x07U;
    minimum = 0x10000;
  } else {
    return {.code_point = kInvalid, .length = 1};
  }
  for (std::size_t index = 1; index < length; ++index) {
    if (!IsContinuation(text, offset + index)) {
      return {.code_point = kInvalid, .length = index};
    }
    code_point = (code_point << 6) |
                 (static_cast<unsigned char>(text[offset + index]) & 0x3FU);
  }
  if (code_point < minimum || code_point > 0x10FFFF ||
      (code_point >= 0xD800 && code_point <= 0xDFFF)) {
    return {.code_point = kInvalid, .length = length};
  }
  return {.code_point = code_point, .length = length};
}

bool InheritsOrientation(char32_t code_point) {
  return (code_point >= 0x0300 && code_point <= 0x036F) ||
         code_point == 0x200C || code_point == 0x200D ||
         (code_point >= 0xFE00 && code_point <= 0xFE0F) ||
         (code_point >= 0xFE20 && code_point <= 0xFE2F) ||
         (code_point >= 0xE0100 && code_point <= 0xE01EF);
}

bool IsUpright(VerticalOrientation value) {
  return value == VerticalOrientation::kUpright ||
         value == VerticalOrientation::kTransformedUpright;
}

}

VerticalOrientation VerticalOrientationOf(char32_t code_point) {
  const auto ranges = internal::VerticalOrientationRanges();
  const auto found = std::ranges::upper_bound(
      ranges, code_point, {}, &internal::VerticalOrientationRange::first);
  if (found == ranges.begin()) {
    return VerticalOrientation::kRotated;
  }
  const internal::VerticalOrientationRange& range = *(found - 1);
  return code_point <= range.last ? range.value : VerticalOrientation::kRotated;
}

std::vector<OrientedRun> SegmentVerticalOrientation(std::string_view utf8) {
  std::vector<OrientedRun> runs;
  bool upright = false;
  for (std::size_t offset = 0; offset < utf8.size();) {
    const Decoded decoded = DecodeAt(utf8, offset);
    const bool inherit =
        !runs.empty() && InheritsOrientation(decoded.code_point);
    if (!inherit) {
      upright = IsUpright(VerticalOrientationOf(decoded.code_point));
    }
    if (runs.empty() || runs.back().upright != upright) {
      runs.push_back({.offset = offset, .length = 0, .upright = upright});
    }
    runs.back().length += decoded.length;
    offset += decoded.length;
  }
  return runs;
}

}
