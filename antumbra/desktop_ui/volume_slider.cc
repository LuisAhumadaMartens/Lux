#include "lux/desktop_ui/volume_slider.h"

#include <algorithm>
#include <optional>

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {
namespace {

constexpr float kCompactWidth = 620;
constexpr float kSmallWidth = 480;
constexpr float kUsualLength = 96;
constexpr float kInLineLength = 84;
constexpr float kCompactLength = 72;
constexpr float kSmallLength = 58;
constexpr float kLeastLength = 44;
constexpr float kLengthStep = 4;
constexpr float kBareWidth = 44;
constexpr float kCapsuleWidth = 38;
constexpr float kTouchCapsuleWidth = 48;
constexpr float kCapsuleGap = 8;
constexpr float kSpeakerHalf = 12;

}

float PreferredVolumeLength(float viewport_width, bool in_line) {
  if (viewport_width < kSmallWidth) {
    return kSmallLength;
  }
  if (viewport_width < kCompactWidth) {
    return kCompactLength;
  }
  return in_line ? kInLineLength : kUsualLength;
}

float FittedVolumeLength(float preferred, float room) {
  float length = preferred;
  while (length >= kLeastLength) {
    if (VolumeSideExtent(length) <= room + .5F) {
      return length;
    }
    if (length == kLeastLength) {
      return 0;
    }
    length = std::max(kLeastLength, length - kLengthStep);
  }
  return 0;
}

float VolumeSideExtent(float length) {
  return kVolumeGapBefore + length + kVolumeGapAfter;
}

Rect SideVolumeTrack(const Rect& speaker, float shown, float length,
                     bool right_group, bool rtl, float thickness) {
  float start = 0;
  if (right_group) {
    start = rtl ? speaker.x - shown + kVolumeGapAfter
                : speaker.Right() + shown - kVolumeGapAfter - length;
  } else {
    start = rtl ? speaker.x - kVolumeGapBefore - length
                : speaker.Right() + kVolumeGapBefore;
  }
  return Rect{start, speaker.Centre().y - (thickness / 2), length, thickness};
}

Rect DrawnSideVolumeTrack(const Rect& speaker, float length, float openness,
                          bool rtl, float thickness) {
  const float shown = length * openness;
  const float gap = kVolumeGapBefore * openness;
  return Rect{rtl ? speaker.x - gap - shown : speaker.Right() + gap,
              speaker.Centre().y - (thickness / 2), shown, thickness};
}

UpwardVolume PlaceUpwardVolume(const Rect& speaker,
                               std::optional<float> bar_top, bool touch,
                               float viewport_width, float thickness) {
  const float capsule = touch ? kTouchCapsuleWidth : kCapsuleWidth;
  const float width = bar_top.has_value() ? capsule : kBareWidth;
  const float height = kVolumeUpLength + (2 * kVolumeUpEnd);
  const float icon_top = speaker.Centre().y - kSpeakerHalf;
  const float bottom = bar_top.has_value()
                           ? std::min(*bar_top - kCapsuleGap, icon_top)
                           : icon_top;
  const float left = std::clamp(speaker.Centre().x - (width / 2), 0.0F,
                                std::max(0.0F, viewport_width - width));
  const Rect body{left, bottom - height, width, height};
  const float across = std::max(width, kVolumeGrab);
  return UpwardVolume{
      .body = body,
      .hit = Rect{body.Centre().x - (across / 2), body.y, across, body.height},
      .track = Rect{body.Centre().x - (thickness / 2), body.y + kVolumeUpEnd,
                    thickness, kVolumeUpLength}};
}

Rect RevealedVolumeBody(const Rect& body, float openness) {
  const float least = std::min(body.width, body.height);
  const float height = least + ((body.height - least) * openness);
  return Rect{body.x, body.Bottom() - height, body.width, height};
}

}
