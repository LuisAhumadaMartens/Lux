#ifndef UMBRA_THEME_RESOLVER_H_
#define UMBRA_THEME_RESOLVER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "penumbra/interface/port_types.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct Contexts {
  std::string scheme = "dark";
  bool high_contrast = false;
  std::string density = "desktop";
  bool reduced_motion = false;
  bool hdr = false;
  friend bool operator==(const Contexts&, const Contexts&) = default;
};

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

struct ResolvedFilterOperation {
  std::string op;
  std::map<std::string, double> parameters;
  std::map<std::string, Rgba> colours;
};

struct ResolvedFilterStack {
  std::string effect;
  std::map<std::string, double> effect_parameters;
  std::vector<ResolvedFilterOperation> operations;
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

struct PortFilterStack {
  penumbra::VideoFilterStack filter;
  std::optional<double> blur_radius_px;
};

[[nodiscard]] penumbra::VideoColour ToVideoColour(const Rgba& colour,
                                                  Palette palette);

[[nodiscard]] PortFilterStack ToVideoFilterStack(
    const ResolvedFilterStack& stack, Palette palette);

struct ResolvedTheme {
  std::string id;
  Palette palette = Palette::kSrgb;
  Contexts contexts;
  std::map<std::string, std::string> options;
  std::map<std::string, ResolvedToken> tokens;
  std::map<std::string, base::JsonValue> settings;
  std::map<std::string, ResolvedAnimation> animations;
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

  [[nodiscard]] const LayoutSet& Layouts() const;

  [[nodiscard]] const std::vector<std::string>& Schemes() const;

 private:
  explicit ThemeResolver(std::shared_ptr<const ThemeData> data)
      : data_(std::move(data)) {}

  std::shared_ptr<const ThemeData> data_;
  std::shared_ptr<const ResolvedTheme> current_;
};

}

#endif
