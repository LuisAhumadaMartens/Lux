#ifndef LUX_DESKTOP_UI_SKIP_STYLE_H_
#define LUX_DESKTOP_UI_SKIP_STYLE_H_

#include <array>
#include <cstdint>
#include <numbers>

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

inline constexpr float kSkipWideSize = 72;
inline constexpr float kSkipEdgeSize = 64;
inline constexpr float kSkipStatisticsSize = 62;
inline constexpr float kSkipSmallestSize = 24;
inline constexpr float kSkipUprightSide = 0.19F;
inline constexpr float kSkipNarrowClearance = 14;
inline constexpr float kSkipStatisticsTop = 0.52F;
inline constexpr float kSkipUprightStatisticsTop = 0.64F;
inline constexpr float kSkipStatisticsOverlap = 6;
inline constexpr float kSkipNumber = 0.5F;
inline constexpr float kSkipDiscNumber = 0.32F;
inline constexpr float kSkipInner = 0.27F;
inline constexpr float kSkipDiscInner = 0.2F;
inline constexpr float kSkipLongNumber = 0.82F;
inline constexpr int kSkipLongAbove = 99;
inline constexpr float kSkipDiscRing = 0.76F;
inline constexpr float kSkipRingLift = 0.054167F;
inline constexpr float kSkipRingBox = 24;
inline constexpr float kSkipHaloBleed = 4;
inline constexpr float kSkipShadowSigma = 2.5F;
inline constexpr float kSkipHeavyStrike = 0.020833F;
inline constexpr int kSkipHeavyWeight = 800;
inline constexpr int kSkipLayers = 18;
inline constexpr float kSkipHaloWidening = 8;
inline constexpr float kSkipHaloStep = 0.45F;
inline constexpr float kSkipHaloOpacity = 0.003F;
inline constexpr float kSkipHaloOpacityStep = 0.0011F;
inline constexpr float kSkipListArrival = 18;
inline constexpr float kSkipDrawerArrival = 46;
inline constexpr float kSkipSheetScale = 0.9F;
inline constexpr float kSkipNudge = 9;
inline constexpr float kSkipTurnRadians = 48 * std::numbers::pi_v<float> / 180;
inline constexpr float kSkipBeatPeak = 0.4F;
inline constexpr float kSkipShadowOffset = 3;
inline constexpr std::int64_t kSkipArriveUs = 160'000;
inline constexpr std::int64_t kSkipFadeUs = 200'000;
inline constexpr std::int64_t kSkipTurnUs = 420'000;
inline constexpr std::int64_t kSkipNudgeUs = 340'000;

inline constexpr CubicBezier kSkipArriveEase{
    .x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
inline constexpr CubicBezier kSkipBeatEase{
    .x1 = 0.3, .y1 = 0, .x2 = 0.2, .y2 = 1};
inline constexpr CubicBezier kSkipFadeEase{
    .x1 = 0.25, .y1 = 0.1, .x2 = 0.25, .y2 = 1};

struct SkipStroke {
  float bar_up_to = 0;
  float ring = 0;
  int weight = 0;
};

inline constexpr std::array<SkipStroke, 4> kSkipStrokes{{
    {.bar_up_to = 4, .ring = 1.55F, .weight = 600},
    {.bar_up_to = 5, .ring = 1.8F, .weight = 700},
    {.bar_up_to = 6, .ring = 2.05F, .weight = 700},
    {.bar_up_to = 1000, .ring = 2.05F, .weight = 800},
}};

inline constexpr Rgba kSkipColour{1, 1, 1, 1};
inline constexpr Rgba kSkipHaloColour{0, 0, 0, 1};
inline constexpr Rgba kSkipShadowColour{0, 0, 0, 0.4F};

}

#endif
