#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_target.h"
#include "umbra/text/png_decoder.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  umbra::text::PngLimits limits;
  limits.max_width = 512;
  limits.max_height = 512;
  limits.max_pixels = 65536;
  static_cast<void>(umbra::text::DecodePng(
      std::span<const std::uint8_t>(data, size), limits));
  return 0;
}
