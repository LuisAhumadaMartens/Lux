#ifndef PENUMBRA_INTERFACE_VIDEO_FILTER_H_
#define PENUMBRA_INTERFACE_VIDEO_FILTER_H_

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "penumbra/interface/port_types.h"

namespace penumbra {

struct VideoFilterPixel {
  float red = 0.0F;
  float green = 0.0F;
  float blue = 0.0F;
  float alpha = 1.0F;
};

struct VideoFilterPosition {
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t width = 1;
  uint32_t height = 1;
};

inline constexpr uint32_t kVideoFilterNoiseTile = 64;

[[nodiscard]] inline float VideoFilterNoiseSample(uint32_t x, uint32_t y) {
  uint32_t hash = ((x % kVideoFilterNoiseTile) * 0x9E3779B1U) +
                  ((y % kVideoFilterNoiseTile) * 0x85EBCA77U);
  hash ^= hash >> 15U;
  hash *= 0x2C1B3C6DU;
  hash ^= hash >> 12U;
  hash *= 0x297A2D39U;
  hash ^= hash >> 15U;
  return static_cast<float>(hash >> 24U) / 255.0F;
}

[[nodiscard]] inline float VideoFilterVignetteRamp(
    const VideoFilterPosition& at) {
  const float u =
      (((static_cast<float>(at.x) + 0.5F) / static_cast<float>(at.width)) *
       2.0F) -
      1.0F;
  const float v =
      (((static_cast<float>(at.y) + 0.5F) / static_cast<float>(at.height)) *
       2.0F) -
      1.0F;
  const float radius = std::sqrt(((u * u) + (v * v)) / 2.0F);
  return std::clamp((radius - 0.5F) * 2.0F, 0.0F, 1.0F);
}

namespace video_filter_internal {

[[nodiscard]] inline VideoFilterPixel Clamped(float red, float green,
                                              float blue, float alpha) {
  return {.red = std::clamp(red, 0.0F, 1.0F),
          .green = std::clamp(green, 0.0F, 1.0F),
          .blue = std::clamp(blue, 0.0F, 1.0F),
          .alpha = std::clamp(alpha, 0.0F, 1.0F)};
}

[[nodiscard]] inline VideoFilterPixel Over(const VideoFilterPixel& under,
                                           float red, float green, float blue,
                                           float coverage) {
  const float kept = under.alpha * (1.0F - coverage);
  const float alpha = coverage + kept;
  if (alpha <= 0.0F) {
    return under;
  }
  return Clamped(((red * coverage) + (under.red * kept)) / alpha,
                 ((green * coverage) + (under.green * kept)) / alpha,
                 ((blue * coverage) + (under.blue * kept)) / alpha, alpha);
}

[[nodiscard]] inline VideoFilterPixel Apply(
    const VideoFilterOperation& operation, const VideoFilterPixel& pixel,
    const VideoFilterPosition& at) {
  const float amount = operation.amount;
  const auto [red, green, blue, alpha] = pixel;
  switch (operation.kind) {
    case VideoFilterKind::kBrightness:
      return Clamped(red * amount, green * amount, blue * amount, alpha);
    case VideoFilterKind::kContrast: {
      const float offset = 0.5F - (0.5F * amount);
      return Clamped((red * amount) + offset, (green * amount) + offset,
                     (blue * amount) + offset, alpha);
    }
    case VideoFilterKind::kSaturate: {
      const float grey = (0.213F * red) + (0.715F * green) + (0.072F * blue);
      return Clamped(grey + ((red - grey) * amount),
                     grey + ((green - grey) * amount),
                     grey + ((blue - grey) * amount), alpha);
    }
    case VideoFilterKind::kTint:
      return Over(pixel, static_cast<float>(operation.colour.red) / 255.0F,
                  static_cast<float>(operation.colour.green) / 255.0F,
                  static_cast<float>(operation.colour.blue) / 255.0F,
                  amount * static_cast<float>(operation.colour.alpha) / 255.0F);
    case VideoFilterKind::kOpacity:
      return Clamped(red, green, blue, alpha * amount);
    case VideoFilterKind::kVignette:
      return Over(pixel, 0.0F, 0.0F, 0.0F,
                  amount * VideoFilterVignetteRamp(at));
    case VideoFilterKind::kNoise: {
      const float offset =
          amount * ((2.0F * VideoFilterNoiseSample(at.x, at.y)) - 1.0F);
      return Clamped(red + offset, green + offset, blue + offset, alpha);
    }
  }
  return pixel;
}

}

[[nodiscard]] inline VideoFilterPixel ApplyVideoFilter(
    const VideoFilterStack& stack, VideoFilterPixel pixel,
    const VideoFilterPosition& at) {
  const uint8_t count =
      std::min(stack.operation_count, kMaxVideoFilterOperations);
  for (uint8_t index = 0; index < count; ++index) {
    pixel = video_filter_internal::Apply(stack.operations.at(index), pixel, at);
  }
  return pixel;
}

}

#endif
