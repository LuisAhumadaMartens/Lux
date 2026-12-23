#ifndef UMBRA_THEME_FEED_H_
#define UMBRA_THEME_FEED_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

inline constexpr int kProjectionSchema = 1;

enum class ThemeSection : std::uint8_t {
  kPalette,
  kTokens,
  kIcons,
  kAnimations,
  kSurfaces
};

inline constexpr size_t kThemeSectionCount = 5;

inline constexpr std::array<ThemeSection, kThemeSectionCount> kThemeSections = {
    ThemeSection::kPalette, ThemeSection::kTokens, ThemeSection::kIcons,
    ThemeSection::kAnimations, ThemeSection::kSurfaces};

using SectionBodies = std::array<std::string, kThemeSectionCount>;

[[nodiscard]] std::string_view ThemeSectionName(ThemeSection section);

[[nodiscard]] std::string_view PaletteIdentifier(Palette palette);

[[nodiscard]] inline std::string WrapSection(std::uint64_t version,
                                             std::string_view body) {
  std::string text = "{\"version\":" + std::to_string(version) +
                     ",\"schema\":" + std::to_string(kProjectionSchema);
  if (body.size() > 2) {
    text.push_back(',');
    text.append(body.substr(1));
  } else {
    text.push_back('}');
  }
  return text;
}

struct FeedContexts {
  bool high_contrast = false;
  bool reduced_motion = false;

  friend bool operator==(const FeedContexts&, const FeedContexts&) = default;
};

class ThemeFeed {
 public:
  ThemeFeed() = default;
  ThemeFeed(const ThemeFeed&) = delete;
  ThemeFeed& operator=(const ThemeFeed&) = delete;
  virtual ~ThemeFeed() = default;

  virtual bool SelectPalette(Palette palette,
                             std::vector<Diagnostic>& diagnostics) = 0;

  virtual bool SelectContexts(const FeedContexts& contexts,
                              std::vector<Diagnostic>& diagnostics) = 0;

  [[nodiscard]] virtual const SectionBodies& Bodies() const = 0;

  [[nodiscard]] virtual const LayoutSet& Layouts() const = 0;
};

}

#endif
