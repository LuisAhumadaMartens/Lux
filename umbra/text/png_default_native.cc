#include <cstdint>
#include <span>

#include "absl/status/statusor.h"
#include "umbra/text/png_decoder.h"

namespace umbra::text {

PngDecoder DefaultPngDecoder() {
  return [](std::span<const std::uint8_t> data) -> absl::StatusOr<PngImage> {
    return DecodePng(data);
  };
}

}
