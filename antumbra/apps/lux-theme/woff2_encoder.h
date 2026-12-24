#ifndef LUX_THEME_TOOL_WOFF2_ENCODER_H_
#define LUX_THEME_TOOL_WOFF2_ENCODER_H_

#include <optional>
#include <string>
#include <string_view>

namespace lux::theme_tool {

[[nodiscard]] std::optional<std::string> EncodeWoff2(std::string_view sfnt);

}

#endif
