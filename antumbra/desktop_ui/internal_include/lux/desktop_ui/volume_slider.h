#ifndef LUX_DESKTOP_UI_VOLUME_SLIDER_H_
#define LUX_DESKTOP_UI_VOLUME_SLIDER_H_

#include <cstdint>
#include <optional>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/style.h"

namespace lux::desktop_ui {

struct VolumeShadow {
  float offset;
  float sigma;
  float alpha;
};

inline constexpr VolumeShadow kVolumeLineShadow{
    .offset = 1, .sigma = 1, .alpha = .3F};
inline constexpr VolumeShadow kVolumeLineGlow{
    .offset = 1, .sigma = 3.5F, .alpha = .4F};
inline constexpr VolumeShadow kVolumeDotShadow{
    .offset = 2, .sigma = 3, .alpha = .5F};

inline constexpr float kVolumeUpRoom = 200;
inline constexpr float kVolumeGapBefore = 13;
inline constexpr float kVolumeGapAfter = 5;
inline constexpr float kVolumeLineKept = 44;
inline constexpr float kVolumeAdLineKept = 30;
inline constexpr float kVolumeUpLength = 96;
inline constexpr float kVolumeUpEnd = 14;
inline constexpr float kVolumeKnob = 14;
inline constexpr float kVolumeGrab = 40;
inline constexpr float kVolumeGrabEnd = 10;
inline constexpr float kVolumeRestTrack = 4;
inline constexpr float kVolumeAwakeTrack = 8;
inline constexpr float kVolumeStayMousePx = 5.5F;
inline constexpr float kVolumeStayFingerPx = 12;
inline constexpr float kVolumePullPx = 6;

inline constexpr Rgba kVolumeGlass{16 / 255.0F, 18 / 255.0F, 30 / 255.0F, .68F};
inline constexpr Rgba kVolumeSurface{14 / 255.0F, 17 / 255.0F, 30 / 255.0F,
                                     .94F};
inline constexpr Rgba kVolumeGlassEdge{1, 1, 1, .16F};
inline constexpr Rgba kVolumeTrackColour{1, 1, 1, .3F};
inline constexpr Rgba kVolumeBareWash{1, 1, 1, .4F};
inline constexpr Rgba kVolumeBareBase{8 / 255.0F, 10 / 255.0F, 22 / 255.0F,
                                      .32F};

inline constexpr std::int64_t kVolumeFadeUs = 100'000;
inline constexpr std::int64_t kVolumeMotionUs = 200'000;
inline constexpr std::int64_t kVolumeThickenUs = 160'000;
inline constexpr CubicBezier kVolumeEase{.x1 = .4, .y1 = 0, .x2 = .2, .y2 = 1};

inline constexpr std::int64_t kVolumeOpenUs = 80'000;
inline constexpr std::int64_t kVolumeOpenRightGroupUs = 120'000;
inline constexpr std::int64_t kVolumeHoverLeaveUs = 220'000;
inline constexpr std::int64_t kVolumeMouseLeaveUs = 300'000;
inline constexpr std::int64_t kVolumeTouchDragLeaveUs = 2'200'000;
inline constexpr std::int64_t kVolumeTapUs = 2'600'000;
inline constexpr std::int64_t kVolumeKeyUs = 1'200'000;

[[nodiscard]] float PreferredVolumeLength(float viewport_width, bool in_line);
[[nodiscard]] float FittedVolumeLength(float preferred, float room);
[[nodiscard]] float VolumeSideExtent(float length);

[[nodiscard]] Rect SideVolumeTrack(const Rect& speaker, float shown,
                                   float length, bool right_group, bool rtl,
                                   float thickness);
[[nodiscard]] Rect DrawnSideVolumeTrack(const Rect& speaker, float length,
                                        float openness, bool rtl,
                                        float thickness);

struct UpwardVolume {
  Rect body;
  Rect hit;
  Rect track;
};

[[nodiscard]] UpwardVolume PlaceUpwardVolume(const Rect& speaker,
                                             std::optional<float> bar_top,
                                             bool touch, float viewport_width,
                                             float thickness);
[[nodiscard]] Rect RevealedVolumeBody(const Rect& body, float openness);

}

#endif
