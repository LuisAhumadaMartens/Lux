#include "lux/desktop_ui/skip_feedback.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/player_widths.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

struct RingPath {
  std::string_view arc;
  std::string_view tip;
};

constexpr RingPath kForwards{.arc = "M17.5 6.7A8.6 8.6 0 1 1 12 4.7",
                             .tip = "M11.6 2.5v4.4l3.5-2.2z"};
constexpr RingPath kBackwards{.arc = "M6.5 6.7A8.6 8.6 0 1 0 12 4.7",
                              .tip = "M12.4 2.5v4.4l-3.5-2.2z"};

float Ratio(std::int64_t elapsed_us, std::int64_t span_us) {
  return std::clamp(
      static_cast<float>(elapsed_us) / static_cast<float>(span_us), 0.0F, 1.0F);
}

std::size_t RingIndex(float bar_height) {
  std::size_t index = 0;
  while (index + 1 < kSkipStrokes.size() &&
         bar_height > kSkipStrokes[index].bar_up_to) {
    ++index;
  }
  return index;
}

std::string Document(std::string_view body, float bleed) {
  const float side = kSkipRingBox + (2 * bleed);
  return absl::StrFormat(
      "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%g %g %g "
      "%g\">%s</svg>",
      -bleed, -bleed, side, side, body);
}

std::shared_ptr<const umbra::theme::SvgIcon> Read(std::string_view body,
                                                  float bleed) {
  absl::StatusOr<umbra::theme::SvgIcon> icon =
      umbra::theme::ReadSvgIcon(Document(body, bleed));
  if (!icon.ok()) {
    return nullptr;
  }
  return std::make_shared<const umbra::theme::SvgIcon>(*std::move(icon));
}

SkipRing Ring(const RingPath& path, float width) {
  std::string halo;
  for (int layer = 0; layer < kSkipLayers; ++layer) {
    const auto step = static_cast<float>(layer);
    absl::StrAppend(
        &halo, absl::StrFormat(
                   "<path d=\"%s%s\" fill=\"none\" stroke=\"currentColor\" "
                   "stroke-linecap=\"round\" stroke-linejoin=\"round\" "
                   "stroke-width=\"%.2f\" opacity=\"%.4f\"/>",
                   path.arc, path.tip,
                   width + kSkipHaloWidening - (step * kSkipHaloStep),
                   kSkipHaloOpacity + (step * kSkipHaloOpacityStep)));
  }
  const std::string ring = absl::StrFormat(
      "<path d=\"%s\" fill=\"none\" stroke=\"currentColor\" "
      "stroke-width=\"%.2f\" stroke-linecap=\"round\"/>"
      "<path d=\"%s\" fill=\"currentColor\" stroke=\"currentColor\" "
      "stroke-width=\"%.4f\" stroke-linejoin=\"round\"/>",
      path.arc, width, path.tip, width * 0.65F);
  return SkipRing{.halo = Read(halo, kSkipHaloBleed), .ring = Read(ring, 0)};
}

}

void SkipFeedbackMotion::Follow(const std::optional<umbra::ui::SkipView>& skip,
                                umbra::ui::SkipFeedback look,
                                std::int64_t now_us) {
  if (look == umbra::ui::SkipFeedback::kIcon) {
    shown_.reset();
    return;
  }
  if (!skip.has_value()) {
    if (shown_.has_value() && !leaving_) {
      leaving_ = true;
      left_us_ = now_us;
    }
    if (shown_.has_value() && now_us - left_us_ >= kSkipFadeUs) {
      shown_.reset();
    }
    return;
  }
  if (!shown_.has_value() || leaving_ || look != look_ ||
      shown_->backwards != skip->backwards) {
    arrived_us_ = now_us;
    beating_ = false;
  } else if (shown_->sequence != skip->sequence) {
    beat_us_ = now_us;
    beating_ = true;
  }
  shown_ = skip;
  look_ = look;
  leaving_ = false;
}

bool SkipFeedbackMotion::Active(std::int64_t now_us) const {
  if (!shown_.has_value()) {
    return false;
  }
  const std::int64_t beat =
      look_ == umbra::ui::SkipFeedback::kArrow ? kSkipTurnUs : kSkipNudgeUs;
  return leaving_ || now_us - arrived_us_ < kSkipArriveUs ||
         (beating_ && now_us - beat_us_ < beat);
}

std::optional<SkipFrame> SkipFeedbackMotion::At(std::int64_t now_us,
                                                bool reduced_motion) const {
  if (!shown_.has_value() || (reduced_motion && leaving_)) {
    return std::nullopt;
  }
  SkipFrame frame{.backwards = shown_->backwards, .seconds = shown_->seconds};
  if (reduced_motion) {
    return frame;
  }
  frame.arrival = EvaluateEasing(kSkipArriveEase,
                                 Ratio(now_us - arrived_us_, kSkipArriveUs));
  if (leaving_) {
    frame.alpha = 1 - EvaluateEasing(kSkipFadeEase,
                                     Ratio(now_us - left_us_, kSkipFadeUs));
  }
  if (beating_) {
    const std::int64_t span =
        look_ == umbra::ui::SkipFeedback::kArrow ? kSkipTurnUs : kSkipNudgeUs;
    const float progress =
        EvaluateEasing(kSkipBeatEase, Ratio(now_us - beat_us_, span));
    frame.beat = progress < kSkipBeatPeak
                     ? progress / kSkipBeatPeak
                     : (1 - progress) / (1 - kSkipBeatPeak);
  }
  return frame;
}

std::optional<SkipSpot> PlaceSkip(const SkipSurroundings& around) {
  const auto [width, height] = around.viewport;
  const bool minimal = width < kMinimalPlayerWidth;
  const bool tall = around.upright && width >= kNarrowPlayerWidth;
  float size = around.edge ? kSkipEdgeSize : kSkipWideSize;
  if (width < kNarrowPlayerWidth) {
    size = kNarrowSeekFeedbackSize;
  } else if (!tall && width < kSmallPlayerWidth) {
    size = kSmallSeekFeedbackSize;
  } else if (!tall && width < kCompactPlayerWidth) {
    size = kCompactSeekFeedbackSize;
  }
  if (around.disc && around.play_size > 0) {
    size = around.play_size;
  }
  float side = kSeekFeedbackSideCentreRatio;
  if (minimal) {
    side = kMinimalSeekFeedbackSideCentreRatio;
  } else if (tall) {
    side = kSkipUprightSide;
  }
  const float x = width * (around.backwards ? side : 1 - side);
  float y = height * (around.play_size > 0 ? around.play_centre : 0.5F);
  if (minimal) {
    y = height * kMinimalPlayCentreRatio;
  } else if (width < kNarrowPlayerWidth) {
    y = (height - around.control_height - kSkipNarrowClearance) / 2;
  } else if (!tall && width < kSmallPlayerWidth && around.play_size <= 0) {
    y = height * kSmallSeekFeedbackCentreRatio;
  }
  if (around.statistics) {
    if (width < kSmallPlayerWidth && !around.upright) {
      return std::nullopt;
    }
    size = kSkipStatisticsSize;
    const float top = height * (around.upright ? kSkipUprightStatisticsTop
                                               : kSkipStatisticsTop);
    y = (top + height - around.control_height + kSkipStatisticsOverlap) / 2;
  }
  if (around.clear_bottom < y + (size / 2)) {
    size = std::min(size, around.clear_bottom);
    y = around.clear_bottom - (size / 2);
  }
  if (size < kSkipSmallestSize) {
    return std::nullopt;
  }
  return SkipSpot{.centre = Point{x, y}, .size = size};
}

SkipStroke StrokeForBar(float bar_height) {
  return kSkipStrokes[RingIndex(bar_height)];
}

const SkipRing& SkipShapes::For(float bar_height, bool backwards) const {
  return rings[RingIndex(bar_height)][backwards ? 1 : 0];
}

SkipShapes BuildSkipShapes() {
  SkipShapes shapes;
  for (std::size_t index = 0; index < kSkipStrokes.size(); ++index) {
    const float width = kSkipStrokes[index].ring;
    shapes.rings[index] = {Ring(kForwards, width), Ring(kBackwards, width)};
  }
  return shapes;
}

}
