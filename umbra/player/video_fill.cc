#include "umbra/player/video_fill.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "penumbra/interface/port_types.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {
namespace {

constexpr std::size_t kRgbDigits = 6;
constexpr std::size_t kRgbaDigits = 8;
constexpr int kHexBase = 16;
constexpr int kLetterOffset = 10;

std::optional<int> HexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + kLetterOffset;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + kLetterOffset;
  }
  return std::nullopt;
}

std::optional<std::uint8_t> HexByte(std::string_view digits) {
  const std::optional<int> high = HexValue(digits[0]);
  const std::optional<int> low = HexValue(digits[1]);
  if (!high.has_value() || !low.has_value()) {
    return std::nullopt;
  }
  return static_cast<std::uint8_t>((*high * kHexBase) + *low);
}

}

std::optional<penumbra::VideoColour> ParseHexColour(std::string_view text) {
  if (text.empty() || text.front() != '#') {
    return std::nullopt;
  }
  text.remove_prefix(1);
  if (text.size() != kRgbDigits && text.size() != kRgbaDigits) {
    return std::nullopt;
  }
  const std::optional<std::uint8_t> red = HexByte(text.substr(0, 2));
  const std::optional<std::uint8_t> green = HexByte(text.substr(2, 2));
  const std::optional<std::uint8_t> blue = HexByte(text.substr(4, 2));
  if (!red.has_value() || !green.has_value() || !blue.has_value()) {
    return std::nullopt;
  }
  penumbra::VideoColour colour{
      .red = *red, .green = *green, .blue = *blue, .alpha = 255};
  if (text.size() == kRgbaDigits) {
    const std::optional<std::uint8_t> alpha = HexByte(text.substr(6, 2));
    if (!alpha.has_value()) {
      return std::nullopt;
    }
    colour.alpha = *alpha;
  }
  return colour;
}

penumbra::VideoFill ResolveVideoFill(settings::UiVideoFillMode mode,
                                     std::string_view colour,
                                     std::string_view filter,
                                     const ThemePaint& paint) {
  penumbra::VideoFill fill;
  fill.mode = mode == settings::UiVideoFillMode::kAmbient
                  ? penumbra::VideoFillMode::kAmbient
                  : penumbra::VideoFillMode::kSolid;
  if (colour.size() >= 2 && colour.front() == '{' && colour.back() == '}') {
    const auto found = paint.colours.find(colour.substr(1, colour.size() - 2));
    if (found != paint.colours.end()) {
      fill.colour = found->second;
    }
  } else if (const std::optional<penumbra::VideoColour> parsed =
                 ParseHexColour(colour);
             parsed.has_value()) {
    fill.colour = *parsed;
  }
  if (fill.mode == penumbra::VideoFillMode::kAmbient && !filter.empty()) {
    const auto found = paint.ambient_filters.find(filter);
    if (found != paint.ambient_filters.end()) {
      fill.filter = found->second;
    } else {
      fill.mode = penumbra::VideoFillMode::kSolid;
    }
  }
  return fill;
}

}
