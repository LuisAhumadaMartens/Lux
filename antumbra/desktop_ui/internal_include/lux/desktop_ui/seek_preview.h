#ifndef LUX_DESKTOP_UI_SEEK_PREVIEW_H_
#define LUX_DESKTOP_UI_SEEK_PREVIEW_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {

inline constexpr float kSeekPreviewTextSize = 12.0F;
inline constexpr float kSeekPreviewNameWidth = 148.0F;
inline constexpr float kSeekPreviewNameGap = 1.0F;
inline constexpr float kSeekPreviewAbove = 14.0F;
inline constexpr float kSeekPreviewAboveFinger = 34.0F;
inline constexpr float kSeekPreviewAboveEdge = 50.0F;
inline constexpr float kSeekPreviewAboveEdgeFinger = 57.0F;
inline constexpr float kSeekPreviewEndClearance = 60.0F;
inline constexpr float kSeekPreviewFingerEndClearance = 80.0F;
inline constexpr std::int64_t kSeekPreviewFadeUs = 120'000;
inline constexpr float kSeekPreviewCaptionGap = 5.0F;
inline constexpr float kSeekPreviewFingerCaptionWidth = 480.0F;
inline constexpr float kSeekPreviewShadowOffset = 1.0F;
inline constexpr float kSeekPreviewShadowSigma = 1.5F;
inline constexpr float kSeekPreviewMarkReach = 4.5F;
inline constexpr std::string_view kSeekPreviewEllipsis = "\xE2\x80\xA6";

struct SeekPreviewPlace {
  float scale = 1;
  bool finger = false;
  bool edge = false;
};

struct AdMarkQuery {
  umbra::ui::Micros position = 0;
  umbra::ui::Micros playhead = 0;
  umbra::ui::Micros start = 0;
  umbra::ui::Micros end = 0;
  float width = 0;
};

[[nodiscard]] float SeekPreviewCentre(const Rect& line, double fraction,
                                      bool rtl, const SeekPreviewPlace& place);
[[nodiscard]] float SeekPreviewBottom(const Rect& line,
                                      const SeekPreviewPlace& place);
[[nodiscard]] bool AdMarkAt(std::span<const umbra::ui::AdTimelineMarker> marks,
                            const AdMarkQuery& query);
[[nodiscard]] umbra::ui::Micros RoundToSecond(umbra::ui::Micros value);
[[nodiscard]] bool PreviewHidesCaptions(bool finger_dragging,
                                        float viewport_width);
[[nodiscard]] std::string FitPreviewName(
    std::string_view name, float limit,
    absl::FunctionRef<float(std::string_view)> width);

}

#endif
