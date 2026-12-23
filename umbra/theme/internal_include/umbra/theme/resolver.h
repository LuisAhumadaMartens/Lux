#ifndef UMBRA_THEME_RESOLVER_H_
#define UMBRA_THEME_RESOLVER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct Contexts {
  std::string scheme = "dark";
  bool high_contrast = false;
  std::string density = "desktop";
  bool reduced_motion = false;
  bool hdr = false;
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

struct ResolvedFilterStack {
  penumbra::VideoFilterStack filter;
  std::optional<double> blur_radius_px;
};

[[nodiscard]] penumbra::VideoColour ToVideoColour(const Rgba& colour,
                                                  Palette palette);

struct ResolvedTheme {
  std::string id;
  Palette palette = Palette::kSrgb;
  Contexts contexts;
  std::map<std::string, std::string> options;
  std::map<std::string, ResolvedToken> tokens;
  std::map<std::string, base::JsonValue> settings;
  std::map<std::string, ResolvedFilterStack> filters;
  std::shared_ptr<const std::map<std::string, SvgIcon>> icons;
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

 private:
  explicit ThemeResolver(std::shared_ptr<const ThemeData> data)
      : data_(std::move(data)) {}

  std::shared_ptr<const ThemeData> data_;
  std::shared_ptr<const ResolvedTheme> current_;
};

}

#endif
