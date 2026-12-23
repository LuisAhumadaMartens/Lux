#ifndef UMBRA_THEME_FONT_SFNT_H_
#define UMBRA_THEME_FONT_SFNT_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace umbra::theme {

enum class FontFormat { kSfnt, kWoff2 };

struct FontDirectory {
  FontFormat format = FontFormat::kSfnt;
  size_t unpacked_bytes = 0;
  std::vector<std::string> tags;
};

[[nodiscard]] std::optional<FontDirectory> ReadFontDirectory(
    std::string_view bytes);

[[nodiscard]] std::optional<std::string_view> FindSfntTable(
    std::string_view sfnt, std::string_view tag);
[[nodiscard]] std::optional<uint16_t> SfntGlyphCount(std::string_view sfnt);
[[nodiscard]] std::optional<uint16_t> SfntEmbeddingFlags(std::string_view sfnt);
[[nodiscard]] std::optional<bool> SfntHasGlyphInstructions(
    std::string_view sfnt);
[[nodiscard]] std::optional<std::string> StripGlyphInstructions(
    std::string_view sfnt);

[[nodiscard]] std::string BuildSfnt(
    uint32_t version,
    const std::vector<std::pair<std::string, std::string>>& tables);

}

#endif
