#ifndef UMBRA_TEXT_CAPTION_STYLE_H_
#define UMBRA_TEXT_CAPTION_STYLE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "umbra/settings/store.h"

namespace umbra::text {

inline constexpr std::size_t kCaptionStyleMaxBytes = 65536;
inline constexpr std::size_t kCaptionStyleMaxRegistered = 64;
inline constexpr std::size_t kCaptionStyleMaxDiagnostics = 32;
inline constexpr double kCaptionStyleMaxOutlineWidth = 0.25;
inline constexpr double kCaptionStyleMaxShadowOffset = 0.5;
inline constexpr double kCaptionStyleMaxShadowBlur = 1.0;
inline constexpr std::size_t kCaptionStyleMaxShadows = 3;
inline constexpr double kCaptionStyleMaxPadding = 1.0;
inline constexpr double kCaptionStyleMaxRadius = 1.0;
inline constexpr std::string_view kBundledCaptionStyleId =
    "cat.lux.captions.default";
inline constexpr std::string_view kSoftCaptionStyleId = "cat.lux.captions.soft";

struct CaptionRgba {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  std::uint8_t alpha = 0;

  friend bool operator==(const CaptionRgba&, const CaptionRgba&) = default;
};

struct CaptionOutline {
  CaptionRgba colour;
  double width = 0.0;

  friend bool operator==(const CaptionOutline&,
                         const CaptionOutline&) = default;
};

struct CaptionShadow {
  CaptionRgba colour;
  double x = 0.0;
  double y = 0.0;
  double blur = 0.0;
  bool in_pixels = false;
  double opacity = 1.0;

  friend bool operator==(const CaptionShadow&, const CaptionShadow&) = default;
};

struct CaptionStyleEdge {
  std::optional<CaptionOutline> outline;
  std::vector<CaptionShadow> shadows;

  friend bool operator==(const CaptionStyleEdge&,
                         const CaptionStyleEdge&) = default;
};

struct CaptionStyleBackground {
  CaptionRgba colour;
  std::optional<double> padding;
  std::optional<double> radius;

  friend bool operator==(const CaptionStyleBackground&,
                         const CaptionStyleBackground&) = default;
};

struct CaptionStyle {
  std::string id;
  std::string name;
  std::optional<CaptionRgba> text;
  std::optional<CaptionStyleEdge> edge;
  std::optional<CaptionStyleBackground> background;

  friend bool operator==(const CaptionStyle&, const CaptionStyle&) = default;
};

enum class CaptionStyleSeverity { kWarning, kError };

struct CaptionStyleDiagnostic {
  CaptionStyleSeverity severity = CaptionStyleSeverity::kError;
  std::string rule;
  std::string member;
  std::string message;
};

struct CaptionStyleParse {
  std::optional<CaptionStyle> style;
  std::vector<CaptionStyleDiagnostic> diagnostics;
};

[[nodiscard]] CaptionStyleParse ParseCaptionStyle(std::string_view json);

[[nodiscard]] std::string_view BundledCaptionStyleJson();

[[nodiscard]] std::string_view SoftCaptionStyleJson();

[[nodiscard]] bool IsVisibleShadow(const CaptionShadow& shadow);

struct CaptionStyleReport {
  bool registered = false;
  std::string id;
  std::vector<CaptionStyleDiagnostic> diagnostics;
};

struct CaptionStyleSelection {
  const CaptionStyle* style = nullptr;
  bool unknown = false;
};

class CaptionStyleStore {
 public:
  CaptionStyleStore();
  CaptionStyleStore(const CaptionStyleStore&) = delete;
  CaptionStyleStore& operator=(const CaptionStyleStore&) = delete;
  ~CaptionStyleStore();

  CaptionStyleReport Register(std::string_view json);

  [[nodiscard]] CaptionStyleSelection Select(std::string_view id) const;

  [[nodiscard]] const CaptionStyle& Bundled() const { return *bundled_; }

  [[nodiscard]] std::vector<const CaptionStyle*> List() const;

 private:
  [[nodiscard]] const CaptionStyle* FindBuilt(std::string_view id) const;

  std::unique_ptr<const CaptionStyle> bundled_;
  std::vector<std::unique_ptr<const CaptionStyle>> built_;
  std::vector<std::unique_ptr<const CaptionStyle>> registered_;
};

struct CaptionAppearance {
  std::string style_id;
  CaptionRgba text;
  std::optional<penumbra::CaptionEdgeStyle> edge_style;
  std::optional<CaptionOutline> outline;
  std::vector<CaptionShadow> shadows;
  CaptionRgba background;
  double background_padding = 0.0;
  double background_radius = 0.0;
  CaptionRgba window;
  penumbra::CaptionFontFamily font_family =
      penumbra::CaptionFontFamily::kDefault;
  double font_size_scale = 1.0;

  friend bool operator==(const CaptionAppearance&,
                         const CaptionAppearance&) = default;
};

[[nodiscard]] CaptionAppearance ResolveCaptionAppearance(
    const settings::Snapshot& settings, const CaptionStyleStore& styles,
    const penumbra::CaptionDefaults& device);

}

#endif
