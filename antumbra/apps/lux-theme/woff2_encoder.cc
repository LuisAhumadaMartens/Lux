#include "woff2_encoder.h"

#include <woff2/encode.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace lux::theme_tool {

std::optional<std::string> EncodeWoff2(std::string_view sfnt) {
  const auto* data = reinterpret_cast<const uint8_t*>(sfnt.data());
  size_t length = woff2::MaxWOFF2CompressedSize(data, sfnt.size());
  std::string result(length, '\0');
  if (!woff2::ConvertTTFToWOFF2(data, sfnt.size(),
                                reinterpret_cast<uint8_t*>(result.data()),
                                &length)) {
    return std::nullopt;
  }
  result.resize(length);
  return result;
}

}
