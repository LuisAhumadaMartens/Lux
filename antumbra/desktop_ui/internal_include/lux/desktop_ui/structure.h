#ifndef LUX_DESKTOP_UI_STRUCTURE_H_
#define LUX_DESKTOP_UI_STRUCTURE_H_

#include <cstddef>
#include <cstdint>
#include <numbers>

namespace lux::desktop_ui {

inline constexpr int kIconCellsPerRow = 8;
inline constexpr int kIconCellPadding = 4;
inline constexpr int kIconGridUnits = 24;
inline constexpr int kIconSupersample = 2;
inline constexpr int kIconMaxDensity = 4;
inline constexpr int kAnimationCells = 16;

inline constexpr int kGlyphAtlasSize = 1024;
inline constexpr int kGlyphPadding = 1;
inline constexpr int kCaptionGlyphAtlasSafetyDivisor = 4;
inline constexpr int kCaptionMinimumSafeAreaPercent = 80;
inline constexpr std::int64_t kCaptionDiagnosticIntervalMs = 5000;
inline constexpr float kCaptionEdgeThicknessFraction = 0.06F;
inline constexpr float kCaptionUnderlineOffset = 0.12F;
inline constexpr double kCaptionRegionScrollSeconds = 0.433;
inline constexpr float kCaptionUnderlineThickness = 0.0625F;
inline constexpr float kCaptionEdgeDiagonal = 0.70710678F;
inline constexpr float kCaptionDropShadowReach = 1.5F;

inline constexpr std::size_t kSpinnerDots = 8;

inline constexpr std::int64_t kMicrosecondsPerHour = 3'600'000'000;

inline constexpr float kBezierEpsilon = 0.0001F;

inline constexpr float kPi = std::numbers::pi_v<float>;

}

#endif
