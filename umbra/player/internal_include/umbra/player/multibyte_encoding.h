#ifndef UMBRA_PLAYER_MULTIBYTE_ENCODING_H_
#define UMBRA_PLAYER_MULTIBYTE_ENCODING_H_

#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/subtitle_charset.h"

namespace umbra::player::internal {

struct MultibyteDetection {
  std::string utf8;
  std::string_view name;
  double confidence;
};

std::optional<penumbra::SubtitleCharset> FindMultibyteEncoding(
    std::string_view canonical_name);

std::string_view MultibyteEncodingName(penumbra::SubtitleCharset encoding);

std::optional<MultibyteDetection> DetectMultibyteEncoding(
    const penumbra::SubtitleCharsetConverter& converter, std::string_view bytes,
    std::optional<penumbra::SubtitleCharset> preferred);

}

#endif
