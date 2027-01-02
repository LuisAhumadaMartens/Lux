#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_style.h"

namespace umbra::text {
namespace {

constexpr double kOpaque = 255.0;

CaptionRgba Compose(const CaptionRgba& base,
                    const std::optional<penumbra::CaptionColor>& colour,
                    const std::optional<double>& opacity) {
  CaptionRgba result = base;
  if (colour.has_value()) {
    result.red = colour->red;
    result.green = colour->green;
    result.blue = colour->blue;
  }
  if (opacity.has_value() && std::isfinite(*opacity) && *opacity >= 0.0 &&
      *opacity <= 1.0) {
    result.alpha = static_cast<std::uint8_t>(std::lround(*opacity * kOpaque));
  }
  return result;
}

std::optional<CaptionOutline> VisibleOutline(
    const std::optional<CaptionOutline>& outline) {
  return outline.has_value() && outline->width > 0.0 ? outline : std::nullopt;
}

std::vector<CaptionShadow> VisibleShadows(
    const std::vector<CaptionShadow>& shadows) {
  std::vector<CaptionShadow> visible;
  std::ranges::copy_if(shadows, std::back_inserter(visible), IsVisibleShadow);
  return visible;
}

double PositiveOr(const std::optional<double>& value, double fallback) {
  return value.has_value() && std::isfinite(*value) && *value > 0.0 ? *value
                                                                    : fallback;
}

}

CaptionAppearance ResolveCaptionAppearance(
    const settings::Snapshot& settings, const CaptionStyleStore& styles,
    const penumbra::CaptionDefaults& device) {
  const penumbra::CaptionDefaults none;
  const penumbra::CaptionDefaults& defaults =
      settings.Get(settings::kTextStyleSource) ==
              settings::TextStyleSource::kPlatform
          ? device
          : none;
  const CaptionStyle& bundled = styles.Bundled();
  const CaptionStyle* attached =
      styles.Select(settings.Get(settings::kTextCaptionStyleId)).style;
  const CaptionStyleBackground bundled_background =
      bundled.background.value_or(CaptionStyleBackground{});
  const CaptionStyleEdge bundled_edge =
      bundled.edge.value_or(CaptionStyleEdge{});

  CaptionAppearance appearance;
  if (attached != nullptr) {
    appearance.style_id = attached->id;
  }
  appearance.text = attached != nullptr && attached->text.has_value()
                        ? *attached->text
                        : Compose(bundled.text.value_or(CaptionRgba{}),
                                  defaults.text_color, defaults.text_opacity);
  if (attached != nullptr && attached->edge.has_value()) {
    appearance.outline = VisibleOutline(attached->edge->outline);
    appearance.shadows = VisibleShadows(attached->edge->shadows);
  } else if (defaults.edge_style.has_value()) {
    appearance.edge_style = defaults.edge_style;
  } else {
    appearance.outline = VisibleOutline(bundled_edge.outline);
    appearance.shadows = VisibleShadows(bundled_edge.shadows);
  }
  const bool has_background =
      attached != nullptr && attached->background.has_value();
  appearance.background = has_background ? attached->background->colour
                                         : Compose(bundled_background.colour,
                                                   defaults.background_color,
                                                   defaults.background_opacity);
  const std::optional<double> padding =
      has_background ? attached->background->padding : std::nullopt;
  const std::optional<double> radius =
      has_background ? attached->background->radius : std::nullopt;
  appearance.background_padding =
      padding.value_or(bundled_background.padding.value_or(0.0));
  appearance.background_radius =
      radius.value_or(bundled_background.radius.value_or(0.0));
  appearance.window =
      Compose(CaptionRgba{}, defaults.window_color, defaults.window_opacity);
  appearance.font_family =
      defaults.font_family.value_or(penumbra::CaptionFontFamily::kDefault);
  appearance.font_size_scale = PositiveOr(defaults.font_size_scale, 1.0);
  return appearance;
}

}
