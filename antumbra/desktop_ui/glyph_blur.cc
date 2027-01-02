#include "lux/desktop_ui/glyph_blur.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "lux/desktop_ui/font_face.h"

namespace lux::desktop_ui {
namespace {

constexpr float kReachInSigmas = 3.0F;
constexpr float kChannelMax = 255.0F;

std::vector<float> Kernel(float sigma, int reach) {
  std::vector<float> weights(static_cast<std::size_t>((2 * reach) + 1));
  float total = 0;
  for (int offset = -reach; offset <= reach; ++offset) {
    const double distance = static_cast<double>(offset) / sigma;
    const auto weight =
        static_cast<float>(std::exp(-0.5 * distance * distance));
    weights[static_cast<std::size_t>(offset + reach)] = weight;
    total += weight;
  }
  for (float& weight : weights) {
    weight /= total;
  }
  return weights;
}

std::size_t At(int column, int row, int width) {
  return (static_cast<std::size_t>(row) * static_cast<std::size_t>(width)) +
         static_cast<std::size_t>(column);
}

}

int GlyphBlurReach(float sigma) {
  if (!std::isfinite(sigma) || sigma <= 0) {
    return 0;
  }
  return static_cast<int>(
      std::ceil(std::min(sigma, kMaxGlyphBlurSigma) * kReachInSigmas));
}

GlyphBitmap BlurGlyph(const GlyphBitmap& bitmap, float sigma) {
  const int reach = GlyphBlurReach(sigma);
  if (reach == 0 || bitmap.width <= 0 || bitmap.height <= 0) {
    return bitmap;
  }
  const float clamped = std::min(sigma, kMaxGlyphBlurSigma);
  const std::vector<float> kernel = Kernel(clamped, reach);
  GlyphBitmap blurred;
  blurred.width = bitmap.width + (2 * reach);
  blurred.height = bitmap.height + (2 * reach);
  blurred.left = bitmap.left - reach;
  blurred.top = bitmap.top + reach;
  std::vector<float> across(static_cast<std::size_t>(blurred.width) *
                                static_cast<std::size_t>(bitmap.height),
                            0.0F);
  for (int row = 0; row < bitmap.height; ++row) {
    for (int column = 0; column < bitmap.width; ++column) {
      const float value =
          static_cast<float>(bitmap.pixels[At(column, row, bitmap.width)]);
      if (value == 0) {
        continue;
      }
      for (int offset = -reach; offset <= reach; ++offset) {
        across[At(column + reach + offset, row, blurred.width)] +=
            value * kernel[static_cast<std::size_t>(offset + reach)];
      }
    }
  }
  std::vector<float> down(static_cast<std::size_t>(blurred.width) *
                              static_cast<std::size_t>(blurred.height),
                          0.0F);
  for (int row = 0; row < bitmap.height; ++row) {
    for (int column = 0; column < blurred.width; ++column) {
      const float value = across[At(column, row, blurred.width)];
      if (value == 0) {
        continue;
      }
      for (int offset = -reach; offset <= reach; ++offset) {
        down[At(column, row + reach + offset, blurred.width)] +=
            value * kernel[static_cast<std::size_t>(offset + reach)];
      }
    }
  }
  blurred.pixels.resize(down.size());
  std::ranges::transform(down, blurred.pixels.begin(), [](float value) {
    return static_cast<std::uint8_t>(
        std::lround(std::clamp(value, 0.0F, kChannelMax)));
  });
  return blurred;
}

}
