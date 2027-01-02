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
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/generated/stroked_drawings.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/skip_style.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

float Ratio(std::int64_t elapsed_us, std::int64_t span_us) {
  return std::clamp(
      static_cast<float>(elapsed_us) / static_cast<float>(span_us), 0.0F, 1.0F);
}

std::size_t RingIndex(float bar_height) {
  std::size_t index = 0;
  while (index + 1 < kSkipStrokes.size() &&
         bar_height > kSkipStrokes.at(index).bar_up_to) {
    ++index;
  }
  return index;
}

std::string Document(std::string_view body, float bleed) {
  const float side = kSkipRingBox + (2 * bleed);
  return absl::StrCat(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox=")",
                      -bleed, " ", -bleed, " ", side, " ", side, R"(">)", body,
                      "</svg>");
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

SkipRing Ring(const StrokedDrawing& path, float width) {
  std::string halo;
  for (int layer = 0; layer < kSkipLayers; ++layer) {
    const auto step = static_cast<float>(layer);
    absl::StrAppend(
        &halo, path.outline, R"( fill="none" stroke="currentColor")",
        R"( stroke-linecap="round" stroke-linejoin="round")",
        R"( stroke-width=")",
        width + kSkipHaloWidening - (step * kSkipHaloStep), R"(" opacity=")",
        kSkipHaloOpacity + (step * kSkipHaloOpacityStep), R"("/>)");
  }
  const std::string ring = absl::StrCat(
      path.arc, R"( fill="none" stroke="currentColor")", R"( stroke-width=")",
      width, R"(" stroke-linecap="round"/>)", path.tip,
      R"( fill="currentColor" stroke="currentColor" stroke-width=")",
      width * 0.65F, R"(" stroke-linejoin="round"/>)");
  return SkipRing{.halo = Read(halo, kSkipHaloBleed), .ring = Read(ring, 0)};
}

float SizeFor(const SkipSurroundings& around) {
  const float width = around.viewport.width;
  if (around.disc && around.play_size > 0) {
    return around.play_size;
  }
  if (!around.upright && width < kNarrowPlayerWidth) {
    return kNarrowSeekFeedbackSize;
  }
  if (!around.upright && width < kSmallPlayerWidth) {
    return kSmallSeekFeedbackSize;
  }
  if (!around.upright && width < kCompactPlayerWidth) {
    return kCompactSeekFeedbackSize;
  }
  return around.edge ? kSkipEdgeSize : kSkipWideSize;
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
    beat_us_ = now_us;
    beating_ = look == umbra::ui::SkipFeedback::kArrow;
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
  const bool minimal = !around.upright && width < kMinimalPlayerWidth;
  const bool narrow = !around.upright && width < kNarrowPlayerWidth;
  float size = SizeFor(around);
  float side = kSeekFeedbackSideCentreRatio;
  if (minimal) {
    side = kMinimalSeekFeedbackSideCentreRatio;
  } else if (around.upright) {
    side = kSkipUprightSide;
  }
  const float x = width * (around.backwards ? side : 1 - side);
  float y = height * (around.play_size > 0 ? around.play_centre : 0.5F);
  if (minimal) {
    y = height * kMinimalPlayCentreRatio;
  } else if (narrow) {
    y = (height - around.caption_rest - kSkipNarrowClearance) / 2;
  } else if (!around.upright && width < kSmallPlayerWidth &&
             around.play_size <= 0) {
    y = height * kSmallSeekFeedbackCentreRatio;
  }
  if (around.statistics) {
    if (width < kSmallPlayerWidth && !around.upright) {
      return std::nullopt;
    }
    size = kSkipStatisticsSize;
    const float top = height * (around.upright ? kSkipUprightStatisticsTop
                                               : kSkipStatisticsTop);
    y = (top + height - around.caption_rest + kSkipStatisticsOverlap) / 2;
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
  return kSkipStrokes.at(RingIndex(bar_height));
}

const SkipRing& SkipShapes::For(float bar_height, bool backwards) const {
  return rings.at(RingIndex(bar_height)).at(backwards ? 1 : 0);
}

SkipShapes BuildSkipShapes() {
  SkipShapes shapes;
  for (std::size_t index = 0; index < kSkipStrokes.size(); ++index) {
    const float width = kSkipStrokes.at(index).ring;
    shapes.rings.at(index) = {Ring(kSkipRingForward, width),
                              Ring(kSkipRingBack, width)};
  }
  return shapes;
}

}
