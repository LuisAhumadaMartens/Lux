#include "penumbra/desktop/video/glass_backdrop.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "penumbra/desktop/video/ambient_fill.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::desktop {
namespace {

std::array<float, 4> Premultiplied(const std::array<float, 4>& colour,
                                   float opacity) {
  const float alpha = std::clamp(colour.at(3), 0.0F, 1.0F) * opacity;
  const auto channel = [alpha](float value) {
    return std::clamp(value, 0.0F, 1.0F) * alpha;
  };
  return {channel(colour.at(0)), channel(colour.at(1)), channel(colour.at(2)),
          alpha};
}

}

bool GlassMaySample(const AmbientConditions& conditions) {
  return !conditions.reduced_transparency && !conditions.high_contrast &&
         !conditions.low_memory;
}

GlassLook PlanGlassLook(const OverlayGlass& glass, bool can_sample) {
  GlassLook look;
  if (!can_sample) {
    look.solid = Premultiplied(glass.fallback, glass.opacity);
    return look;
  }
  look.backdrop_opacity = glass.opacity;
  look.filter.blur_percent = glass.filter.blur_percent;
  const size_t count = std::min<size_t>(glass.filter.operation_count,
                                        glass.filter.operations.size());
  for (size_t index = 0; index < count; ++index) {
    const VideoFilterOperation& operation = glass.filter.operations.at(index);
    if (operation.kind == VideoFilterKind::kOpacity) {
      look.backdrop_opacity *= std::clamp(operation.amount, 0.0F, 1.0F);
      continue;
    }
    look.filter.operations.at(look.filter.operation_count) = operation;
    ++look.filter.operation_count;
  }
  look.solid = Premultiplied(glass.tint, glass.opacity);
  return look;
}

PixelRect PlaceInGlass(const PixelRect& on_target, const PixelRect& box,
                       PixelSize working) {
  if (box.width <= 0 || box.height <= 0) {
    return PixelRect{};
  }
  const auto scale = [](int64_t value, int32_t from, int32_t to) {
    return static_cast<int32_t>(
        std::llround(static_cast<double>(value) * to / from));
  };
  const int32_t left = scale(static_cast<int64_t>(on_target.x) - box.x,
                             box.width, working.width);
  const int32_t top = scale(static_cast<int64_t>(on_target.y) - box.y,
                            box.height, working.height);
  const int32_t right =
      scale(static_cast<int64_t>(on_target.x) + on_target.width - box.x,
            box.width, working.width);
  const int32_t bottom =
      scale(static_cast<int64_t>(on_target.y) + on_target.height - box.y,
            box.height, working.height);
  return PixelRect{
      .x = left, .y = top, .width = right - left, .height = bottom - top};
}

VideoPlacement PlaceGlassSample(const VideoPlacement& on_target,
                                const PixelRect& box, PixelSize working) {
  return VideoPlacement{
      .picture = PlaceInGlass(on_target.picture, box, working),
      .visible =
          IntersectPixelRects(PlaceInGlass(on_target.visible, box, working),
                              PixelRect{.x = 0,
                                        .y = 0,
                                        .width = working.width,
                                        .height = working.height})};
}

}
