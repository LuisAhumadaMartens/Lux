#ifndef UMBRA_THEME_FONT_ORDER_H_
#define UMBRA_THEME_FONT_ORDER_H_

#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::theme {

enum class FontSource { kBundled, kInherited, kSystem };

struct FontChoice {
  FontSource source = FontSource::kSystem;
  std::string key;

  friend bool operator==(const FontChoice&, const FontChoice&) = default;
};

inline constexpr std::string_view kInheritedFontKeyword = "inherit";
inline constexpr std::string_view kSystemFontKeyword = "system";

[[nodiscard]] std::optional<std::string> FontFamilyListProblem(
    std::span<const std::string> entries,
    const std::set<std::string>& bundled_keys);

[[nodiscard]] std::vector<FontChoice> ResolveFontOrder(
    std::span<const std::string> entries,
    const std::set<std::string>& accepted_bundled_keys);

}

#endif
