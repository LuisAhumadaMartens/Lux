#ifndef PENUMBRA_SUBTITLE_CHARSET_NATIVE_CONVERTER_H_
#define PENUMBRA_SUBTITLE_CHARSET_NATIVE_CONVERTER_H_

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output);

}

#endif
