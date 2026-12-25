#ifndef UMBRA_THEME_SEMANTIC_VERSION_H_
#define UMBRA_THEME_SEMANTIC_VERSION_H_

#include <compare>
#include <string_view>

namespace umbra::theme {

[[nodiscard]] std::strong_ordering CompareSemanticVersions(
    std::string_view left, std::string_view right);

}

#endif
