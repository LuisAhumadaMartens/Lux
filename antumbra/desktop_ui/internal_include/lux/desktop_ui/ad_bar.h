#ifndef LUX_DESKTOP_UI_AD_BAR_H_
#define LUX_DESKTOP_UI_AD_BAR_H_

#include <cstddef>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"

namespace lux::desktop_ui {

inline constexpr bool kUprightAdVolume = false;
inline constexpr bool kNarrowAdVolume = false;
inline constexpr bool kSmallTouchAdVolume = false;

inline constexpr Rgba kAdBarBackdrop{8.0F / 255, 11.0F / 255, 22.0F / 255, 1};
inline constexpr Rgba kAdBarPanel{26.0F / 255, 31.0F / 255, 53.0F / 255, 1};
inline constexpr Rgba kAdBarText{1, 1, 1, 1};
inline constexpr Rgba kAdBarSolid{1, 1, 1, 1};
inline constexpr Rgba kAdBarSolidText{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};
inline constexpr float kAdBarPanelLineOpacity = 0.12F;
inline constexpr float kAdBadgeOpacity = 0.17F;
inline constexpr float kAdPillOpacity = 0.14F;
inline constexpr float kTvAdPillOpacity = 0.26F;
inline constexpr int kAdBarSteps = 4;
inline constexpr float kThinAdLine = 3;

enum class AdBarStep { kLine = 1, kShortLabel, kTime, kLabel };

struct AdBarConditions {
  Size viewport;
  float target = 0;
  float track = 0;
  std::size_t rows = 1;
  bool touch = false;
  bool tv = false;
  bool edge = false;
  bool glass = false;
  bool pills = false;
  bool compact_actions = false;
};

struct AdPillSize {
  float height = 0;
  float padding = 0;
  float over = 0;
  float under = 0;
};

struct AdSoundSize {
  float over = 0;
  float under = 0;
  float before = 0;
  float after = 0;
  float screen_before = 0;
};

struct AdBarSizes {
  float band = 0;
  float gap = 0;
  float button_gap = 0;
  float row_gap = 0;
  float side = 0;
  float below = 0;
  float row = 0;
  float above = 0;
  float panel_side = 0;
  float panel_bottom = 0;
  float panel_radius = 0;
  float edge_inset = 0;
  float box = 0;
  float across = 0;
  float over = 0;
  float under = 0;
  AdSoundSize sound;
  AdPillSize pill;
  AdPillSize icon_pill;
  float pill_text = 0;
  float pill_icon = 0;
  float pill_gap = 0;
  float status_gap = 0;
  float status_text = 0;
  float badge_text = 0;
  float badge_padding_x = 0;
  float badge_padding_y = 0;
  float badge_radius = 0;
  float minimum_track = 0;
  float volume = 0;
  bool thin = false;
  bool stacked = false;
  bool short_badge = false;
  bool shows_badge = true;
  bool shows_track = true;
  bool learn_more_text = true;
  bool skip_icon = true;
};

[[nodiscard]] bool ShowsAdVolume(Size viewport, bool touch, bool tv);
[[nodiscard]] AdBarSizes AdBarSizesFor(const BarSpacing& usual,
                                       const AdBarConditions& conditions);

}

#endif
