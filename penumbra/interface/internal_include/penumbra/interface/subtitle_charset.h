#ifndef PENUMBRA_INTERFACE_SUBTITLE_CHARSET_H_
#define PENUMBRA_INTERFACE_SUBTITLE_CHARSET_H_

#include <optional>
#include <string>
#include <string_view>

namespace penumbra {

enum class SubtitleCharset { kShiftJis, kGb18030 };

[[nodiscard]] std::optional<std::string> DecodeSubtitleCharset(
    SubtitleCharset encoding, std::string_view bytes);

}

#endif
