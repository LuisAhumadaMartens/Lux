#ifndef LUX_DESKTOP_UI_VOLUME_POPUP_STYLE_H_
#define LUX_DESKTOP_UI_VOLUME_POPUP_STYLE_H_

#include <cstdint>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/style.h"

namespace lux::desktop_ui {

struct VolumeGeometry {
  float side_length;
  float side_height;
  float side_gap;
  float up_width;
  float up_height;
  float up_gap;
  float knob;
};

inline constexpr VolumeGeometry kMouseVolume{.side_length = 104,
                                             .side_height = 40,
                                             .side_gap = 0,
                                             .up_width = 38,
                                             .up_height = 126,
                                             .up_gap = 11,
                                             .knob = 13};
inline constexpr VolumeGeometry kTouchVolume{.side_length = 132,
                                             .side_height = 48,
                                             .side_gap = 6,
                                             .up_width = 48,
                                             .up_height = 150,
                                             .up_gap = 16,
                                             .knob = 18};
inline constexpr float kVolumeAnchorMargin = 1;
inline constexpr float kVolumeSideInset = 10;
inline constexpr float kVolumeUpInset = 15;
inline constexpr float kVolumeTrack = 5;
inline constexpr float kVolumeKnoblessTrack = 8;

inline constexpr float kVolumeShortInsetRatio = .25F;
inline constexpr float kVolumeSlideSide = 12;
inline constexpr float kVolumeSlideUp = 10;

inline constexpr Rgba kVolumeSurface{14 / 255.0F, 17 / 255.0F, 30 / 255.0F,
                                     .94F};
inline constexpr Rgba kVolumeGlass{16 / 255.0F, 18 / 255.0F, 30 / 255.0F, .84F};
inline constexpr Rgba kVolumeGlassEdge{1, 1, 1, .16F};
inline constexpr Rgba kVolumeTrackColour{1, 1, 1, .3F};

inline constexpr std::int64_t kVolumeFadeUs = 130'000;
inline constexpr std::int64_t kVolumeMotionUs = 170'000;
inline constexpr CubicBezier kVolumeFadeEase{
    .x1 = .25, .y1 = .1, .x2 = .25, .y2 = 1};
inline constexpr CubicBezier kVolumeSlideEase{
    .x1 = .2, .y1 = .9, .x2 = .25, .y2 = 1};

inline constexpr std::int64_t kVolumeHoverLeaveUs = 220'000;
inline constexpr std::int64_t kVolumeMouseLeaveUs = 300'000;
inline constexpr std::int64_t kVolumeTouchDragLeaveUs = 2'200'000;
inline constexpr std::int64_t kVolumeTapUs = 2'600'000;
inline constexpr std::int64_t kVolumeKeyUs = 1'200'000;

}

#endif
