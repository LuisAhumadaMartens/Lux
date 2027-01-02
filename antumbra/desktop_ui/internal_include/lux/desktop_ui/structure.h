#ifndef LUX_DESKTOP_UI_STRUCTURE_H_
#define LUX_DESKTOP_UI_STRUCTURE_H_

#include <array>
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
inline constexpr float kSeekKnobDiameter = 14.0F;
inline constexpr float kTvTrackScale = 1.5F;
inline constexpr float kFocusTrackGrowth = 3.0F;
inline constexpr float kIconRingGap = 1.0F;
inline constexpr float kIconRingRadius = 9.0F;
inline constexpr float kKeyboardFocusIconRoom = 6.0F;
inline constexpr float kKeyboardFocusSmallIconRoom = 5.0F;
inline constexpr float kKeyboardFocusTextRoom = 7.0F;
inline constexpr float kKeyboardFocusVolumeHalo = 5.0F;
inline constexpr float kKeyboardFocusVolumeHaloOpacity = 0.34F;
inline constexpr float kKeyboardWideShadowSigma = 8.0F;
inline constexpr float kKeyboardSmallShadowSigma = 7.0F;
inline constexpr float kKeyboardShadowOpacity = 0.3F;
inline constexpr float kTvFocusGrowth = 1.1F;
inline constexpr float kTvFocusSpread = 1.0F / 3.0F;
inline constexpr float kTvFocusShadowOffset = 4.0F;
inline constexpr float kTvFocusShadowSigma = 9.0F;
inline constexpr float kTvFocusShadowOpacity = 0.35F;
inline constexpr Rgba kTvFocusInk{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};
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
inline constexpr std::int64_t kCaptionsPopDurationUs = 160'000;
inline constexpr float kCaptionsPopScale = 0.78F;
inline constexpr float kCaptionsOffOpacity = 0.78F;
inline constexpr CubicBezier kCaptionsPopEase{
    .x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
inline constexpr std::int64_t kShadeDurationUs = 250'000;
inline constexpr std::int64_t kShadeHideDurationUs = 110'000;
inline constexpr std::int64_t kTvShadeDurationUs = 360'000;
inline constexpr std::int64_t kTvShadeHideDurationUs = 240'000;
inline constexpr Rgba kProgressRailColour{1, 1, 1, 1};
inline constexpr float kAdRailOpacity = 0.22F;
inline constexpr float kMinimumAdTrackWidth = 20.0F;
inline constexpr std::int64_t kClockSecondUs = 1'000'000;
inline constexpr Rgba kControlInkColour{1, 1, 1, 1};
inline constexpr Rgba kControlShadowColour{0, 0, 0, 1};

inline constexpr float kControlBox = 24.0F;
inline constexpr float kTvControlScale = 1.5F;
inline constexpr float kCompactBarWidth = 620.0F;
inline constexpr float kSmallBarWidth = 480.0F;
inline constexpr float kSmallRowGapScale = 0.75F;
inline constexpr float kTouchButtonGap = 23.0F;
inline constexpr float kSmallTouchButtonGap = 20.0F;
inline constexpr float kTouchButtonReach = 12.0F;

struct ButtonReach {
  float above = 0;
  float across = 0;
  float below = 0;
};

inline constexpr ButtonReach kPointerReachTrim{
    .above = 0, .across = 2, .below = 0};
inline constexpr ButtonReach kTouchReachTrim{
    .above = 2, .across = 1, .below = -2};
inline constexpr ButtonReach kEdgeTouchButton{
    .above = 20, .across = 11, .below = 3};
inline constexpr ButtonReach kEdgeTouchClock{
    .above = 20, .across = 8, .below = 4};
inline constexpr ButtonReach kEdgeTouchBadge{
    .above = 20, .across = 8, .below = 6};
struct SeekReach {
  float above = 0;
  float below = 0;
};

inline constexpr SeekReach kPointerSeekReach{.above = 14, .below = 14};
inline constexpr SeekReach kTouchSeekReach{.above = 26, .below = 14};
inline constexpr SeekReach kSplitSeekReach{.above = 12, .below = 16};
inline constexpr float kEdgeSeekReach = 46.0F;
inline constexpr float kEdgeTouchLift = 9.0F;
inline constexpr float kTouchRowGap = 18.0F;
inline constexpr float kGlassBarTop = 12.0F;
inline constexpr float kEdgeTrackInset = 17.0F;
inline constexpr float kPortraitEdgeTrackInset = 23.0F;
inline constexpr float kTimeLineHeight = 1.35F;
inline constexpr float kTimeSeparatorMargin = 6.0F;
inline constexpr float kTimeSeparatorOpacity = 0.75F;

inline constexpr float kLiveBadgeFont = 10.5F;
inline constexpr float kLiveBadgeTracking = 0.04F;
inline constexpr float kLiveBadgeBorder = 1.5F;
inline constexpr float kLiveBadgeStart = 6.0F + kLiveBadgeBorder;
inline constexpr float kLiveBadgeEnd = 7.0F + kLiveBadgeBorder;
inline constexpr float kLiveBadgeDot = 7.0F;
inline constexpr float kLiveBadgeGap = 5.0F;
inline constexpr float kLiveBadgeHeight =
    kLiveBadgeFont + (2 * (4.0F + kLiveBadgeBorder));
inline constexpr float kLiveBadgeRadius = 6.0F;
inline constexpr float kLiveBadgeOutlineOpacity = 0.62F;
inline constexpr float kLiveBadgeTextOpacity = 0.78F;
inline constexpr float kLiveBadgeDotOpacity = 0.6F;
inline constexpr float kTvLiveBadgeEdgeOpacity = 0.2F;
inline constexpr float kTvLiveBadgeFocusScale = 1.12F;
inline constexpr float kTvLiveBadgeFocusSpread = 4.0F;
inline constexpr float kTvLiveBadgeShadowOffset = 4.0F;
inline constexpr float kTvLiveBadgeShadowSigma = 8.0F;
inline constexpr float kTvLiveBadgeShadowOpacity = 0.3F;
inline constexpr Rgba kLiveBadgeWhite{1, 1, 1, 1};
inline constexpr Rgba kLiveBadgeInk{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};
inline constexpr Rgba kLiveBadgeRed{240.0F / 255, 49.0F / 255, 74.0F / 255, 1};
inline constexpr float kHdrBadgeFont = 10.0F;
inline constexpr float kHdrBadgeTracking = 0.04F;
inline constexpr float kHdrBadgePaddingX = 5.0F;
inline constexpr float kHdrBadgePaddingY = 3.0F;
inline constexpr ButtonReach kHdrBadgeReach{
    .above = 12.0F, .across = 8.0F, .below = 12.0F};
inline constexpr float kHdrBadgeRemoteOpacity = 0.2F;
inline constexpr float kHdrBadgeFocusScale = 1.12F;
inline constexpr float kHdrBadgeFocusRing = 4.0F;
inline constexpr float kHdrBadgeShadowOffset = 4.0F;
inline constexpr float kHdrBadgeShadowSigma = 16.0F;
inline constexpr float kHdrBadgeShadowOpacity = 0.3F;
inline constexpr float kLiveClockCells = 4.6F;
inline constexpr float kLiveClockLongCells = 5.4F;
inline constexpr float kLiveClockHourCells = 7.4F;
inline constexpr std::int64_t kLiveClockTwoDigitMinutes = 600'000'000;
inline constexpr float kLiveClockFont = 13.5F;
inline constexpr float kLiveClockSeparatorMargin = 8.0F;
inline constexpr float kLiveClockSeparatorOpacity = 0.6F;
inline constexpr std::int64_t kLiveClockRoundingUs = 500'000;

inline constexpr float kControlShadowOffset = 1.0F;
inline constexpr float kIconShadowSigma = 1.0F;
inline constexpr float kIconShadowOpacity = 0.4F;
inline constexpr float kTimeShadowSigma = 1.5F;
inline constexpr float kTimeShadowOpacity = 0.45F;
inline constexpr float kLiveEdgeClockOpacity = 0.62F;
inline constexpr float kPlayedShadowSigma = 2.0F;
inline constexpr float kPlayedShadowOpacity = 0.25F;
inline constexpr float kKnobShadowOffset = 2.0F;
inline constexpr float kKnobShadowSigma = 3.0F;
inline constexpr float kKnobShadowOpacity = 0.5F;

struct GlassPanel {
  float side = 0;
  float bottom = 0;
  float block = 0;
  float inline_side = 0;
  float radius = 0;
};

inline constexpr GlassPanel kWideGlassPanel{
    .side = 20, .bottom = 16, .block = 12, .inline_side = 18, .radius = 18};
inline constexpr GlassPanel kPortraitGlassPanel{
    .side = 12, .bottom = 12, .block = 12, .inline_side = 14, .radius = 18};
inline constexpr GlassPanel kSmallGlassPanel{
    .side = 8, .bottom = 8, .block = 9, .inline_side = 12, .radius = 14};
inline constexpr float kGlassBorderOpacity = 0.16F;
inline constexpr float kGlassNearBorderOpacity = 0.1F;
inline constexpr float kGlassNearTint = 0.42F / 0.64F;
inline constexpr float kGlassNearBlur = 12.0F;
inline constexpr float kGlassShadowOffset = 10.0F;
inline constexpr float kGlassShadowSigma = 15.0F;
inline constexpr float kGlassShadowOpacity = 0.4F;
inline constexpr std::int64_t kGlassDurationUs = 220'000;

struct CaptionHeights {
  float plain = 0;
  float glass = 0;
};

inline constexpr float kCaptionRest = 24.0F;
inline constexpr float kSmallCaptionRest = 12.0F;
inline constexpr float kSmallThreeRowCaptions = 72.0F;
inline constexpr float kCompactGlassRowCaptions = 92.0F;
inline constexpr CaptionHeights kSmallTwoRowCaptions{.plain = 58, .glass = 74};
inline constexpr CaptionHeights kSmallOneRowCaptions{.plain = 48, .glass = 58};
inline constexpr CaptionHeights kFixedLiveCaptions{.plain = 62, .glass = 84};
inline constexpr CaptionHeights kPortraitRewindCaptions{.plain = 100,
                                                        .glass = 112};
inline constexpr CaptionHeights kCompactRewindCaptions{.plain = 82,
                                                       .glass = 96};
inline constexpr float kTouchEdgeCardLift = 30.0F;
inline constexpr float kTouchPortraitLiveCaptionLift = 24.0F;
inline constexpr float kNarrowLiveCaptionLift = 12.0F;
inline constexpr float kCompactCaptionText = 15.0F;
inline constexpr float kSmallCaptionText = 13.0F;
inline constexpr float kNarrowCaptionText = 12.0F;
inline constexpr std::int64_t kRewindWindowUs = 30'000'000;

struct CentrePlayTier {
  float below = 0;
  float box = 0;
  float bare_icon = 0;
  float disc_icon = 0;
  float centre = 0.5F;
};

inline constexpr CentrePlayTier kWideCentrePlay{
    .below = 0, .box = 72, .bare_icon = 72, .disc_icon = 36, .centre = 0.5F};
inline constexpr auto kNarrowCentrePlay = std::to_array<CentrePlayTier>({
    {.below = 340, .box = 0, .bare_icon = 0, .disc_icon = 0, .centre = 0.5F},
    {.below = 480,
     .box = 56,
     .bare_icon = 52,
     .disc_icon = 28,
     .centre = 0.41F},
    {.below = 620, .box = 56, .bare_icon = 54, .disc_icon = 30, .centre = 0.5F},
});
inline constexpr float kEdgeCentrePlayIcon = 60.0F;
inline constexpr float kMinimalDiscIcon = 28.0F;
inline constexpr float kSmallSpinnerWidth = 480.0F;
inline constexpr float kSmallestSpinnerWidth = 240.0F;
inline constexpr float kSmallSpinner = 40.0F;
inline constexpr float kSmallestSpinner = 28.0F;
inline constexpr Rgba kAdDotColour{1.0F, 200.0F / 255, 61.0F / 255, 1.0F};
inline constexpr float kAdDotRest = 8.0F;
inline constexpr float kAdDotAwake = 9.0F;
inline constexpr float kAdDotGrowth = 1.0F;
inline constexpr float kAdDotGap = 2.5F;
inline constexpr float kEdgeAdDotWidth = 1.5F;
inline constexpr float kEdgeAdDotHeight = 0.75F;
inline constexpr std::int64_t kAdDotDurationUs = 160'000;
inline constexpr float kCentrePlayHiddenScale = 0.85F;
inline constexpr std::int64_t kCentrePlayDurationUs = 200'000;
inline constexpr float kCentrePlayShadowOffset = 3.0F;
inline constexpr float kCentrePlayShadowSigma = 5.0F;
inline constexpr float kCentrePlayShadowOpacity = 0.35F;
inline constexpr float kCentrePlayBlur = 16.0F;
inline constexpr Rgba kCentrePlayDisc{16.0F / 255, 18.0F / 255, 30.0F / 255,
                                      0.62F};
inline constexpr Rgba kCentrePlayBorder{1, 1, 1, 0.16F};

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
