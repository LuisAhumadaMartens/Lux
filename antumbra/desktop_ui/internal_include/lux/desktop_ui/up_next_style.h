#ifndef LUX_DESKTOP_UI_UP_NEXT_STYLE_H_
#define LUX_DESKTOP_UI_UP_NEXT_STYLE_H_

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

inline constexpr float kUpNextInset = 16;
inline constexpr float kUpNextWidth = 300;
inline constexpr float kUpNextThumbnail = 112;
inline constexpr float kUpNextGapRow = 10;
inline constexpr float kUpNextGapColumn = 12;
inline constexpr float kUpNextPadding = 10;
inline constexpr float kUpNextRadius = 16;
inline constexpr float kUpNextShadowY = 14;
inline constexpr float kUpNextShadowBlur = 40;
inline constexpr float kUpNextArtRadius = 10;
inline constexpr float kUpNextRing = 36;
inline constexpr float kUpNextRingIcon = 16;
inline constexpr float kUpNextLabelSize = 11.5F;
inline constexpr float kUpNextTitleSize = 15;
inline constexpr float kUpNextDurationSize = 12;
inline constexpr float kUpNextTextGap = 1;
inline constexpr float kUpNextActionsGap = 8;
inline constexpr float kUpNextButtonPaddingBlock = 7;
inline constexpr float kUpNextButtonPaddingInline = 11;
inline constexpr float kUpNextButtonRadius = 99;
inline constexpr float kUpNextButtonSize = 12.5F;
inline constexpr float kUpNextTouchTarget = 44;
inline constexpr float kUpNextTouchPaddingBlock = 11;
inline constexpr float kUpNextTouchPaddingInline = 14;
inline constexpr float kUpNextSmallInset = 8;
inline constexpr float kUpNextSmallGap = 9;
inline constexpr float kUpNextSmallPaddingBlock = 10;
inline constexpr float kUpNextSmallPaddingInline = 14;
inline constexpr float kUpNextSmallTitleSize = 17;
inline constexpr float kUpNextNarrowGap = 6;
inline constexpr float kUpNextMinimalBottom = 14;
inline constexpr float kUpNextMinimalPadding = 6;
inline constexpr float kUpNextMinimalTitleSize = 13;
inline constexpr float kUpNextEnterMs = 240;
inline constexpr float kUpNextEnterSlide = 26;
inline constexpr float kUpNextNoticeEnterRise = 8;
inline constexpr float kUpNextSheetInset = 20;
inline constexpr float kUpNextSheetWidth = 330;
inline constexpr float kUpNextSheetPadding = 14;
inline constexpr float kUpNextSheetRadius = 20;
inline constexpr float kUpNextSheetBlur = 26;
inline constexpr float kUpNextSheetBorderWidth = 1;
inline constexpr float kUpNextDrawerWidth = 304;
inline constexpr float kUpNextDrawerPaddingBlock = 20;
inline constexpr float kUpNextDrawerPaddingInline = 22;
inline constexpr float kUpNextDrawerGap = 14;
inline constexpr float kUpNextDrawerRing = 52;
inline constexpr float kUpNextDrawerRingIcon = 24;
inline constexpr float kUpNextDrawerCompactWidth = 236;
inline constexpr float kUpNextDrawerCompactPaddingTop = 12;
inline constexpr float kUpNextDrawerCompactPaddingInline = 18;
inline constexpr float kUpNextDrawerTouchLift = 34;
inline constexpr float kUpNextListPaddingInline = 40;
inline constexpr float kUpNextListCompactPaddingInline = 24;
inline constexpr float kUpNextListGap = 12;
inline constexpr float kUpNextListTitleSize = 24;
inline constexpr float kUpNextListTextGap = 3;
inline constexpr float kUpNextListActionsGap = 20;
inline constexpr float kUpNextListTelevisionActionsGap = 10;
inline constexpr float kUpNextListButtonSize = 16;
inline constexpr float kUpNextListButtonPaddingBlock = 4;
inline constexpr float kUpNextTelevisionPaddingBlock = 7;
inline constexpr float kUpNextTelevisionPaddingInline = 11;
inline constexpr float kUpNextFocusShadowY = 4;
inline constexpr float kUpNextFocusShadowBlur = 16;
inline constexpr float kUpNextUprightLift = 6;
inline constexpr float kUpNextUprightRadius = 18;
inline constexpr float kUpNextUprightPadding = 16;
inline constexpr float kUpNextLeading = 1.35F;
inline constexpr float kUpNextSheetSaturation = 1.65F;
inline constexpr float kUpNextListWidth = 0.46F;
inline constexpr float kUpNextListScrimStop = 0.3F;
inline constexpr float kUpNextListTitleTracking = -0.01F;
inline constexpr float kUpNextListOtherOpacity = 0.7F;
inline constexpr float kUpNextFocusScale = 1.07F;
inline constexpr float kUpNextUprightReplayCentre = 0.38F;

inline constexpr Rgba kUpNextForegroundColour{1, 1, 1, 1};
inline constexpr Rgba kUpNextSurfaceColour{14 / 255.0F, 17 / 255.0F,
                                           30 / 255.0F, 0.95F};
inline constexpr Rgba kUpNextShadowColour{0, 0, 0, 0.5F};
inline constexpr Rgba kUpNextArtColour{5 / 255.0F, 6 / 255.0F, 12 / 255.0F, 1};
inline constexpr Rgba kUpNextRingShadeColour{4 / 255.0F, 6 / 255.0F,
                                             16 / 255.0F, 0.35F};
inline constexpr Rgba kUpNextRingTrackColour{1, 1, 1, 0.3F};
inline constexpr Rgba kUpNextButtonColour{1, 1, 1, 0.14F};
inline constexpr Rgba kUpNextPrimaryColour{1, 1, 1, 1};
inline constexpr Rgba kUpNextOnPrimaryColour{12 / 255.0F, 16 / 255.0F,
                                             32 / 255.0F, 1};
inline constexpr Rgba kUpNextSheetSurfaceColour{16 / 255.0F, 18 / 255.0F,
                                                30 / 255.0F, 0.66F};
inline constexpr Rgba kUpNextSheetBorderColour{1, 1, 1, 0.16F};
inline constexpr Rgba kUpNextDrawerSurfaceColour{8 / 255.0F, 10 / 255.0F,
                                                 20 / 255.0F, 0.94F};
inline constexpr Rgba kUpNextListScrimColour{4 / 255.0F, 6 / 255.0F,
                                             14 / 255.0F, 0.86F};
inline constexpr Rgba kUpNextListScrimEndColour{4 / 255.0F, 6 / 255.0F,
                                                14 / 255.0F, 0.0F};
inline constexpr Rgba kUpNextTelevisionPrimaryColour{1, 1, 1, 0.26F};
inline constexpr Rgba kUpNextFocusShadowColour{0, 0, 0, 0.35F};

}

#endif
