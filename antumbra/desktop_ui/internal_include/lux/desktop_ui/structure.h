#ifndef LUX_DESKTOP_UI_STRUCTURE_H_
#define LUX_DESKTOP_UI_STRUCTURE_H_

#include <cstddef>
#include <cstdint>
#include <numbers>

#include "lux/desktop_ui/geometry.h"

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
inline constexpr float kCaptionMarkScale = 0.5F;
inline constexpr float kCaptionMarkCircle = 0.6F;
inline constexpr float kCaptionMarkDot = 0.3F;
inline constexpr float kCaptionMarkSesameWidth = 0.3F;
inline constexpr float kCaptionMarkSesameLength = 0.7F;
inline constexpr float kCaptionMarkSesameTurn = -0.5235988F;
inline constexpr float kCaptionMarkStroke = 0.1F;
inline constexpr double kCaptionShearDegreesPerPercent = -0.9;
inline constexpr char32_t kAsciiEnd = 0x80;
inline constexpr char32_t kNoBreakSpace = 0xA0;
inline constexpr char32_t kGeneralPunctuationBegin = 0x2000;
inline constexpr char32_t kGeneralPunctuationEnd = 0x206F;
inline constexpr char32_t kCjkSymbolsBegin = 0x3000;
inline constexpr char32_t kCjkPunctuationEnd = 0x3003;
inline constexpr char32_t kCjkBracketsBegin = 0x3008;
inline constexpr char32_t kCjkBracketsEnd = 0x301F;
inline constexpr char32_t kFullwidthPunctuationBegin = 0xFF01;
inline constexpr char32_t kFullwidthPunctuationEnd = 0xFF0F;
inline constexpr char32_t kFullwidthColonBegin = 0xFF1A;
inline constexpr char32_t kFullwidthColonEnd = 0xFF20;
inline constexpr char32_t kFullwidthBracketBegin = 0xFF3B;
inline constexpr char32_t kFullwidthBracketEnd = 0xFF40;
inline constexpr char32_t kFullwidthBraceBegin = 0xFF5B;
inline constexpr char32_t kFullwidthBraceEnd = 0xFF65;
inline constexpr unsigned kUtf8ContinuationMask = 0x3FU;
inline constexpr unsigned kUtf8ContinuationBits = 6;
inline constexpr unsigned kUtf8TwoByteLead = 0xC0U;
inline constexpr unsigned kUtf8ThreeByteLead = 0xE0U;
inline constexpr unsigned kUtf8FourByteLead = 0xF0U;
inline constexpr unsigned kUtf8FiveByteLead = 0xF8U;
inline constexpr unsigned kUtf8TwoByteMask = 0x1FU;
inline constexpr unsigned kUtf8ThreeByteMask = 0x0FU;
inline constexpr unsigned kUtf8FourByteMask = 0x07U;
inline constexpr double kDegreesPerHalfTurn = 180.0;
inline constexpr float kCaptionEdgeDiagonal = 0.70710678F;
inline constexpr float kCaptionDropShadowReach = 1.5F;

inline constexpr std::size_t kSpinnerDots = 8;

inline constexpr std::int64_t kMicrosecondsPerHour = 3'600'000'000;

inline constexpr float kBezierEpsilon = 0.0001F;

inline constexpr CubicBezier kChromeEase{
    .x1 = 0.25, .y1 = 0.1, .x2 = 0.25, .y2 = 1};
inline constexpr float kChromeProximityStart = 0.66F;
inline constexpr float kTrackHoverSide = 4.0F;
inline constexpr float kTrackHoverVertical = 14.0F;
inline constexpr float kAwakeRailOpacity = 0.3F;
inline constexpr float kTvRailMinimumOpacity = 0.2F;
inline constexpr float kTvFocusRailOpacity = 0.36F;
inline constexpr float kSeekBufferOpacity = 0.26F;
inline constexpr float kSeekPreviewOpacity = 0.25F;
inline constexpr float kSeekKnobDiameter = 14.0F;
inline constexpr float kTvTrackScale = 1.5F;
inline constexpr float kFocusTrackGrowth = 3.0F;
inline constexpr float kTvFocusKnobHalo = 5.0F;
inline constexpr float kTvFocusKnobHaloOpacity = 0.3F;
inline constexpr float kTouchDragKnobScale = 1.6F;
inline constexpr float kTvFocusKnobScale = 1.5F;
inline constexpr float kEdgeTouchDragKnobScale = 1.4F;
inline constexpr float kEdgeTvFocusKnobScale = 1.15F;
inline constexpr float kEdgeSeekKnobWidth = 26.0F;
inline constexpr float kEdgeSeekKnobHeight = 14.0F;
inline constexpr float kSmallestChromeWidth = 240.0F;
inline constexpr float kShadeMiddleOpacity = 0.26F;
inline constexpr float kShadeBottomOpacity = 0.68F;
inline constexpr std::int64_t kTrackHeightDurationUs = 160'000;
inline constexpr std::int64_t kRailOpacityDurationUs = 200'000;
inline constexpr std::int64_t kKnobScaleDurationUs = 150'000;
inline constexpr std::int64_t kShadeDurationUs = 250'000;
inline constexpr std::int64_t kShadeHideDurationUs = 110'000;
inline constexpr std::int64_t kTvShadeDurationUs = 360'000;
inline constexpr std::int64_t kTvShadeHideDurationUs = 240'000;
inline constexpr Rgba kProgressRailColour{1, 1, 1, 1};
inline constexpr Rgba kControlShadowColour{0, 0, 0, 1};

inline constexpr float kControlBox = 24.0F;
inline constexpr float kTvControlScale = 1.5F;
inline constexpr float kCompactBarWidth = 620.0F;
inline constexpr float kSmallBarWidth = 480.0F;
inline constexpr float kSmallRowGapScale = 0.75F;
inline constexpr float kTouchButtonGap = 23.0F;
inline constexpr float kTouchRowGap = 18.0F;
inline constexpr float kTouchEdgeLift = 32.0F;
inline constexpr float kGlassBarTop = 12.0F;
inline constexpr float kEdgeTrackInset = 17.0F;
inline constexpr float kPortraitEdgeTrackInset = 23.0F;
inline constexpr float kTimeLineHeight = 1.35F;
inline constexpr float kTimeSeparatorMargin = 6.0F;
inline constexpr float kTimeSeparatorOpacity = 0.75F;

inline constexpr float kControlShadowOffset = 1.0F;
inline constexpr float kIconShadowSigma = 1.0F;
inline constexpr float kIconShadowOpacity = 0.4F;
inline constexpr float kTimeShadowSigma = 1.5F;
inline constexpr float kTimeShadowOpacity = 0.45F;
inline constexpr float kPlayedShadowSigma = 2.0F;
inline constexpr float kPlayedShadowOpacity = 0.25F;
inline constexpr float kKnobShadowOffset = 2.0F;
inline constexpr float kKnobShadowSigma = 3.0F;
inline constexpr float kKnobShadowOpacity = 0.5F;

inline constexpr float kPi = std::numbers::pi_v<float>;

struct BarLimits {
  float gap = 0;
  float button_gap = 0;
  float side = 0;
  float bottom = 0;
  float text = 0;
};

inline constexpr BarLimits kPortraitBar{
    .gap = 12, .button_gap = 16, .side = 16, .bottom = 18, .text = 0};
inline constexpr BarLimits kCompactBar{
    .gap = 14, .button_gap = 16, .side = 18, .bottom = 14, .text = 13};
inline constexpr BarLimits kSmallBar{
    .gap = 11, .button_gap = 14, .side = 12, .bottom = 10, .text = 12};

}

#endif
