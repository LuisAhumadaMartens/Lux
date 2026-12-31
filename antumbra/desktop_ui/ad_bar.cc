#include "lux/desktop_ui/ad_bar.h"

#include <algorithm>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/structure.h"

namespace lux::desktop_ui {
namespace {

constexpr float kTouchTarget = 44;
constexpr float kOneRowBottom = 18;
constexpr float kPanelSide = 10;
constexpr float kPanelBottom = 8;
constexpr float kPanelLine = 1;
constexpr float kSmallGap = 9;
constexpr float kUprightGap = 8;
constexpr float kSmallButtonGap = 10;
constexpr float kCompactTouchButtonGap = 14;
constexpr float kPillIcon = 16;
constexpr float kPillGap = 6;
constexpr float kPillText = 12.5F;
constexpr float kSmallPillText = 12;
constexpr float kStatusGap = 9;
constexpr float kStatusText = 13;
constexpr float kBadgeText = 10.5F;
constexpr float kBadgePaddingX = 7;
constexpr float kBadgePaddingY = 3;
constexpr float kBadgeRadius = 7;
constexpr float kVolumeBoxes = 3;

struct Band {
  float mouse = 0;
  float touch = 0;
};

struct SmallBand {
  float plain = 0;
  float glass = 0;
};

constexpr SmallBand kSmallRows{.plain = 58, .glass = 74};
constexpr SmallBand kSmallLine{.plain = 46, .glass = 54};
constexpr Band kGlassRows{.mouse = 82, .touch = 106};
constexpr Band kGlassLine{.mouse = 66, .touch = 84};
constexpr Band kEdge{.mouse = 56, .touch = 92};
constexpr Band kLine{.mouse = 60, .touch = 72};
constexpr Band kRows{.mouse = 66, .touch = 88};

struct PillShape {
  float padding_x = 0;
  float padding_y = 0;
};

constexpr PillShape kWidePill{.padding_x = 11, .padding_y = 5};
constexpr PillShape kSmallPill{.padding_x = 10, .padding_y = 5};
constexpr PillShape kTouchPill{.padding_x = 14, .padding_y = 11};
constexpr PillShape kCompactTouchPill{.padding_x = 11, .padding_y = 9};
constexpr PillShape kIconPill{.padding_x = 8, .padding_y = 6};

struct WindowKind {
  float scale = 1;
  bool upright = false;
  bool compact = false;
  bool small = false;
  bool narrow = false;
};

WindowKind KindOf(Size viewport, bool tv) {
  WindowKind kind;
  kind.scale = tv ? kTvControlScale : 1.0F;
  const float width = viewport.width / kind.scale;
  kind.upright = viewport.height > viewport.width;
  kind.compact = !kind.upright && width < kCompactPlayerWidth;
  kind.small = !kind.upright && width < kSmallPlayerWidth;
  kind.narrow = width < kNarrowPlayerWidth;
  return kind;
}

float DesignedBand(const WindowKind& kind, const AdBarConditions& conditions,
                   bool stacked) {
  if (kind.small) {
    const SmallBand& band = stacked ? kSmallRows : kSmallLine;
    return conditions.glass ? band.glass : band.plain;
  }
  Band band = kLine;
  if (conditions.glass) {
    band = stacked ? kGlassRows : kGlassLine;
  } else if (conditions.edge) {
    band = kEdge;
  } else if (stacked) {
    band = kRows;
  }
  return conditions.touch ? band.touch : band.mouse;
}

PillShape ShapeOf(const WindowKind& kind, bool touch) {
  if (touch) {
    return kind.compact ? kCompactTouchPill : kTouchPill;
  }
  return kind.small ? kSmallPill : kWidePill;
}

}

bool ShowsAdVolume(Size viewport, bool touch, bool tv) {
  const WindowKind kind = KindOf(viewport, tv);
  return (kUprightAdVolume || !kind.upright) &&
         (kNarrowAdVolume || !kind.narrow) &&
         (kSmallTouchAdVolume || !(kind.small && touch));
}

AdBarSizes AdBarSizesFor(const BarSpacing& usual,
                         const AdBarConditions& conditions) {
  const WindowKind kind = KindOf(conditions.viewport, conditions.tv);
  const float scale = kind.scale;
  const bool touch = conditions.touch;
  AdBarSizes sizes;
  sizes.stacked = conditions.rows > 1 && !conditions.edge;
  sizes.gap = usual.gap;
  sizes.button_gap = usual.button_gap;
  if (kind.upright || kind.small) {
    sizes.gap = scale * (kind.upright ? kUprightGap : kSmallGap);
    sizes.button_gap = scale * kSmallButtonGap;
  }
  if (touch && kind.compact) {
    sizes.button_gap = scale * kCompactTouchButtonGap;
  }
  sizes.row_gap = usual.row_gap;
  sizes.edge_inset = usual.edge_inset;
  sizes.side = usual.side - usual.glass_side;
  sizes.below = usual.bottom - usual.glass_bottom;
  if (conditions.glass) {
    sizes.panel_side = scale * kPanelSide;
    sizes.panel_bottom = scale * kPanelBottom;
    sizes.panel_radius = usual.glass_radius;
    sizes.side += sizes.panel_side + (scale * kPanelLine);
    sizes.below += sizes.panel_bottom + (scale * kPanelLine);
    sizes.above = usual.glass_top + (scale * kPanelLine);
  } else if (!sizes.stacked) {
    const float lift = conditions.edge && touch ? kTouchEdgeLift : 0.0F;
    sizes.below = scale * (kOneRowBottom + lift);
  }
  sizes.box = usual.box;
  sizes.pill_text = scale * (kind.small ? kSmallPillText : kPillText);
  sizes.pill_icon = scale * kPillIcon;
  sizes.pill_gap = scale * kPillGap;
  const PillShape shape = ShapeOf(kind, touch);
  const PillShape icon_shape = touch ? shape : kIconPill;
  const float least = touch ? scale * kTouchTarget : 0.0F;
  sizes.pill.height = std::max(least, (sizes.pill_text * kTimeLineHeight) +
                                          (2 * scale * shape.padding_y));
  sizes.pill.padding = scale * shape.padding_x;
  sizes.icon_pill.height =
      std::max(least, sizes.pill_icon + (2 * scale * icon_shape.padding_y));
  sizes.icon_pill.padding = scale * icon_shape.padding_x;
  sizes.learn_more_text = !kind.compact && !kind.upright;
  sizes.skip_icon = !kind.upright;
  sizes.short_badge = kind.compact;
  sizes.shows_badge = kind.upright || !kind.narrow;
  sizes.shows_track = sizes.stacked || conditions.edge || !kind.upright;
  sizes.row = sizes.box;
  if (conditions.pills) {
    sizes.row = std::max(sizes.row, sizes.pill.height);
    if (!sizes.learn_more_text) {
      sizes.row = std::max(sizes.row, sizes.icon_pill.height);
    }
  }
  if (sizes.stacked) {
    sizes.above += sizes.row_gap + conditions.track;
  }
  sizes.band = std::max(scale * DesignedBand(kind, conditions, sizes.stacked),
                        sizes.below + sizes.row + sizes.above);
  const float centre = sizes.below + (sizes.row / 2);
  const auto reach = [&](float height, float& over, float& under) {
    over = std::clamp((conditions.target - height) / 2, 0.0F,
                      std::max(0.0F, sizes.band - centre - (height / 2)));
    under = std::clamp(conditions.target - height - over, 0.0F,
                       std::max(0.0F, centre - (height / 2)));
  };
  reach(sizes.box, sizes.over, sizes.under);
  for (AdPillSize* pill : {&sizes.pill, &sizes.icon_pill}) {
    reach(pill->height, pill->over, pill->under);
  }
  sizes.across = std::clamp((conditions.target - sizes.box) / 2, 0.0F,
                            sizes.button_gap / 2);
  sizes.status_gap = scale * kStatusGap;
  sizes.status_text = scale * kStatusText;
  sizes.badge_text = scale * kBadgeText;
  sizes.badge_padding_x = scale * kBadgePaddingX;
  sizes.badge_padding_y = scale * kBadgePaddingY;
  sizes.badge_radius = scale * kBadgeRadius;
  sizes.minimum_track = scale * kMinimumAdTrackWidth;
  sizes.volume = sizes.box * kVolumeBoxes;
  return sizes;
}
}
