#include "lux/desktop_ui/ad_bar.h"

#include <algorithm>
#include <cmath>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/structure.h"

namespace lux::desktop_ui {
namespace {

constexpr float kTouchTarget = 44;
constexpr float kOneRowBottom = 18;
constexpr float kTouchAdEdgeLift = 32;
constexpr float kPanelSide = 10;
constexpr float kPanelBottom = 8;
constexpr float kPanelLine = 1;
constexpr float kSmallGap = 9;
constexpr float kUprightGap = 8;
constexpr float kSmallButtonGap = 10;
constexpr float kCompactGlassAdSide = 8;
constexpr float kCompactGlassAdGap = 7;
constexpr float kCompactTouchAdGap = 8;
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

constexpr float kClearance = 8;
constexpr float kGlassClearance = 4;
constexpr float kNarrowTrack = 10;
constexpr float kRounding = 0.01F;
constexpr float kThinGap = 6;
constexpr float kThinButtonGap = 8;
constexpr float kThinSide = 10;
constexpr float kThinBottom = 11;
constexpr float kThinPillText = 11.5F;
constexpr float kThinPillReach = 8;
constexpr float kThinPillAcross = 4;
constexpr float kSoundTouchHeight = 48;
constexpr float kSoundTouchAcross = 11;

struct ThinPill {
  float height = 0;
  float padding = 0;
};

constexpr ThinPill kThinMousePill{.height = 28, .padding = 7};
constexpr ThinPill kThinTouchPill{.height = 34, .padding = 11};

struct PillShape {
  float padding_x = 0;
  float padding_y = 0;
};

constexpr PillShape kWidePill{.padding_x = 11, .padding_y = 5};
constexpr PillShape kSmallPill{.padding_x = 10, .padding_y = 5};
constexpr PillShape kTouchPill{.padding_x = 14, .padding_y = 11};
constexpr PillShape kCompactTouchPill{.padding_x = 11, .padding_y = 9};
constexpr PillShape kNarrowTouchPill{.padding_x = 9, .padding_y = 8};
constexpr PillShape kIconPill{.padding_x = 8, .padding_y = 6};

struct WindowKind {
  float scale = 1;
  bool upright = false;
  bool compact = false;
  bool small = false;
  bool narrow = false;
  bool thin = false;
};

WindowKind KindOf(Size viewport, bool tv) {
  WindowKind kind;
  kind.scale = tv ? kTvControlScale : 1.0F;
  const float width = viewport.width / kind.scale;
  kind.upright = viewport.height > viewport.width;
  kind.compact = !kind.upright && width < kCompactPlayerWidth;
  kind.small = !kind.upright && width < kSmallPlayerWidth;
  kind.narrow = width < kNarrowPlayerWidth;
  kind.thin = viewport.width < kMinimalPlayerWidth;
  return kind;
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

namespace {

void ThinSizes(AdBarSizes& sizes, bool touch, float scale) {
  sizes.gap = scale * kThinGap;
  sizes.button_gap = scale * kThinButtonGap;
  sizes.side = scale * kThinSide;
  sizes.below = scale * kThinBottom;
  sizes.pill_text = scale * kThinPillText;
  const ThinPill& pill = touch ? kThinTouchPill : kThinMousePill;
  sizes.pill.height = scale * pill.height;
  sizes.pill.padding = scale * pill.padding;
  sizes.icon_pill = sizes.pill;
  sizes.learn_more_text = false;
  sizes.shows_badge = false;
  sizes.shows_track = true;
}

void SizePills(AdBarSizes& sizes, const WindowKind& kind, bool touch,
               bool compact_actions) {
  const float scale = kind.scale;
  const PillShape shape =
      compact_actions && touch ? kNarrowTouchPill : ShapeOf(kind, touch);
  const PillShape icon_shape = touch ? kCompactTouchPill : kIconPill;
  const float least = touch ? scale * kTouchTarget : 0.0F;
  sizes.pill.height = std::max(least, (sizes.pill_text * kTimeLineHeight) +
                                          (2 * scale * shape.padding_y));
  sizes.pill.padding = scale * shape.padding_x;
  sizes.icon_pill.height =
      std::max(least, sizes.pill_icon + (2 * scale * icon_shape.padding_y));
  sizes.icon_pill.padding = scale * icon_shape.padding_x;
}

struct Reach {
  float over = 0;
  float under = 0;
};

Reach ReachOf(const AdBarSizes& sizes, float height, float least) {
  const float centre = sizes.below + (sizes.row / 2);
  Reach reach;
  reach.over = std::clamp((least - height) / 2, 0.0F,
                          std::max(0.0F, sizes.band - centre - (height / 2)));
  reach.under = std::clamp(least - height - reach.over, 0.0F,
                           std::max(0.0F, centre - (height / 2)));
  return reach;
}

void PlaceReach(AdBarSizes& sizes, const AdBarConditions& conditions,
                float scale) {
  const Reach box = ReachOf(sizes, sizes.box, conditions.target);
  sizes.over = box.over;
  sizes.under = box.under;
  for (AdPillSize* pill : {&sizes.pill, &sizes.icon_pill}) {
    const Reach reach = sizes.thin
                            ? Reach{.over = scale * kThinPillReach,
                                    .under = scale * kThinPillReach}
                            : ReachOf(sizes, pill->height, conditions.target);
    pill->over = reach.over;
    pill->under = reach.under;
  }
  sizes.across = std::clamp((conditions.target - sizes.box) / 2, 0.0F,
                            sizes.button_gap / 2);
  sizes.sound = AdSoundSize{.over = box.over,
                            .under = box.under,
                            .before = sizes.across,
                            .after = sizes.across,
                            .screen_before = sizes.across};
  if (!conditions.touch) {
    return;
  }
  const Reach sound = ReachOf(sizes, sizes.box, scale * kSoundTouchHeight);
  const float across =
      conditions.compact_actions ? sizes.across : scale * kSoundTouchAcross;
  sizes.sound.over = sound.over;
  sizes.sound.under = sound.under;
  sizes.sound.before = across;
  if (conditions.pills) {
    sizes.sound.after = sizes.thin ? scale * kThinPillAcross : across;
  } else {
    sizes.sound.after = sizes.button_gap - across;
    sizes.sound.screen_before = across;
  }
}

}

AdBarSizes AdBarSizesFor(const BarSpacing& usual,
                         const AdBarConditions& conditions) {
  const WindowKind kind = KindOf(conditions.viewport, conditions.tv);
  const float scale = kind.scale;
  const bool touch = conditions.touch;
  AdBarSizes sizes;
  sizes.thin = kind.thin;
  const bool glass = conditions.glass && !kind.thin;
  sizes.stacked = conditions.rows > 1 && !conditions.edge && !kind.thin;
  sizes.gap = usual.gap;
  sizes.button_gap = usual.button_gap;
  if (kind.upright || kind.small) {
    sizes.gap = scale * (kind.upright ? kUprightGap : kSmallGap);
    sizes.button_gap = scale * kSmallButtonGap;
  }
  if (touch && kind.compact) {
    sizes.button_gap = scale * kCompactTouchButtonGap;
  }
  if (conditions.compact_actions && glass) {
    sizes.gap = scale * kCompactGlassAdGap;
    sizes.button_gap = sizes.gap;
  }
  if (conditions.compact_actions && touch) {
    sizes.button_gap = scale * kCompactTouchAdGap;
  }
  sizes.row_gap = usual.row_gap;
  sizes.edge_inset = usual.edge_inset;
  sizes.side = usual.side - usual.glass_side;
  sizes.below = usual.bottom - usual.glass_bottom;
  if (glass) {
    if (conditions.compact_actions) {
      sizes.side = scale * kCompactGlassAdSide;
    }
    sizes.panel_side = scale * kPanelSide;
    sizes.panel_bottom = scale * kPanelBottom;
    sizes.panel_radius = usual.glass_radius;
    sizes.side += sizes.panel_side + (scale * kPanelLine);
    sizes.below += sizes.panel_bottom + (scale * kPanelLine);
    sizes.above = usual.glass_top + (scale * kPanelLine);
  } else if (!sizes.stacked) {
    const float lift = conditions.edge && touch ? kTouchAdEdgeLift : 0.0F;
    sizes.below = scale * (kOneRowBottom + lift);
  }
  sizes.box = usual.box;
  sizes.pill_text = scale * (kind.small ? kSmallPillText : kPillText);
  sizes.pill_icon = scale * kPillIcon;
  sizes.pill_gap = scale * kPillGap;
  SizePills(sizes, kind, touch, conditions.compact_actions);
  sizes.learn_more_text = !kind.compact && !kind.upright;
  sizes.skip_icon = !kind.upright && !conditions.compact_actions;
  sizes.short_badge = kind.compact;
  sizes.shows_badge = kind.upright || !kind.narrow;
  sizes.shows_track = sizes.stacked || conditions.edge || !kind.upright;
  if (kind.thin) {
    ThinSizes(sizes, touch, scale);
  }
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
  const float height = (sizes.below + sizes.row + sizes.above) / scale;
  sizes.band = scale * (std::ceil(height - kRounding) +
                        (glass ? kGlassClearance : kClearance));
  PlaceReach(sizes, conditions, scale);
  sizes.status_gap = scale * kStatusGap;
  sizes.status_text = scale * kStatusText;
  sizes.badge_text = scale * kBadgeText;
  sizes.badge_padding_x = scale * kBadgePaddingX;
  sizes.badge_padding_y = scale * kBadgePaddingY;
  sizes.badge_radius = scale * kBadgeRadius;
  sizes.minimum_track =
      kind.narrow ? scale * kNarrowTrack : scale * kMinimumAdTrackWidth;
  sizes.volume = sizes.box * kVolumeBoxes;
  return sizes;
}
}
