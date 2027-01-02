#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <ranges>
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

template <typename Shadow>
bool CheckShadow(const Shadow& shadow) {
  double offset = umbra::text::kCaptionStyleMaxShadowOffset;
  double blur = umbra::text::kCaptionStyleMaxShadowBlur;
  if constexpr (requires {
                  shadow.in_pixels;
                  shadow.opacity;
                }) {
    if (!Within(shadow.opacity, 0.0, 1.0)) {
      return false;
    }
    if (shadow.in_pixels) {
      offset = 32.0;
      blur = 64.0;
    }
  }
  return Within(shadow.x, -offset, offset) &&
         Within(shadow.y, -offset, offset) && Within(shadow.blur, 0.0, blur);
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
      sound = sound && CheckShadow(shadow);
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
  const bool built_in = style.id == umbra::text::kBundledCaptionStyleId ||
                        style.id == umbra::text::kSoftCaptionStyleId;
  const auto initial = styles.Select(style.id);
  if ((initial.style != nullptr) != built_in || initial.unknown == built_in) {
    std::abort();
  }
  const umbra::text::CaptionStyleReport report = styles.Register(json);
  if (report.registered == built_in || report.id != style.id) {
    std::abort();
  }
  if (built_in &&
      !std::ranges::any_of(report.diagnostics, [](const auto& item) {
        return item.severity == umbra::text::CaptionStyleSeverity::kError &&
               item.rule == "caption_style.registry.bundled" &&
               item.member == "/id";
      })) {
    std::abort();
  }
  const auto selected = styles.Select(style.id);
  if (selected.unknown || selected.style == nullptr ||
      (built_in ? selected.style != initial.style : *selected.style != style)) {
    std::abort();
  }
  const auto& attached = *selected.style;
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
      !attached.edge.has_value() ||
      (appearance.outline == (attached.edge->outline.has_value() &&
                                      attached.edge->outline->width > 0.0
                                  ? attached.edge->outline
                                  : std::nullopt) &&
       !appearance.edge_style.has_value() &&
       std::ranges::equal(
           appearance.shadows,
           attached.edge->shadows |
               std::views::filter(umbra::text::IsVisibleShadow)));
  if (appearance.style_id != style.id ||
      (attached.text.has_value() && appearance.text != *attached.text) ||
      (attached.background.has_value() &&
       appearance.background != attached.background->colour) ||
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
