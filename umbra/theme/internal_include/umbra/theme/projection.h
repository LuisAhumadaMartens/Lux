#ifndef UMBRA_THEME_PROJECTION_H_
#define UMBRA_THEME_PROJECTION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/resolver.h"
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

[[nodiscard]] std::string ProjectSection(const ResolvedTheme& theme,
                                         ThemeSection section);

[[nodiscard]] SectionBodies ProjectTheme(const ResolvedTheme& theme);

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

class ThemeFeed {
 public:
  ThemeFeed() = default;
  ThemeFeed(const ThemeFeed&) = delete;
  ThemeFeed& operator=(const ThemeFeed&) = delete;
  virtual ~ThemeFeed() = default;

  virtual bool Select(Palette palette, const Contexts& contexts,
                      std::vector<Diagnostic>& diagnostics) = 0;

  [[nodiscard]] virtual std::shared_ptr<const ThemeLayout> SelectLayout(
      std::string_view layout_class, std::string_view requested,
      std::vector<Diagnostic>& diagnostics) = 0;

  [[nodiscard]] virtual const Contexts& DefaultContexts() const = 0;

  [[nodiscard]] virtual const SectionBodies& Bodies() const = 0;

  [[nodiscard]] virtual std::shared_ptr<const ResolvedTheme> Current()
      const = 0;
};

[[nodiscard]] std::unique_ptr<ThemeFeed> MakeThemeFeed(
    std::unique_ptr<ThemeResolver> resolver, Selection selection,
    std::vector<Diagnostic>& diagnostics);

}

#endif
