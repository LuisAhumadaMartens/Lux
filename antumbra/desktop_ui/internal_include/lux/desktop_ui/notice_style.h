#ifndef LUX_DESKTOP_UI_NOTICE_STYLE_H_
#define LUX_DESKTOP_UI_NOTICE_STYLE_H_

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

inline constexpr float kNoticeCompactWidth = 480;
inline constexpr float kNoticeShortWidth = 340;
inline constexpr float kNoticeTinyWidth = 240;
inline constexpr float kNoticeInset = 16;
inline constexpr float kNoticeMaxWidth = 400;
inline constexpr float kNoticeGap = 9;
inline constexpr float kNoticeFontSize = 13;
inline constexpr float kNoticePaddingBlock = 9;
inline constexpr float kNoticePaddingInline = 12;
inline constexpr float kNoticeRadius = 12;
inline constexpr float kNoticeShadowOffset = 8;
inline constexpr float kNoticeShadowBlur = 26;
inline constexpr float kNoticeIconSize = 19;
inline constexpr float kNoticeCloseSize = 18;
inline constexpr float kNoticeCloseIconSize = 16;
inline constexpr float kNoticeCloseHitInset = 14;
inline constexpr float kNoticePortraitInset = 12;
inline constexpr float kNoticeCompactInset = 8;
inline constexpr float kNoticeCompactFontSize = 12;
inline constexpr float kNoticeCompactPaddingBlock = 7;
inline constexpr float kNoticeCompactPaddingInline = 10;
inline constexpr float kNoticeCompactRadius = 10;
inline constexpr float kNoticeShortFontSize = 11.5F;
inline constexpr float kNoticeTinyPaddingBlock = 5;
inline constexpr float kNoticeTinyPaddingInline = 8;
inline constexpr float kNoticeTinyFontSize = 10.5F;
inline constexpr float kNoticeSheetRadius = 16;
inline constexpr float kNoticeSheetBlur = 22;
inline constexpr float kNoticeSheetBorderWidth = 1;
inline constexpr float kNoticeDrawerInset = 20;
inline constexpr float kNoticeDrawerEnterOffset = 40;
inline constexpr float kNoticeListPaddingBlock = 4;
inline constexpr float kNoticeListFontSize = 15;
inline constexpr float kNoticeListInsetInline = 36;
inline constexpr float kNoticeListInsetBlock = 24;
inline constexpr float kNoticeListCompactInsetInline = 14;
inline constexpr float kNoticeListCompactInsetBlock = 10;
inline constexpr float kNoticeListCompactFontSize = 13;
inline constexpr float kNoticeListPortraitInset = 18;
inline constexpr float kNoticeListHaloStart = 36;
inline constexpr float kNoticeListHaloEnd = 120;
inline constexpr float kNoticeListHaloTop = 24;
inline constexpr float kNoticeListHaloBottom = 50;
inline constexpr float kNoticeListShadowOffset = 1;
inline constexpr float kNoticeListShadowBlur = 3;
inline constexpr float kNoticeListGlowBlur = 16;
inline constexpr float kNoticeCodeFontSize = 11.5F;
inline constexpr float kNoticeLeading = 1.35F;
inline constexpr float kNoticeCloseOpacity = 0.7F;
inline constexpr float kNoticeSheetSaturation = 1.65F;
inline constexpr float kNoticeCodeOpacity = 0.62F;
inline constexpr float kNoticeListHaloCore = 0.4F;
inline constexpr float kNoticeEnterMs = 200;
inline constexpr float kNoticeEnterOffset = 10;
inline constexpr float kNoticeLeaveMs = 120;
inline constexpr float kNoticeLeaveOffset = 6;
inline constexpr float kReconnectInset = 16;
inline constexpr float kReconnectOffset = 38;
inline constexpr float kReconnectFontSize = 14;
inline constexpr float kReconnectDetailFontSize = 12;
inline constexpr float kReconnectInlineGap = 7;
inline constexpr float kReconnectCompactOffset = 14;
inline constexpr float kReconnectCompactFontSize = 12.5F;
inline constexpr float kReconnectShortOffset = 24;
inline constexpr float kReconnectTinyFontSize = 11;
inline constexpr float kReconnectTinySpinnerSize = 28;
inline constexpr float kReconnectShadowOffset = 1;
inline constexpr float kReconnectShadowBlur = 4;
inline constexpr float kReconnectStatisticsWidth = 620;
inline constexpr float kReconnectLeading = 1.35F;
inline constexpr float kReconnectDetailOpacity = 0.75F;
inline constexpr float kReconnectBrightness = 0.62F;
inline constexpr float kReconnectShortSpinnerCentre = 0.32F;
inline constexpr float kReconnectStatisticsSpinnerCentre = 0.83F;
inline constexpr float kReconnectStatisticsTextCentre = 0.68F;
inline constexpr float kReconnectTelevisionScale = 1.5F;

inline constexpr Rgba kNoticeSurface{14 / 255.0F, 17 / 255.0F, 30 / 255.0F,
                                     0.93F};
inline constexpr Rgba kNoticeText{1, 1, 1, 1};
inline constexpr Rgba kNoticeShadow{0, 0, 0, 0.38F};
inline constexpr Rgba kNoticeSheetSurface{16 / 255.0F, 18 / 255.0F, 30 / 255.0F,
                                          0.68F};
inline constexpr Rgba kNoticeSheetBorder{1, 1, 1, 0.16F};
inline constexpr Rgba kNoticeDrawerSurface{8 / 255.0F, 10 / 255.0F, 20 / 255.0F,
                                           0.94F};
inline constexpr Rgba kNoticeListHalo{4 / 255.0F, 6 / 255.0F, 14 / 255.0F,
                                      0.72F};
inline constexpr Rgba kNoticeListShadow{0, 0, 0, 0.8F};
inline constexpr Rgba kNoticeListGlow{0, 0, 0, 0.6F};
inline constexpr Rgba kReconnectShadow{0, 0, 0, 0.7F};
inline constexpr Rgba kReconnectPictureShade{0, 0, 0, 0.38F};

}

#endif
