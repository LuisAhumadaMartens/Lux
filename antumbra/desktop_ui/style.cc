#include "lux/desktop_ui/style.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <ratio>
#include <string>
#include <variant>

#include "absl/status/statusor.h"
#include "lux/design_tokens/theme_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/token_value.h"

namespace lux::desktop_ui {
namespace {

using design_tokens::TokenId;

constexpr std::size_t kControlPoints = sizeof(CubicBezier) / sizeof(double);
constexpr std::int64_t kSpinnerDurations = 3;

class Reader {
 public:
  explicit Reader(const umbra::theme::TokenMap& tokens) : tokens_(&tokens) {}

  [[nodiscard]] float Pixels(TokenId id) const {
    const umbra::theme::ResolvedToken* token = Find(id);
    return token == nullptr
               ? 0.0F
               : static_cast<float>(umbra::theme::PixelsOf(&token->value));
  }

  [[nodiscard]] float Number(TokenId id) const {
    return static_cast<float>(Value(Find(id)));
  }

  [[nodiscard]] std::int64_t Microseconds(TokenId id) const {
    const umbra::theme::ResolvedToken* token = Find(id);
    return token == nullptr
               ? 0
               : std::chrono::round<std::chrono::microseconds>(
                     std::chrono::duration<double, std::milli>(
                         umbra::theme::MillisecondsOf(&token->value)))
                     .count();
  }

  [[nodiscard]] Rgba Colour(TokenId id) const {
    const umbra::theme::ResolvedToken* token = Find(id);
    if (token == nullptr || token->colours.empty()) {
      return {};
    }
    const umbra::theme::Rgba& colour = token->colours.front();
    return Rgba{
        static_cast<float>(colour.red), static_cast<float>(colour.green),
        static_cast<float>(colour.blue), static_cast<float>(colour.alpha)};
  }

  [[nodiscard]] CubicBezier Easing(TokenId id) const {
    CubicBezier curve;
    const umbra::theme::ResolvedToken* token = Find(id);
    if (token == nullptr) {
      return curve;
    }
    const auto* points =
        std::get_if<umbra::base::JsonValue::Array>(&token->value.value);
    if (points == nullptr || points->size() != kControlPoints) {
      return curve;
    }
    curve.x1 = Value(points->at(0));
    curve.y1 = Value(points->at(1));
    curve.x2 = Value(points->at(2));
    curve.y2 = Value(points->at(3));
    return curve;
  }

 private:
  [[nodiscard]] const umbra::theme::ResolvedToken* Find(TokenId id) const {
    const auto found = tokens_->find(std::string(design_tokens::TokenName(id)));
    return found == tokens_->end() ? nullptr : &found->second;
  }

  [[nodiscard]] static double Value(const umbra::base::JsonValue& value) {
    const auto* number = std::get_if<umbra::base::JsonNumber>(&value.value);
    return number == nullptr ? 0 : number->AsDouble().value_or(0);
  }

  [[nodiscard]] static double Value(const umbra::theme::ResolvedToken* token) {
    return token == nullptr ? 0 : Value(token->value);
  }

  const umbra::theme::TokenMap* tokens_;
};

}

namespace {

Rgba ColourOr(const std::optional<umbra::theme::Rgba>& colour,
              const Rgba& otherwise) {
  if (!colour.has_value()) {
    return otherwise;
  }
  return Rgba{
      static_cast<float>(colour->red), static_cast<float>(colour->green),
      static_cast<float>(colour->blue), static_cast<float>(colour->alpha)};
}

std::map<std::string, SurfaceStyle, std::less<>> SurfaceStylesOf(
    const umbra::theme::SurfaceSet& set, const Style& style) {
  std::map<std::string, SurfaceStyle, std::less<>> surfaces;
  for (const auto& [name, surface] : set.surfaces) {
    SurfaceStyle painted;
    painted.kind = surface.kind;
    painted.colour = ColourOr(surface.colour, style.scrim);
    painted.tint = ColourOr(surface.tint, Rgba{});
    painted.fallback = ColourOr(surface.fallback, painted.colour);
    const auto filter = set.filters.find(surface.filter);
    if (filter != set.filters.end()) {
      painted.filter = filter->second.filter;
      if (filter->second.blur_radius_px.has_value()) {
        painted.blur_radius =
            static_cast<float>(*filter->second.blur_radius_px);
      }
    }
    surfaces.emplace(name, painted);
  }
  return surfaces;
}

}

Style StyleOf(const umbra::theme::TokenMap& tokens) {
  const Reader read(tokens);
  Style style;
  style.tight = read.Pixels(TokenId::kSpacingTight);
  style.small = read.Pixels(TokenId::kSpacingSmall);
  style.medium = read.Pixels(TokenId::kSpacingMedium);
  style.large = read.Pixels(TokenId::kSpacingLarge);
  style.extra_large = read.Pixels(TokenId::kSpacingExtra_large);
  style.target = read.Pixels(TokenId::kTargetMinimum);
  style.radius_small = read.Pixels(TokenId::kRadiusSmall);
  style.radius_medium = read.Pixels(TokenId::kRadiusMedium);
  style.radius_large = read.Pixels(TokenId::kRadiusLarge);
  style.radius_pill = read.Pixels(TokenId::kRadiusPill);
  style.button_radius = read.Pixels(TokenId::kPlayerButtonRadius);
  style.font_body = read.Pixels(TokenId::kTypographyFont_sizeBody);
  style.font_title = read.Pixels(TokenId::kTypographyFont_sizeTitle);
  style.font_caption = read.Pixels(TokenId::kTypographyFont_sizeCaption);
  style.disabled_opacity = read.Number(TokenId::kOpacityDisabled);
  style.scrim = read.Colour(TokenId::kColorSurfaceScrim);
  style.elevated = read.Colour(TokenId::kColorSurfaceElevated);
  style.border = read.Colour(TokenId::kColorBorderSubtle);
  style.text_primary = read.Colour(TokenId::kColorTextPrimary);
  style.text_secondary = read.Colour(TokenId::kColorTextSecondary);
  style.accent = read.Colour(TokenId::kColorAccentPlayed);
  style.focus_ring = read.Colour(TokenId::kPlayerFocusRing);
  style.track = read.Colour(TokenId::kPlayerSeekbarTrack);
  style.played = read.Colour(TokenId::kPlayerSeekbarPlayed);
  style.buffered = read.Colour(TokenId::kColorTextSecondary);
  style.idle.background = read.Colour(TokenId::kPlayerButtonBackground);
  style.idle.foreground = read.Colour(TokenId::kPlayerButtonForeground);
  style.hover.background = read.Colour(TokenId::kPlayerButtonBackgroundHover);
  style.hover.foreground = read.Colour(TokenId::kPlayerButtonForegroundHover);
  style.pressed.background =
      read.Colour(TokenId::kPlayerButtonBackgroundPressed);
  style.pressed.foreground =
      read.Colour(TokenId::kPlayerButtonForegroundPressed);
  style.focus.background = read.Colour(TokenId::kPlayerButtonBackgroundFocus);
  style.focus.foreground = read.Colour(TokenId::kPlayerButtonForegroundFocus);
  style.disabled.background =
      read.Colour(TokenId::kPlayerButtonBackgroundDisabled);
  style.disabled.foreground =
      read.Colour(TokenId::kPlayerButtonForegroundDisabled);
  style.fade_us = read.Microseconds(TokenId::kMotionDurationMedium);
  style.spinner_period_us =
      read.Microseconds(TokenId::kMotionDurationLong) * kSpinnerDurations;
  style.easing = read.Easing(TokenId::kMotionEasingStandard);
  return style;
}

absl::StatusOr<Style> StyleOf(const umbra::theme::ThemeFeed& feed) {
  const absl::StatusOr<umbra::theme::TokenMap> tokens =
      umbra::theme::DecodeTokensSection(feed.Bodies().at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kTokens)));
  if (!tokens.ok()) {
    return tokens.status();
  }
  const absl::StatusOr<umbra::theme::SurfaceSet> surfaces =
      umbra::theme::DecodeSurfacesSection(feed.Bodies().at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kSurfaces)));
  if (!surfaces.ok()) {
    return surfaces.status();
  }
  Style style = StyleOf(*tokens);
  style.surfaces = SurfaceStylesOf(*surfaces, style);
  return style;
}

}
