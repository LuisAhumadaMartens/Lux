#ifndef LUX_DESKTOP_UI_ERROR_STYLE_H_
#define LUX_DESKTOP_UI_ERROR_STYLE_H_

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

struct ErrorMetrics {
  float padding;
  float gap;
  float title_size;
  float advice_size;
  float icon_size;
  float code_size;
  float code_margin;
  float retry_size;
  float retry_margin;
  float retry_padding_x;
  float retry_padding_y;
};

inline constexpr float kErrorCompactWidth = 480;
inline constexpr float kErrorContentWidth = 460;
inline constexpr float kErrorCopyInsetX = 14;
inline constexpr float kErrorCopyInsetY = 12;
inline constexpr float kErrorExitSize = 24;
inline constexpr float kErrorExitInsetX = 8;
inline constexpr float kErrorExitInsetY = 10;
inline constexpr float kErrorExitIconSize = 22;
inline constexpr float kErrorExitRight = 20;
inline constexpr float kErrorExitBottom = 14;
inline constexpr float kErrorSheetPaddingBlock = 22;
inline constexpr float kErrorSheetPaddingInline = 30;
inline constexpr float kErrorSheetRadius = 22;
inline constexpr float kErrorSheetBlur = 22;
inline constexpr float kErrorSheetBorderWidth = 1;
inline constexpr float kErrorDrawerWidth = 304;
inline constexpr float kErrorDrawerPadding = 22;
inline constexpr float kErrorDrawerRadius = 22;
inline constexpr float kErrorListWidth = 380;
inline constexpr float kErrorListPaddingBlock = 20;
inline constexpr float kErrorListPaddingInline = 40;
inline constexpr float kErrorListPortraitPaddingInline = 24;
inline constexpr float kErrorListTitleSize = 24;
inline constexpr float kErrorListAdviceSize = 14;
inline constexpr float kErrorListRetrySize = 16;
inline constexpr float kErrorListShortRetrySize = 14;
inline constexpr float kErrorListTinyRetrySize = 11.5F;
inline constexpr float kErrorListRetryPadding = 4;
inline constexpr float kErrorDetailsGap = 14;
inline constexpr float kErrorDetailsAsideGap = 8;
inline constexpr float kErrorDetailsActionGap = 8;
inline constexpr float kErrorDetailsCodeMargin = 4;
inline constexpr float kErrorDetailsWidth = 330;
inline constexpr float kErrorDetailsPaddingBlock = 7;
inline constexpr float kErrorDetailsPaddingInline = 14;
inline constexpr float kErrorDetailsRadius = 16;
inline constexpr float kErrorDetailsShadowOffset = 14;
inline constexpr float kErrorDetailsShadowBlur = 40;
inline constexpr float kErrorDetailsRuleWidth = 1;
inline constexpr float kErrorDetailsFontSize = 13;
inline constexpr float kErrorDetailsRowPadding = 5;
inline constexpr float kErrorDetailsRowGap = 18;
inline constexpr float kErrorDetailsChevronSize = 13;
inline constexpr float kErrorDetailsSheetWidth = 340;
inline constexpr float kErrorDetailsSheetRulePadding = 9;
inline constexpr float kErrorDetailsDrawerRulePadding = 8;
inline constexpr float kErrorDetailsDrawerRowPadding = 4;
inline constexpr float kErrorDetailsDrawerLabelSize = 11.5F;
inline constexpr float kErrorDetailsListFontSize = 15;
inline constexpr float kErrorDetailsListLabelSize = 12;
inline constexpr float kErrorDetailsListRowPadding = 4;
inline constexpr float kErrorDetailsListColumn = 250;
inline constexpr float kErrorDetailsListWidth = 660;
inline constexpr float kErrorDetailsListColumnGap = 36;
inline constexpr float kErrorDetailsListActionGap = 20;
inline constexpr float kErrorDetailsMediumWidth = 620;
inline constexpr float kErrorDetailsMediumGap = 9;
inline constexpr float kErrorDetailsMediumSurfaceWidth = 390;
inline constexpr float kErrorDetailsMediumFontSize = 12;
inline constexpr float kErrorDetailsMediumRowPadding = 2.5F;
inline constexpr float kErrorDetailsMediumSheetPaddingBlock = 13;
inline constexpr float kErrorDetailsMediumSheetPaddingInline = 22;
inline constexpr float kErrorDetailsMediumDrawerPaddingBlock = 14;
inline constexpr float kErrorDetailsMediumDrawerPaddingInline = 18;
inline constexpr float kErrorDetailsMediumListPaddingBlock = 14;
inline constexpr float kErrorDetailsMediumListPaddingInline = 24;
inline constexpr float kErrorDetailsMediumListColumn = 210;
inline constexpr float kErrorDetailsMediumListColumnGap = 26;
inline constexpr float kErrorDetailsMediumListActionGap = 4;
inline constexpr float kErrorDetailsMediumListFontSize = 13;
inline constexpr float kErrorDetailsPortraitSheetPaddingBlock = 20;
inline constexpr float kErrorDetailsPortraitSheetPaddingInline = 18;
inline constexpr float kErrorDetailsChevronGap = 3;
inline constexpr float kErrorDetailsPageGap = 3;
inline constexpr float kErrorDetailsPageHeadHeight = 30;
inline constexpr float kErrorDetailsPageHeadGap = 8;
inline constexpr float kErrorDetailsPageHeadSize = 14;
inline constexpr float kErrorDetailsPageIconSize = 18;
inline constexpr float kErrorDetailsPageBackInset = 12;
inline constexpr float kErrorDetailsPageFontSize = 12.5F;
inline constexpr float kErrorDetailsPageRowPadding = 2.5F;
inline constexpr float kErrorDetailsPageCodeMargin = 1;
inline constexpr float kErrorDetailsPageShortFontSize = 11.5F;
inline constexpr float kErrorDetailsPageShortRowPadding = 1.5F;
inline constexpr float kErrorDetailsPageShortHeadHeight = 26;
inline constexpr float kErrorDetailsPageShortHeadSize = 13;
inline constexpr float kErrorAdviceColumns = 36;
inline constexpr float kErrorTitleLeading = 1.25F;
inline constexpr float kErrorAdviceOpacity = 0.8F;
inline constexpr float kErrorCodeOpacity = 0.62F;
inline constexpr float kErrorDetailsLeading = 1.35F;
inline constexpr float kErrorDetailsLabelOpacity = 0.66F;
inline constexpr float kErrorDetailsListActionOpacity = 0.72F;
inline constexpr float kErrorEnterMs = 160;
inline constexpr float kErrorArriveMs = 220;
inline constexpr float kErrorArrivalScale = 0.96F;
inline constexpr float kErrorListArrival = 24;
inline constexpr float kErrorListScrimStrips = 96;
inline constexpr float kErrorListScrimNearStop = 0.3F;
inline constexpr float kErrorListScrimMiddleStop = 0.62F;

inline constexpr Rgba kErrorText{1, 1, 1, 1};
inline constexpr Rgba kErrorRetryText{12 / 255.0F, 16 / 255.0F, 32 / 255.0F, 1};
inline constexpr float kTvErrorRetryOpacity = 0.26F;
inline constexpr float kTvErrorPillScale = 1.07F;
inline constexpr float kTvErrorIconScale = 1.1F;
inline constexpr float kTvErrorBackSpread = 5;
inline constexpr float kTvErrorExitSpread = 8;
inline constexpr float kTvErrorFocusShadowOffset = 4;
inline constexpr float kTvErrorFocusShadowSigma = 8;
inline constexpr float kTvErrorExitShadowSigma = 9;
inline constexpr float kTvErrorFocusShadowOpacity = 0.35F;
inline constexpr Rgba kErrorScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F, 0.78F};
inline constexpr Rgba kCompactErrorScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F,
                                         0.84F};
inline constexpr Rgba kErrorSheetScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F,
                                       0.3F};
inline constexpr Rgba kErrorSheetSurface{16 / 255.0F, 18 / 255.0F, 30 / 255.0F,
                                         0.7F};
inline constexpr Rgba kErrorSheetBorder{1, 1, 1, 0.16F};
inline constexpr Rgba kErrorDrawerScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F,
                                        0.5F};
inline constexpr Rgba kErrorDrawerSurface{8 / 255.0F, 10 / 255.0F, 20 / 255.0F,
                                          0.95F};
inline constexpr Rgba kErrorListScrimNear{4 / 255.0F, 6 / 255.0F, 14 / 255.0F,
                                          0.93F};
inline constexpr Rgba kErrorListScrimMiddle{4 / 255.0F, 6 / 255.0F, 14 / 255.0F,
                                            0.72F};
inline constexpr Rgba kErrorListScrimFar{4 / 255.0F, 6 / 255.0F, 14 / 255.0F,
                                         0.4F};
inline constexpr Rgba kErrorDetailsSurface{14 / 255.0F, 17 / 255.0F,
                                           30 / 255.0F, 0.95F};
inline constexpr Rgba kErrorDetailsShadow{0, 0, 0, 0.5F};
inline constexpr Rgba kErrorDetailsSheetRule{1, 1, 1, 0.16F};
inline constexpr Rgba kErrorDetailsDrawerRule{1, 1, 1, 0.13F};
inline constexpr Rgba kErrorDetailsActionSurface{1, 1, 1, 0.14F};

[[nodiscard]] inline ErrorMetrics DefaultErrorMetrics(float width) {
  if (width < 240) {
    return {.padding = 10,
            .gap = 3,
            .title_size = 12,
            .advice_size = 12,
            .icon_size = 0,
            .code_size = 10,
            .code_margin = 1,
            .retry_size = 11,
            .retry_margin = 2,
            .retry_padding_x = 10,
            .retry_padding_y = 4};
  }
  if (width < 340) {
    return {.padding = 16,
            .gap = 5,
            .title_size = 14,
            .advice_size = 12,
            .icon_size = 0,
            .code_size = 11.5F,
            .code_margin = 1,
            .retry_size = 12.5F,
            .retry_margin = 5,
            .retry_padding_x = 11,
            .retry_padding_y = 5};
  }
  if (width < kErrorCompactWidth) {
    return {.padding = 16,
            .gap = 5,
            .title_size = 16,
            .advice_size = 12,
            .icon_size = 26,
            .code_size = 11.5F,
            .code_margin = 1,
            .retry_size = 12.5F,
            .retry_margin = 5,
            .retry_padding_x = 11,
            .retry_padding_y = 5};
  }
  return {.padding = 20,
          .gap = 8,
          .title_size = 18,
          .advice_size = 13,
          .icon_size = 44,
          .code_size = 11.5F,
          .code_margin = 4,
          .retry_size = 12.5F,
          .retry_margin = 8,
          .retry_padding_x = 11,
          .retry_padding_y = 5};
}

}

#endif
