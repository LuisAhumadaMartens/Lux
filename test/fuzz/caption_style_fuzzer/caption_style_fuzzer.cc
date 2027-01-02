#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_style.h"

namespace {

bool Within(double value, double minimum, double maximum) {
  return std::isfinite(value) && value >= minimum && value <= maximum;
}

void CheckStyle(const umbra::text::CaptionStyle& style) {
  bool sound = !style.id.empty() && !style.name.empty();
  if (style.edge.has_value()) {
    const auto& edge = *style.edge;
    sound = sound && (edge.outline.has_value() || !edge.shadows.empty());
    sound =
        sound && edge.shadows.size() <= umbra::text::kCaptionStyleMaxShadows;
    if (edge.outline.has_value()) {
      sound = sound && Within(edge.outline->width, 0.0,
                              umbra::text::kCaptionStyleMaxOutlineWidth);
    }
    for (const auto& shadow : edge.shadows) {
      const double reach =
          shadow.in_pixels ? 32.0 : umbra::text::kCaptionStyleMaxShadowOffset;
      const double blur =
          shadow.in_pixels ? 64.0 : umbra::text::kCaptionStyleMaxShadowBlur;
      sound = sound && Within(shadow.x, -reach, reach) &&
              Within(shadow.y, -reach, reach) &&
              Within(shadow.blur, 0.0, blur) &&
              Within(shadow.opacity, 0.0, 1.0);
    }
  }
  if (style.background.has_value()) {
    sound = sound &&
            Within(style.background->padding.value_or(0.0), 0.0,
                   umbra::text::kCaptionStyleMaxPadding) &&
            Within(style.background->radius.value_or(0.0), 0.0,
                   umbra::text::kCaptionStyleMaxRadius);
  }
  if (!sound) {
    std::abort();
  }
}

void CheckAttached(const umbra::text::CaptionStyle& style,
                   std::string_view json) {
  umbra::text::CaptionStyleStore styles;
  const umbra::text::CaptionStyleReport report = styles.Register(json);
  const bool bundled = style.id == umbra::text::kBundledCaptionStyleId ||
                       style.id == umbra::text::kSoftCaptionStyleId;
  if (report.registered == bundled || report.id != style.id) {
    std::abort();
  }
  if (bundled) {
    if (report.diagnostics.empty() ||
        report.diagnostics.back().rule != "caption_style.registry.bundled") {
      std::abort();
    }
    return;
  }
  umbra::settings::Store settings(umbra::settings::GetRegistry(),
                                  umbra::settings::Platform::kLinux);
  if (!settings
           .Set(umbra::settings::Layer::kIntegrator,
                umbra::settings::kTextCaptionStyleId, style.id)
           .ok()) {
    std::abort();
  }
  const umbra::text::CaptionAppearance appearance =
      umbra::text::ResolveCaptionAppearance(settings.TakeSnapshot(), styles,
                                            {});
  const bool edge_agrees =
      !style.edge.has_value() ||
      (appearance.outline.has_value() == (style.edge->outline.has_value() &&
                                          style.edge->outline->width > 0.0) &&
       !appearance.edge_style.has_value());
  if (appearance.style_id != style.id ||
      (style.text.has_value() && appearance.text != *style.text) ||
      (style.background.has_value() &&
       appearance.background != style.background->colour) ||
      !edge_agrees ||
      !Within(appearance.background_padding, 0.0,
              umbra::text::kCaptionStyleMaxPadding) ||
      !Within(appearance.background_radius, 0.0,
              umbra::text::kCaptionStyleMaxRadius)) {
    std::abort();
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const umbra::text::CaptionStyleParse parsed =
      umbra::text::ParseCaptionStyle(input);
  const bool has_error =
      std::ranges::any_of(parsed.diagnostics, [](const auto& diagnostic) {
        return diagnostic.severity == umbra::text::CaptionStyleSeverity::kError;
      });
  if (parsed.style.has_value() == has_error ||
      parsed.diagnostics.size() > umbra::text::kCaptionStyleMaxDiagnostics) {
    std::abort();
  }
  if (parsed.style.has_value()) {
    CheckStyle(*parsed.style);
    CheckAttached(*parsed.style, input);
  }
  return 0;
}
