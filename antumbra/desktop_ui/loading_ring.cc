#include "lux/desktop_ui/loading_ring.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/structure.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr float kCompactRingDisc = 46;
constexpr float kFullTurn = 360.0F;

const RingTier& TierFor(float across, bool upright) {
  if (upright) {
    return kWideRingTier;
  }
  for (const RingTier& tier : kRingTiers) {
    if (across < tier.below) {
      return tier;
    }
  }
  return kWideRingTier;
}

}

bool DiscCentrePlay(umbra::ui::CentrePlay kind) {
  return kind == umbra::ui::CentrePlay::kDisc ||
         kind == umbra::ui::CentrePlay::kGlass;
}

RingPlacement PlaceLoadingRing(const RingConditions& conditions) {
  const float scale = conditions.tv ? kTvControlScale : 1.0F;
  const auto [width, height] = conditions.viewport;
  const RingTier& tier = TierFor(width / scale, conditions.upright);
  const bool disc = DiscCentrePlay(conditions.kind);
  float area = tier.bare;
  if (disc) {
    area = tier.disc;
  } else if (conditions.edge && tier.edge > 0) {
    area = tier.edge;
  }
  const float centre = conditions.tall_bar && tier.tall_centre > 0
                           ? tier.tall_centre
                           : tier.centre;
  const float span = 2 * (kRingRadius + (kRingLine / 2));
  const float box = conditions.compact_messages && !conditions.tv
                        ? kCompactRingDisc
                        : tier.box;
  return RingPlacement{.centre = Point{width / 2, height * centre},
                       .area = area * scale,
                       .height = area * span / kRingDrawing * scale,
                       .line = area * kRingLine / kRingDrawing * scale,
                       .disc = disc ? box * scale : 0,
                       .gap = kRingTextGap * scale};
}

bool TallRingBar(bool glass, std::size_t rows, bool live_rewind) {
  return (glass && rows >= 2) || (live_rewind && (glass || rows >= 3));
}

std::optional<RingPlacement> ThemedLoadingRing(const LayoutInput& input,
                                               bool upright) {
  const umbra::ui::ViewModel& view_model = *input.view_model;
  const umbra::ui::CentrePlay kind = view_model.layout.centre_play;
  if (!view_model.layout.active || kind == umbra::ui::CentrePlay::kNone) {
    return std::nullopt;
  }
  const auto& regions = view_model.layout.regions;
  const auto bottom =
      std::ranges::find(regions, "bottom", &umbra::ui::LayoutRegionView::name);
  const bool edge = std::ranges::any_of(
      regions, [](const auto& region) { return region.name == "edge"; });
  const auto& seek_bar = view_model.seek_bar;
  const bool rewind =
      seek_bar.live &&
      seek_bar.window_end_us - seek_bar.window_start_us >= kRewindWindowUs;
  const bool glass = view_model.layout.glass != umbra::ui::ControlGlass::kFull;
  return PlaceLoadingRing(RingConditions{
      .viewport = input.viewport,
      .kind = kind,
      .tv = view_model.modes.layout == umbra::ui::Layout::kTv,
      .upright = upright,
      .edge = edge,
      .tall_bar = TallRingBar(
          glass, bottom == regions.end() ? 0 : bottom->rows.size(), rewind),
      .compact_messages = view_model.modes.compact_messages &&
                          IsNarrowLandscape(input.viewport)});
}

SpinnerLayout RingSpinner(const RingPlacement& ring) {
  SpinnerLayout spinner;
  spinner.centre = ring.centre;
  spinner.side = ring.area;
  spinner.radius = ring.area / 2;
  spinner.themed = true;
  spinner.ring = true;
  spinner.ring_height = ring.height;
  spinner.ring_gap = ring.gap;
  spinner.disc = ring.disc;
  return spinner;
}

float ReducedRingTurnDegrees(std::int64_t now_us) {
  const std::int64_t into =
      ((now_us % kReducedRingTurnUs) + kReducedRingTurnUs) % kReducedRingTurnUs;
  return kFullTurn * static_cast<float>(into) /
         static_cast<float>(kReducedRingTurnUs);
}

void DrawRingShadow(DrawList& list, const RingPlacement& ring, float alpha) {
  if (alpha <= 0) {
    return;
  }
  const float unit = ring.area / kRingDrawing;
  const float line = kRingLine * unit;
  const float radius = (kRingRadius * unit) + (line / 2);
  const float sigma = kRingShadowSigma;
  for (const ShadowTap& tap : kShadowTaps) {
    const Point centre{ring.centre.x + (tap.x * sigma),
                       ring.centre.y + kRingShadowOffset + (tap.y * sigma)};
    const Rect circle{centre.x - radius, centre.y - radius, 2 * radius,
                      2 * radius};
    list.StrokeRoundedRect(
        circle, radius, line,
        Rgba{0, 0, 0, ShadowTapAlpha(kRingShadowOpacity * alpha, tap)});
  }
}

}
