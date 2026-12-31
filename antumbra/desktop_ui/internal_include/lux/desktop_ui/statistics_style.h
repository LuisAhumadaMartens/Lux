#ifndef LUX_DESKTOP_UI_STATISTICS_STYLE_H_
#define LUX_DESKTOP_UI_STATISTICS_STYLE_H_

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/structure.h"

namespace lux::desktop_ui {

inline constexpr float kStatisticsSquare = 58;
inline constexpr float kStatisticsSquarePortrait = 50;
inline constexpr float kStatisticsSquareSmall = 38;
inline constexpr float kStatisticsSquareNarrow = 32;
inline constexpr float kStatisticsSquareGapSmall = 6;
inline constexpr float kStatisticsSquareRadiusSmall = 11;
inline constexpr float kStatisticsArrowSmall = 22;
inline constexpr float kStatisticsCodeGapSmall = 12;
inline constexpr float kStatisticsCodeGapNarrow = 5;
inline constexpr float kStatisticsSwipeFontSmall = 12.5F;
inline constexpr float kStatisticsSwipeFontNarrow = 11.5F;
inline constexpr float kStatisticsSquareGap = 10;
inline constexpr float kStatisticsSquareRadius = 16;
inline constexpr float kStatisticsSquareBorder = 2;
inline constexpr float kStatisticsArrow = 32;
inline constexpr float kStatisticsArrowShare = 0.6F;
inline constexpr float kStatisticsCodeGap = 22;
inline constexpr float kStatisticsSwipeFont = 14;
inline constexpr float kStatisticsSwipeAlpha = 0.75F;
inline constexpr float kStatisticsSwipeShadowOffset = 1;
inline constexpr float kStatisticsSwipeShadowSigma = 2;
inline constexpr float kStatisticsWinLift = -6;
inline constexpr float kStatisticsWinGlow = 26;
inline constexpr float kStatisticsShake = 9;
inline constexpr float kStatisticsPopScale = 0.8F;
inline constexpr float kStatisticsPopUs = 160'000;
inline constexpr float kStatisticsWinUs = 500'000;
inline constexpr float kStatisticsShakeUs = 320'000;
inline constexpr float kStatisticsHoldAnimationUs = 4'400'000;
inline constexpr float kStatisticsHoldFade = 0.18F;
inline constexpr CubicBezier kStatisticsHoldEase{
    .x1 = 0.42F, .y1 = 0, .x2 = 1, .y2 = 1};
inline constexpr Rgba kStatisticsEdge{1, 1, 1, 0.55F};
inline constexpr Rgba kStatisticsSquareFill{6.0F / 255, 9.0F / 255, 20.0F / 255,
                                            0.45F};
inline constexpr Rgba kStatisticsSquareGlassFill{16.0F / 255, 18.0F / 255,
                                                 30.0F / 255, 0.62F};
inline constexpr Rgba kStatisticsMarkInk{12.0F / 255, 16.0F / 255, 32.0F / 255,
                                         1};
inline constexpr Rgba kStatisticsHint{1, 1, 1, 0.35F};
inline constexpr Rgba kStatisticsWrong{1, 125.0F / 255, 146.0F / 255, 1};
inline constexpr Rgba kStatisticsShadeInner{4.0F / 255, 6.0F / 255, 16.0F / 255,
                                            0.60F};
inline constexpr Rgba kStatisticsShadeOuter{4.0F / 255, 6.0F / 255, 16.0F / 255,
                                            0.28F};
inline constexpr int kStatisticsShadeSteps = 24;

inline constexpr float kStatisticsInset = 18;
inline constexpr float kStatisticsInsetCompact = 10;
inline constexpr float kStatisticsBarReserve = 72;
inline constexpr float kStatisticsClearance = 14;
inline constexpr float kStatisticsRadius = 16;
inline constexpr Rgba kStatisticsFill{10.0F / 255, 12.0F / 255, 22.0F / 255,
                                      0.90F};
inline constexpr Rgba kStatisticsFillSmall{8.0F / 255, 10.0F / 255, 20.0F / 255,
                                           0.93F};
inline constexpr Rgba kStatisticsInk{1, 1, 1, 1};
inline constexpr float kStatisticsTermAlpha = 0.66F;
inline constexpr float kStatisticsNameAlpha = 0.72F;
inline constexpr float kStatisticsAxisAlpha = 0.6F;
inline constexpr float kStatisticsTvFont = 13;
inline constexpr float kStatisticsLineHeight = 1.35F;
inline constexpr float kStatisticsRowGap = 1.5F;
inline constexpr float kStatisticsLabelBelow = 3;
inline constexpr float kStatisticsAxisFont = 10.5F;
inline constexpr float kStatisticsAxisLift = 4;
inline constexpr float kStatisticsMarkWidth = 10;
inline constexpr float kStatisticsMarkLine = 2;
inline constexpr float kStatisticsMarkArea = 8;
inline constexpr float kStatisticsMarkRadius = 2;
inline constexpr float kStatisticsStallWidth = 3;
inline constexpr float kStatisticsStallHeight = 10;
inline constexpr Rgba kStatisticsStall{240.0F / 255, 49.0F / 255, 74.0F / 255,
                                       1};
inline constexpr float kStatisticsStallAlpha = 0.8F;
inline constexpr float kStatisticsLineAlpha = 0.92F;
inline constexpr float kStatisticsKeyAreaAlpha = 0.34F;
inline constexpr float kStatisticsAreaAlpha = 0.14F;
inline constexpr float kStatisticsQualityAlpha = 0.3F;
inline constexpr float kStatisticsPlotRadius = 6;
inline constexpr float kStatisticsPlotFill = 0.055F;
inline constexpr float kStatisticsPlotBase = 0.22F;
inline constexpr float kStatisticsPlotLine = 2;
inline constexpr float kStatisticsReadingWidth = 1;
inline constexpr float kStatisticsReadingAlpha = 0.75F;
inline constexpr float kStatisticsPlotRise = 0.9F;
inline constexpr float kStatisticsAction = 22;
inline constexpr float kStatisticsActionIcon = 17;
inline constexpr float kStatisticsActionInset = 8;
inline constexpr float kStatisticsActionSecond = 42;
inline constexpr float kStatisticsActionReach = 10;
inline constexpr float kStatisticsActionSpace = 34;
inline constexpr Rgba kStatisticsCopied{143.0F / 255, 240.0F / 255,
                                        180.0F / 255, 1};

inline constexpr float kStatisticsRadiusGlass = 20;
inline constexpr float kStatisticsRadiusCorner = 14;
inline constexpr float kStatisticsRadiusCornerCompact = 12;
inline constexpr float kStatisticsPlotRadiusGlass = 9;
inline constexpr float kStatisticsPlotRadiusCorner = 2;
inline constexpr float kStatisticsGlassBlur = 22;
inline constexpr float kStatisticsGlassSaturation = 1.6F;
inline constexpr float kStatisticsGlassBorder = 1;
inline constexpr Rgba kStatisticsGlassFill{16.0F / 255, 18.0F / 255,
                                           30.0F / 255, 0.72F};
inline constexpr Rgba kStatisticsGlassEdge{1, 1, 1, 0.16F};
inline constexpr Rgba kStatisticsCornerFill{6.0F / 255, 8.0F / 255, 18.0F / 255,
                                            0.92F};
inline constexpr Rgba kStatisticsBareShade{4.0F / 255, 6.0F / 255, 14.0F / 255,
                                           0.80F};
inline constexpr float kStatisticsBareLift = 4;
inline constexpr float kStatisticsBareReach = 8;
inline constexpr float kStatisticsBareEnd = 26;
inline constexpr float kStatisticsBarePortraitX = 18;
inline constexpr float kStatisticsBarePortraitY = 16;
inline constexpr float kStatisticsBarePortraitTrim = 44;
inline constexpr float kStatisticsShadeStart = 18;
inline constexpr float kStatisticsShadeRight = 150;
inline constexpr float kStatisticsShadeBottom = 120;
inline constexpr float kStatisticsShadeFadeRight = 170;
inline constexpr float kStatisticsShadeFadeBottom = 132;
inline constexpr float kStatisticsPortraitShadeTop = 16;
inline constexpr float kStatisticsPortraitShadeRight = 50;
inline constexpr float kStatisticsPortraitShadeBottom = 46;
inline constexpr float kStatisticsPortraitShadeFade = 54;
inline constexpr float kStatisticsTextShadowOffset = 1;
inline constexpr float kStatisticsTextShadowSigma = 1.5F;
inline constexpr float kStatisticsTextShadowAlpha = 0.75F;

struct StatisticsPadding {
  float top;
  float end;
  float bottom;
  float start;
};

inline constexpr StatisticsPadding kStatisticsGlassWide{
    .top = 15, .end = 41, .bottom = 14, .start = 18};
inline constexpr StatisticsPadding kStatisticsGlassCompact{
    .top = 10, .end = 33, .bottom = 9, .start = 13};
inline constexpr StatisticsPadding kStatisticsGlassPortrait{
    .top = 11, .end = 35, .bottom = 10, .start = 15};
inline constexpr StatisticsPadding kStatisticsCornerWide{
    .top = 14, .end = 40, .bottom = 13, .start = 20};
inline constexpr StatisticsPadding kStatisticsCornerPortrait{
    .top = 10, .end = 40, .bottom = 9, .start = 20};

struct StatisticsMetrics {
  float pad_top;
  float pad_end;
  float pad_bottom;
  float pad_start;
  float font;
  float line_height;
  float term;
  float value;
  float term_gap;
  float group_gap;
  float row_gap;
  float column_gap;
  float graph_width;
  float plot_height;
  float graph_gap;
  float label_font;
  float label_gap;
};

inline constexpr StatisticsMetrics kStatisticsWide{.pad_top = 13,
                                                   .pad_end = 40,
                                                   .pad_bottom = 12,
                                                   .pad_start = 15,
                                                   .font = 12,
                                                   .line_height = 1.35F,
                                                   .term = 104,
                                                   .value = 196,
                                                   .term_gap = 12,
                                                   .group_gap = 9,
                                                   .row_gap = 1.5F,
                                                   .column_gap = 26,
                                                   .graph_width = 232,
                                                   .plot_height = 38,
                                                   .graph_gap = 9,
                                                   .label_font = 11.5F,
                                                   .label_gap = 5};
inline constexpr StatisticsMetrics kStatisticsCompact{.pad_top = 9,
                                                      .pad_end = 32,
                                                      .pad_bottom = 8,
                                                      .pad_start = 12,
                                                      .font = 10.5F,
                                                      .line_height = 1.24F,
                                                      .term = 84,
                                                      .value = 176,
                                                      .term_gap = 8,
                                                      .group_gap = 4,
                                                      .row_gap = 0,
                                                      .column_gap = 14,
                                                      .graph_width = 182,
                                                      .plot_height = 28,
                                                      .graph_gap = 5,
                                                      .label_font = 10.5F,
                                                      .label_gap = 4};
inline constexpr StatisticsMetrics kStatisticsPortrait{.pad_top = 10,
                                                       .pad_end = 34,
                                                       .pad_bottom = 9,
                                                       .pad_start = 14,
                                                       .font = 11,
                                                       .line_height = 1.3F,
                                                       .term = 90,
                                                       .value = 0,
                                                       .term_gap = 8,
                                                       .group_gap = 6,
                                                       .row_gap = 1.5F,
                                                       .column_gap = 0,
                                                       .graph_width = 0,
                                                       .plot_height = 26,
                                                       .graph_gap = 6,
                                                       .label_font = 11.5F,
                                                       .label_gap = 5};
inline constexpr StatisticsMetrics kStatisticsSmall{.pad_top = 12,
                                                    .pad_end = 14,
                                                    .pad_bottom = 12,
                                                    .pad_start = 14,
                                                    .font = 11,
                                                    .line_height = 1.35F,
                                                    .term = 104,
                                                    .value = 0,
                                                    .term_gap = 12,
                                                    .group_gap = 9,
                                                    .row_gap = 1.5F,
                                                    .column_gap = 0,
                                                    .graph_width = 0,
                                                    .plot_height = 0,
                                                    .graph_gap = 0,
                                                    .label_font = 11.5F,
                                                    .label_gap = 5};

}

#endif
