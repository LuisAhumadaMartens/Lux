#ifndef UMBRA_THEME_FONT_SPDX_H_
#define UMBRA_THEME_FONT_SPDX_H_

#include <string_view>

namespace umbra::theme {

[[nodiscard]] bool IsSpdxExpression(std::string_view text);

}

#endif
