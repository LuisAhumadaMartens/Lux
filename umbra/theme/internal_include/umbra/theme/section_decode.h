#ifndef UMBRA_THEME_SECTION_DECODE_H_
#define UMBRA_THEME_SECTION_DECODE_H_

#include <map>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

using TokenMap = std::map<std::string, ResolvedToken>;
using IconMap = std::map<std::string, SvgIcon>;

[[nodiscard]] absl::StatusOr<std::string> DecodeThemeId(
    std::string_view palette_body);

[[nodiscard]] absl::StatusOr<TokenMap> DecodeTokensSection(
    std::string_view body);

[[nodiscard]] absl::StatusOr<IconMap> DecodeIconsSection(std::string_view body);

[[nodiscard]] absl::StatusOr<IconMap> DecodeDecorationsSection(
    std::string_view body);

using AnimationMap = std::map<std::string, ResolvedAnimation>;

[[nodiscard]] absl::StatusOr<AnimationMap> DecodeAnimationsSection(
    std::string_view body);

}

#endif
