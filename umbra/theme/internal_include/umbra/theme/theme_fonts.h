#ifndef UMBRA_THEME_THEME_FONTS_H_
#define UMBRA_THEME_THEME_FONTS_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct ThemeFontFace {
  std::string file;
  int32_t weight_low = 400;
  int32_t weight_high = 400;
  bool italic = false;
  std::string bytes;
};

struct ThemeFontFamily {
  std::string key;
  std::string family;
  std::string licence;
  std::vector<ThemeFontFace> faces;
};

struct ThemeFonts {
  std::vector<ThemeFontFamily> families;

  [[nodiscard]] std::set<std::string> Keys() const;
};

using Woff2Encoder =
    std::function<std::optional<std::string>(std::string_view sfnt)>;

struct CodepointRange {
  uint32_t first = 0;
  uint32_t last = 0;
};

struct FontSubsetRequest {
  std::vector<CodepointRange> ranges;
  std::vector<std::string> features;
  std::string licence_text;
};

struct FontSubsetOutcome {
  bool ok = false;
  std::string bytes;
  std::string message;
  std::vector<std::string> reserved_names;
};

using FontSubsetter = std::function<FontSubsetOutcome(
    std::string_view sfnt, const FontSubsetRequest& request)>;

inline constexpr std::string_view kAlwaysKeptFeature = "tnum";

[[nodiscard]] std::vector<CodepointRange> DefaultSubsetRanges();

[[nodiscard]] ThemeFonts LoadThemeFonts(const ThemeFiles& files,
                                        const FontSanitiser* sanitiser,
                                        std::vector<Diagnostic>& diagnostics);

[[nodiscard]] ThemeFonts StoredThemeFonts(const ThemeFiles& files);

bool RewriteThemeFonts(ThemeFiles& files, const FontSanitiser& sanitiser,
                       FontMode mode, const Woff2Encoder& encoder,
                       const FontSubsetter& subsetter,
                       std::vector<Diagnostic>& diagnostics);

}

#endif
