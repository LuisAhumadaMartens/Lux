#ifndef LUX_DESKTOP_UI_LOADING_RING_H_
#define LUX_DESKTOP_UI_LOADING_RING_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/player_widths.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {

struct LayoutInput;
struct SpinnerLayout;

inline constexpr float kRingDrawing = 24.0F;
inline constexpr float kRingRadius = 7.0F;
inline constexpr float kRingLine = 2.4F;
inline constexpr float kRingArcDegrees = 288.0F;
inline constexpr std::int64_t kRingFadeUs = 160'000;
inline constexpr std::int64_t kReducedRingTurnUs = 3'000'000;
inline constexpr float kRingTextGap = 10.0F;
inline constexpr float kRingShadowOffset = 3.0F;
inline constexpr float kRingShadowSigma = 5.0F;
inline constexpr float kRingShadowOpacity = 0.35F;

struct RingTier {
  float below = 0;
  float bare = 0;
  float edge = 0;
  float disc = 0;
  float box = 0;
  float centre = 0;
  float tall_centre = 0;
};

inline constexpr auto kRingTiers = std::to_array<RingTier>({
    {.below = kMinimalPlayerWidth,
     .bare = kMinimalPlayIconSize,
     .disc = 28,
     .box = kMinimalPlaySize,
     .centre = kMinimalPlayCentreRatio},
    {.below = kNarrowPlayerWidth,
     .bare = 42,
     .disc = 28,
     .box = 0,
     .centre = 0.37F,
     .tall_centre = 0.28F},
    {.below = kSmallPlayerWidth,
     .bare = 52,
     .disc = 28,
     .box = 56,
     .centre = 0.41F},
    {.below = kCompactPlayerWidth,
     .bare = 54,
     .disc = 30,
     .box = 56,
     .centre = 0.5F},
});
inline constexpr RingTier kWideRingTier{
    .below = 0, .bare = 72, .edge = 60, .disc = 36, .box = 72, .centre = 0.5F};

struct RingConditions {
  Size viewport;
  umbra::ui::CentrePlay kind = umbra::ui::CentrePlay::kBare;
  bool tv = false;
  bool upright = false;
  bool edge = false;
  bool tall_bar = false;
  bool compact_messages = false;
};

struct RingPlacement {
  Point centre;
  float area = 0;
  float height = 0;
  float line = 0;
  float disc = 0;
  float gap = 0;

  friend bool operator==(const RingPlacement&, const RingPlacement&) = default;
};

[[nodiscard]] bool DiscCentrePlay(umbra::ui::CentrePlay kind);
[[nodiscard]] RingPlacement PlaceLoadingRing(const RingConditions& conditions);
[[nodiscard]] bool TallRingBar(bool glass, std::size_t rows, bool live_rewind);
[[nodiscard]] std::optional<RingPlacement> ThemedLoadingRing(
    const LayoutInput& input, bool upright);
[[nodiscard]] SpinnerLayout RingSpinner(const RingPlacement& ring);
[[nodiscard]] float ReducedRingTurnDegrees(std::int64_t now_us);
void DrawRingShadow(DrawList& list, const RingPlacement& ring, float alpha);

}

#endif
