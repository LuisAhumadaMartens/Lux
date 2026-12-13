#ifndef UMBRA_TEXT_PNG_DECODER_H_
#define UMBRA_TEXT_PNG_DECODER_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "absl/status/statusor.h"

namespace umbra::text {

struct PngImage {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgba;
};

struct PngLimits {
  std::uint32_t max_width = 8192;
  std::uint32_t max_height = 8192;
  std::size_t max_pixels = 8388608;
};

[[nodiscard]] absl::StatusOr<PngImage> DecodePng(
    std::span<const std::uint8_t> data, const PngLimits& limits = {});

using PngDecoder =
    absl::StatusOr<PngImage> (*)(std::span<const std::uint8_t> data);

[[nodiscard]] PngDecoder DefaultPngDecoder();

}

#endif
