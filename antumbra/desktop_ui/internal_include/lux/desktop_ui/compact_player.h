#ifndef LUX_DESKTOP_UI_COMPACT_PLAYER_H_
#define LUX_DESKTOP_UI_COMPACT_PLAYER_H_

#include <cstdint>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/player_widths.h"

namespace lux::desktop_ui {

inline constexpr bool IsNarrowLandscape(Size viewport) {
  return viewport.width >= kMinimalPlayerWidth &&
         viewport.width < kNarrowPlayerWidth &&
         viewport.height <= viewport.width;
}

inline constexpr float kCompactNextBottom = 44;
inline constexpr float kCompactNextInset = 14;
inline constexpr float kCompactNextTitle = 15;
inline constexpr float kCompactDetailsInset = 14;
inline constexpr float kCompactDetailsHeading = 34;
inline constexpr Rgba kCompactDetailsSurface{8 / 255.0F, 10 / 255.0F,
                                             20 / 255.0F, 1};
inline constexpr float kCompactDetailsFade = 26;
inline constexpr float kCompactDetailsFadeOverlap = 22;
inline constexpr std::int64_t kCompactSeekFadeUs = 200'000;

}

#endif
