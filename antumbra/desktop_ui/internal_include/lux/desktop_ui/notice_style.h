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
inline constexpr float kNoticeLeading = 1.35F;
inline constexpr float kNoticeCloseOpacity = 0.7F;
inline constexpr float kNoticeEnterMs = 200;
inline constexpr float kNoticeEnterOffset = 10;
inline constexpr float kNoticeLeaveMs = 120;
inline constexpr float kNoticeLeaveOffset = 6;

inline constexpr Rgba kNoticeSurface{14 / 255.0F, 17 / 255.0F, 30 / 255.0F,
                                     0.93F};
inline constexpr Rgba kNoticeText{1, 1, 1, 1};
inline constexpr Rgba kNoticeShadow{0, 0, 0, 0.38F};

}

#endif
