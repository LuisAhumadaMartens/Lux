#ifndef LUX_DESKTOP_UI_MENU_STYLE_H_
#define LUX_DESKTOP_UI_MENU_STYLE_H_

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

inline constexpr float kPanelTelevisionScale = 1.5F;
inline constexpr float kPanelWidth = 286;
inline constexpr float kPanelEnd = 16;
inline constexpr float kPanelTop = 12;
inline constexpr float kPanelBottom = 72;
inline constexpr float kPanelCaptionsAside = 300;
inline constexpr float kCaptionAsideMargin = 12;
inline constexpr float kCaptionAsideReach = 10;
inline constexpr float kCaptionAsideMs = 200;
inline constexpr float kPanelThreeRowBottom = 94;
inline constexpr float kPanelFixedLiveBottom = 52;
inline constexpr float kPanelPadding = 6;
inline constexpr float kPanelRow = 29;
inline constexpr float kPanelTouchRow = 42;
inline constexpr float kPanelRowPadding = 10;
inline constexpr float kPanelGap = 10;
inline constexpr float kPanelText = 13.5F;
inline constexpr float kPanelIcon = 17;
inline constexpr float kPanelValueGap = 6;
inline constexpr float kPanelTagText = 10;
inline constexpr float kPanelTagLine = 1.1F;
inline constexpr float kPanelTagTracking = 0.03F;
inline constexpr float kPanelTagPaddingX = 5;
inline constexpr float kPanelTagPaddingY = 2;
inline constexpr float kPanelTagCorner = 5;
inline constexpr float kPanelTagOpacity = 0.16F;
inline constexpr float kPanelFocusTagOpacity = 0.14F;
inline constexpr float kPanelHeader = 32;
inline constexpr float kPanelTouchHeader = 42;
inline constexpr float kPanelHeaderGap = 8;
inline constexpr float kPanelHeaderIcon = 18;
inline constexpr float kPanelBreak = 13;
inline constexpr float kPanelBreakLine = 7;
inline constexpr float kPanelCorner = 16;
inline constexpr float kPanelCloseReach = 10;
inline constexpr float kPanelSmallOpacity = 0.42F;
inline constexpr float kPanelPortraitInset = 8;
inline constexpr float kPanelPortraitCorner = 20;
inline constexpr float kPanelPortraitHeight = 0.84F;
inline constexpr float kPanelRowCorner = 9;
inline constexpr float kPanelRing = 2;
inline constexpr float kPanelRingOffset = 3;
inline constexpr float kPanelLineOpacity = 0.13F;
inline constexpr float kPanelValueOpacity = 0.72F;
inline constexpr float kPanelFocusValueOpacity = 0.8F;
inline constexpr float kPanelShadowOffset = 14;
inline constexpr float kPanelShadowSigma = 20;
inline constexpr float kPanelShadowOpacity = 0.5F;

inline constexpr float kPanelLine = 1.35F;
inline constexpr float kGroupBarsHeight = 62;
inline constexpr float kGroupTouchBarsHeight = 78;
inline constexpr float kGroupBarGap = 4;
inline constexpr float kGroupBarText = 11;
inline constexpr float kGroupBarStep = 7;
inline constexpr float kGroupBarBase = 6;
inline constexpr float kGroupBarCorner = 6;
inline constexpr float kGroupBarReach = 5;
inline constexpr float kGroupBarFocusCorner = 9;
inline constexpr float kGroupBarOpacity = 0.2F;
inline constexpr float kGroupBarPlayingOpacity = 0.55F;
inline constexpr float kGroupBarRemoteOpacity = 0.6F;
inline constexpr float kNowTop = 6;
inline constexpr float kNowEnd = 2;
inline constexpr float kNowGap = 8;
inline constexpr float kNowText = 11.5F;
inline constexpr float kNowOpacity = 0.7F;
inline constexpr float kPillPaddingX = 11;
inline constexpr float kPillPaddingY = 5;
inline constexpr float kPillTouchPaddingX = 14;
inline constexpr float kPillTouchHeight = 44;
inline constexpr float kPillText = 12.5F;
inline constexpr float kPillOpacity = 0.14F;
inline constexpr float kPillRemoteOpacity = 0.26F;
inline constexpr float kSegmentPicture = 6;
inline constexpr float kSegmentTop = 2;
inline constexpr float kSegmentEnd = 8;
inline constexpr float kSegmentLabel = 11.5F;
inline constexpr float kSegmentLabelGap = 5;
inline constexpr float kSegmentLabelOpacity = 0.68F;
inline constexpr float kSegmentCorner = 10;
inline constexpr float kSegmentInset = 2;
inline constexpr float kSegmentText = 12.5F;
inline constexpr float kSegmentPaddingY = 4;
inline constexpr float kSegmentTouchPaddingY = 13;
inline constexpr float kSegmentChoiceCorner = 8;
inline constexpr float kSegmentOpacity = 0.1F;
inline constexpr float kSegmentRemoteOpacity = 0.3F;

inline constexpr CubicBezier kMenuEnterEase{
    .x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};

inline constexpr Rgba kPanelFocusFill{1, 1, 1, 1};
inline constexpr Rgba kPanelFocusInk{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};

}

#endif
