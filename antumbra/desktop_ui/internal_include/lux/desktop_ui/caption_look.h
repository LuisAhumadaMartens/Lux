#ifndef LUX_DESKTOP_UI_CAPTION_LOOK_H_
#define LUX_DESKTOP_UI_CAPTION_LOOK_H_

#include <optional>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "penumbra/interface/port_types.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui {

struct CaptionLookOutline {
  Rgba colour;
  float width_em = 0;
};

struct CaptionLookShadow {
  Rgba colour;
  float x = 0;
  float y = 0;
  float blur = 0;
  bool in_pixels = false;
};

struct CaptionLook {
  Rgba text;
  Rgba box;
  Rgba window;
  float padding_em = 0;
  float radius_em = 0;
  std::optional<CaptionLookOutline> outline;
  std::vector<CaptionLookShadow> shadows;
  std::optional<penumbra::CaptionEdgeStyle> edge_style;
  bool styled_edge = false;
  std::optional<penumbra::CaptionFontFamily> style_font_family;
  std::optional<double> font_size_scale;
};

[[nodiscard]] Rgba RgbaOf(const umbra::text::CaptionRgba& colour);

[[nodiscard]] CaptionLook CaptionLookFor(
    const std::optional<umbra::text::CaptionAppearance>& appearance,
    const penumbra::CaptionPreferences& preferences);

}

#endif
