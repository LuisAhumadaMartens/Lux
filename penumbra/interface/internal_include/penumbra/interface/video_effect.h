#ifndef PENUMBRA_INTERFACE_VIDEO_EFFECT_H_
#define PENUMBRA_INTERFACE_VIDEO_EFFECT_H_

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace penumbra {

inline constexpr size_t kMaxVideoEffectNameLength = 128;
inline constexpr size_t kMinVideoEffectNameSegments = 3;
inline constexpr size_t kMaxVideoEffectNameSegments = 8;
inline constexpr size_t kMaxVideoEffectParameterNameLength = 32;

namespace video_effect_internal {

[[nodiscard]] constexpr bool IsLowerAlpha(char value) {
  return value >= 'a' && value <= 'z';
}

[[nodiscard]] constexpr bool IsLowerAlphanumeric(char value) {
  return IsLowerAlpha(value) || (value >= '0' && value <= '9');
}

}

[[nodiscard]] constexpr bool IsVideoEffectName(std::string_view text) {
  if (text.size() > kMaxVideoEffectNameLength) {
    return false;
  }
  size_t segments = 0;
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = std::min(text.find('.', start), text.size());
    const std::string_view segment = text.substr(start, end - start);
    if (segment.empty() ||
        !video_effect_internal::IsLowerAlpha(segment.front())) {
      return false;
    }
    const bool allow_underscore = segments != 0;
    for (const char value : segment) {
      const bool underscore = allow_underscore && value == '_';
      if (!video_effect_internal::IsLowerAlphanumeric(value) && !underscore) {
        return false;
      }
    }
    ++segments;
    start = end + 1;
  }
  return segments >= kMinVideoEffectNameSegments &&
         segments <= kMaxVideoEffectNameSegments;
}

[[nodiscard]] constexpr bool IsVideoEffectParameterName(std::string_view text) {
  if (text.empty() || text.size() > kMaxVideoEffectParameterNameLength ||
      !video_effect_internal::IsLowerAlpha(text.front())) {
    return false;
  }
  return std::ranges::all_of(text, [](char value) {
    return video_effect_internal::IsLowerAlphanumeric(value) || value == '_';
  });
}

}

#endif
