#include "lux/desktop_ui/seek_preview.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

std::size_t LastCodePointStart(std::string_view text) {
  std::size_t at = text.size();
  while (at > 0) {
    --at;
    const auto byte = static_cast<unsigned char>(text[at]);
    if ((byte & 0xC0U) != 0x80U) {
      return at;
    }
  }
  return 0;
}

float PreviewAbove(const SeekPreviewPlace& place) {
  if (place.edge) {
    return place.finger ? kSeekPreviewAboveEdgeFinger : kSeekPreviewAboveEdge;
  }
  return place.finger ? kSeekPreviewAboveFinger : kSeekPreviewAbove;
}

}

float SeekPreviewCentre(const Rect& line, double fraction, bool rtl,
                        const SeekPreviewPlace& place) {
  const float reach = (place.finger ? kSeekPreviewFingerEndClearance
                                    : kSeekPreviewEndClearance) *
                      place.scale;
  if (line.width <= 2 * reach) {
    return line.Centre().x;
  }
  const float along =
      line.width * static_cast<float>(std::clamp(fraction, 0.0, 1.0));
  return std::clamp(line.FromStart(along, 0, rtl), line.x + reach,
                    line.Right() - reach);
}

float SeekPreviewBottom(const Rect& line, const SeekPreviewPlace& place) {
  return line.y - (PreviewAbove(place) * place.scale);
}

bool AdMarkAt(std::span<const umbra::ui::AdTimelineMarker> marks,
              const AdMarkQuery& query) {
  const auto length = static_cast<double>(query.end - query.start);
  if (length <= 0 || query.width <= 0) {
    return false;
  }
  const double reach = kSeekPreviewMarkReach / query.width * length;
  const auto position = static_cast<double>(query.position);
  return std::ranges::any_of(marks, [&](const auto& mark) {
    const auto start = static_cast<double>(mark.start_us);
    const double end = start + static_cast<double>(std::max<umbra::ui::Micros>(
                                   mark.duration_us, 0));
    return !mark.played && static_cast<double>(query.playhead) < end &&
           position >= start - reach && position <= end + reach;
  });
}

umbra::ui::Micros RoundToSecond(umbra::ui::Micros value) {
  constexpr umbra::ui::Micros kSecond = 1'000'000;
  return ((std::max<umbra::ui::Micros>(value, 0) + (kSecond / 2)) / kSecond) *
         kSecond;
}

bool PreviewHidesCaptions(bool finger_dragging, float viewport_width) {
  return finger_dragging && viewport_width < kSeekPreviewFingerCaptionWidth;
}

std::string FitPreviewName(std::string_view name, float limit,
                           absl::FunctionRef<float(std::string_view)> width) {
  if (width(name) <= limit) {
    return std::string(name);
  }
  std::string_view kept = name;
  while (!kept.empty()) {
    kept = kept.substr(0, LastCodePointStart(kept));
    std::string candidate(kept);
    while (!candidate.empty() && candidate.back() == ' ') {
      candidate.pop_back();
    }
    candidate.append(kSeekPreviewEllipsis);
    if (width(candidate) <= limit) {
      return candidate;
    }
  }
  return std::string(kSeekPreviewEllipsis);
}

}
