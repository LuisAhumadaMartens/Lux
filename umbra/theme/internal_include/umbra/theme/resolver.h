#ifndef UMBRA_THEME_RESOLVER_H_
#define UMBRA_THEME_RESOLVER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"
#include "umbra/theme/video_filter.h"

namespace umbra::theme {

struct Selection {
  Contexts contexts;
  std::vector<std::string> options;
  std::map<std::string, std::string> token_overrides;
  Palette palette = Palette::kSrgb;
};

struct ResolvedToken {
  std::string type;
  base::JsonValue value;
  std::vector<Rgba> colours;
};

enum class SurfaceKind { kNone, kSolid, kScrim, kGlass };

struct ResolvedSurface {
  SurfaceKind kind = SurfaceKind::kNone;
  std::optional<Rgba> colour;
  std::optional<Rgba> tint;
  std::optional<Rgba> fallback;
  std::string filter;
  std::string decoration;
};

[[nodiscard]] PortFilterStack ToVideoFilterStack(
    const ResolvedFilterStack& stack, Palette palette);

struct ThemeStatistics {
  std::string surface;
  bool in_settings = false;
  friend bool operator==(const ThemeStatistics&,
                         const ThemeStatistics&) = default;
};

struct ThemeCardStyles {
  std::string settings_menu;
  std::string error;
  std::string notice;
  std::string reconnecting;
  std::string end_card;
};

struct ResolvedTheme {
  std::string id;
  Palette palette = Palette::kSrgb;
  Contexts contexts;
  std::map<std::string, std::string> options;
  std::map<std::string, ResolvedToken> tokens;
  std::map<std::string, base::JsonValue> settings;
  ThemeCardStyles card_styles;
  ThemeStatistics statistics;
  bool detailed = false;
  bool themed_reconnecting = false;
  std::map<std::string, ResolvedAnimation> animations;
  std::vector<std::string> animated_slots;
  std::vector<std::string> reduced_animation_slots;
  std::map<std::string, ResolvedFilterStack> filters;
  std::map<std::string, ResolvedSurface> surfaces;
  std::shared_ptr<const std::map<std::string, SvgIcon>> icons;
  std::shared_ptr<const std::map<std::string, SvgIcon>> decorations;
};

struct ThemeData;

class ThemeResolver {
 public:
  [[nodiscard]] static std::unique_ptr<ThemeResolver> Create(
      ThemeFiles files, const Contract& contract,
      std::vector<Diagnostic>& diagnostics);

  [[nodiscard]] std::shared_ptr<const ResolvedTheme> Resolve(
      const Selection& selection, std::vector<Diagnostic>& diagnostics) const;

  bool Select(const Selection& selection, std::vector<Diagnostic>& diagnostics);

  [[nodiscard]] std::shared_ptr<const ResolvedTheme> Current() const {
    return current_;
  }

  [[nodiscard]] ThemeFonts LoadFonts(
      const FontSanitiser* sanitiser,
      std::vector<Diagnostic>& diagnostics) const;

  [[nodiscard]] const LayoutSet& Layouts() const;

  [[nodiscard]] OptionDeclarations Options() const;

  [[nodiscard]] const std::vector<std::string>& Schemes() const;

  [[nodiscard]] std::vector<std::string> Densities() const;

 private:
  explicit ThemeResolver(std::shared_ptr<const ThemeData> data)
      : data_(std::move(data)) {}

  std::shared_ptr<const ThemeData> data_;
  std::shared_ptr<const ResolvedTheme> current_;
};

}

#endif
