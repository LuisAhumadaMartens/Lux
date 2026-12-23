#ifndef LUX_THEME_TOOL_FONT_SUBSETTER_H_
#define LUX_THEME_TOOL_FONT_SUBSETTER_H_

#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/theme_fonts.h"

namespace lux::theme_tool {

umbra::theme::FontSubsetOutcome SubsetFont(
    std::string_view sfnt, const umbra::theme::FontSubsetRequest& request);

std::vector<std::string> ReservedFontNames(std::string_view copyright_text);

}

#endif
