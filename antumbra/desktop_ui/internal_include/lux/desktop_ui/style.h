#ifndef LUX_DESKTOP_UI_STYLE_H_
#define LUX_DESKTOP_UI_STYLE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/geometry.h"
#include "penumbra/interface/port_types.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"

namespace lux::desktop_ui {

struct ButtonColours {
  Rgba background;
  Rgba foreground;
};

struct SurfaceStyle {
  umbra::theme::SurfaceKind kind = umbra::theme::SurfaceKind::kNone;
  Rgba colour;
  Rgba tint;
  Rgba fallback;
  penumbra::VideoFilterStack filter;
  std::optional<float> blur_radius;

  friend bool operator==(const SurfaceStyle&, const SurfaceStyle&) = default;
};

struct Style {
  [[nodiscard]] std::optional<Rgba> ReplayDiscColour() const;

  std::map<std::string, SurfaceStyle, std::less<>> surfaces;
  float tight = 0;
  float small = 0;
  float medium = 0;
  float large = 0;
  float extra_large = 0;
  float target = 0;
  float radius_small = 0;
  float radius_medium = 0;
  float radius_large = 0;
  float radius_pill = 0;
  float button_radius = 0;
  std::vector<std::string> font_families;
  float font_body = 0;
  float font_title = 0;
  float font_caption = 0;
  float disabled_opacity = 0;
  Rgba scrim;
  Rgba elevated;
  Rgba overlay;
  Rgba menu_hover;
  Rgba border;
  Rgba text_primary;
  Rgba text_secondary;
  Rgba accent;
  Rgba focus_ring;
  Rgba track;
  Rgba played;
  Rgba buffered;
  ButtonColours idle;
  ButtonColours hover;
  ButtonColours pressed;
  ButtonColours focus;
  ButtonColours disabled;
  std::int64_t fade_us = 0;
  std::int64_t spinner_period_us = 0;
  CubicBezier easing;
  std::string settings_menu;
  std::string error_style;
  std::string notice_style;
  std::string reconnecting_style;
  std::string end_card_style;
  bool detailed = false;
  bool themed_reconnecting = false;
  umbra::theme::ThemeStatistics statistics;

  [[nodiscard]] std::string_view ErrorCardStyle() const {
    return error_style.empty() ? settings_menu : error_style;
  }

  [[nodiscard]] std::string_view NoticeCardStyle() const {
    return notice_style.empty() ? settings_menu : notice_style;
  }

  [[nodiscard]] std::string_view ReconnectingCardStyle() const {
    if (!reconnecting_style.empty()) {
      return reconnecting_style;
    }
    return themed_reconnecting ? NoticeCardStyle() : std::string_view{};
  }

  [[nodiscard]] std::string_view EndCardStyle() const {
    return end_card_style.empty() ? settings_menu : end_card_style;
  }
};

[[nodiscard]] Style StyleOf(
    const umbra::theme::TokenMap& tokens,
    umbra::theme::Palette palette = umbra::theme::Palette::kSrgb);

[[nodiscard]] absl::StatusOr<Style> StyleOf(
    const umbra::theme::ThemeFeed& feed,
    umbra::theme::Palette palette = umbra::theme::Palette::kSrgb);

}

#endif
