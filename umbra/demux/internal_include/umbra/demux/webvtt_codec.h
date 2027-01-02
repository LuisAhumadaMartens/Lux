#ifndef UMBRA_DEMUX_WEBVTT_CODEC_H_
#define UMBRA_DEMUX_WEBVTT_CODEC_H_

#include <string_view>

namespace umbra::demux {

inline constexpr std::string_view kWebVttCodec = "webvtt";
inline constexpr std::string_view kWebVttCaptionsCodec = "webvtt/captions";
inline constexpr std::string_view kWebVttDescriptionsCodec =
    "webvtt/descriptions";
inline constexpr std::string_view kWebVttMetadataCodec = "webvtt/metadata";

[[nodiscard]] constexpr bool IsWebVttCodec(std::string_view codec_string) {
  return codec_string == kWebVttCodec || codec_string == kWebVttCaptionsCodec ||
         codec_string == kWebVttDescriptionsCodec ||
         codec_string == kWebVttMetadataCodec;
}

}

#endif
