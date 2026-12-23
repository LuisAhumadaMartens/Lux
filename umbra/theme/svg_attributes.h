#ifndef UMBRA_THEME_SVG_ATTRIBUTES_H_
#define UMBRA_THEME_SVG_ATTRIBUTES_H_

#include <string_view>

#include "absl/status/status.h"

namespace umbra::theme {

bool IsSvgShape(std::string_view element);
bool IsSvgGradient(std::string_view element);
bool IsSvgChild(std::string_view parent, std::string_view child);
absl::Status CheckSvgAttribute(std::string_view element, std::string_view name,
                               std::string_view value);

}

#endif
