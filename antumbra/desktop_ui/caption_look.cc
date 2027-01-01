#include "lux/desktop_ui/caption_look.h"

#include <cstdint>
#include <limits>
#include <optional>

#include "lux/desktop_ui/geometry.h"
#include "penumbra/interface/port_types.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui {
namespace {

constexpr auto kChannelMax =
    static_cast<float>(std::numeric_limits<std::uint8_t>::max());

umbra::text::CaptionAppearance MakeBundledAppearance() {
  const umbra::text::CaptionStyleStore styles;
  const umbra::text::CaptionStyle& bundled = styles.Bundled();
  const umbra::text::CaptionStyleBackground background =
      bundled.background.value_or(umbra::text::CaptionStyleBackground{});
  const umbra::text::CaptionStyleEdge edge =
      bundled.edge.value_or(umbra::text::CaptionStyleEdge{});
  umbra::text::CaptionAppearance appearance;
  appearance.text = bundled.text.value_or(umbra::text::CaptionRgba{});
  if (edge.outline.has_value() && edge.outline->width > 0) {
    appearance.outline = edge.outline;
  }
  if (edge.shadow.has_value() && (edge.shadow->x != 0 || edge.shadow->y != 0)) {
    appearance.shadow = edge.shadow;
  }
  appearance.background = background.colour;
  appearance.background_padding = background.padding.value_or(0);
  appearance.background_radius = background.radius.value_or(0);
  return appearance;
}

const umbra::text::CaptionAppearance& BundledAppearance() {
  static const auto* const kBundled =
      new umbra::text::CaptionAppearance(MakeBundledAppearance());
  return *kBundled;
}

}

Rgba RgbaOf(const umbra::text::CaptionRgba& colour) {
  return Rgba{static_cast<float>(colour.red) / kChannelMax,
              static_cast<float>(colour.green) / kChannelMax,
              static_cast<float>(colour.blue) / kChannelMax,
              static_cast<float>(colour.alpha) / kChannelMax};
}

CaptionLook CaptionLookFor(
    const std::optional<umbra::text::CaptionAppearance>& appearance,
    const penumbra::CaptionPreferences& preferences) {
  const umbra::text::CaptionAppearance& resolved =
      appearance.has_value() ? *appearance : BundledAppearance();
  CaptionLook look;
  look.font_size_scale = preferences.font_size_scale;
  look.text = RgbaOf(resolved.text);
  look.box = RgbaOf(resolved.background);
  look.window = RgbaOf(resolved.window);
  look.padding_em = static_cast<float>(resolved.background_padding);
  look.radius_em = static_cast<float>(resolved.background_radius);
  if (preferences.edge_style.has_value()) {
    look.edge_style = preferences.edge_style;
  } else {
    look.edge_style = resolved.edge_style;
    if (resolved.outline.has_value()) {
      look.outline = CaptionLookOutline{
          .colour = RgbaOf(resolved.outline->colour),
          .width_em = static_cast<float>(resolved.outline->width)};
    }
    if (resolved.shadow.has_value()) {
      look.shadow =
          CaptionLookShadow{.colour = RgbaOf(resolved.shadow->colour),
                            .x_em = static_cast<float>(resolved.shadow->x),
                            .y_em = static_cast<float>(resolved.shadow->y)};
    }
    look.styled_edge = look.outline.has_value() || look.shadow.has_value();
  }
  if (resolved.font_family != penumbra::CaptionFontFamily::kDefault) {
    look.style_font_family = resolved.font_family;
  }
  if (!look.font_size_scale.has_value() && resolved.font_size_scale != 1.0) {
    look.font_size_scale = resolved.font_size_scale;
  }
  return look;
}

}
