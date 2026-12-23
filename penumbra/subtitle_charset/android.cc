#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset,
                                                std::string_view,
                                                std::span<char>) {
  return std::nullopt;
}

}
