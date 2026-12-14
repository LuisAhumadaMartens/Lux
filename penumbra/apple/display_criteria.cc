#include "penumbra/apple/display_criteria.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

constexpr uint8_t kTransferPq = 16;
constexpr uint8_t kTransferHlg = 18;

}

DynamicRange DynamicRangeOf(const VideoInfo& video) {
  if (video.dolby_vision.has_value()) {
    return DynamicRange::kDolbyVision;
  }
  if (video.color.transfer == kTransferPq) {
    return DynamicRange::kHdr10;
  }
  if (video.color.transfer == kTransferHlg) {
    return DynamicRange::kHlg;
  }
  return DynamicRange::kSdr;
}

std::optional<DisplayCriteria> PlanDisplayCriteria(
    const StreamInfo& stream, const DisplayMatchSettings& settings) {
  const auto* video = std::get_if<VideoInfo>(&stream.format);
  if (video == nullptr) {
    return std::nullopt;
  }
  DisplayCriteria criteria;
  if (settings.match_frame_rate && video->frame_rate.is_positive()) {
    criteria.refresh_rate_hz =
        static_cast<double>(video->frame_rate.numerator()) /
        static_cast<double>(video->frame_rate.denominator());
  }
  if (settings.match_dynamic_range) {
    criteria.dynamic_range = DynamicRangeOf(*video);
  }
  if (criteria.refresh_rate_hz <= 0.0 &&
      criteria.dynamic_range == DynamicRange::kSdr) {
    return std::nullopt;
  }
  criteria.codec = stream.codec;
  criteria.width =
      video->coded_width > 0 ? video->coded_width : video->display_width;
  criteria.height =
      video->coded_height > 0 ? video->coded_height : video->display_height;
  return criteria;
}

DisplayCriteriaController::DisplayCriteriaController(
    std::shared_ptr<DisplayManager> manager)
    : manager_(std::move(manager)) {}

DisplayCriteriaController::~DisplayCriteriaController() { OnStop(); }

void DisplayCriteriaController::OnPlay(const StreamInfo& video,
                                       const DisplayMatchSettings& settings) {
  std::optional<DisplayCriteria> plan;
  if (manager_->IsCriteriaMatchingEnabled()) {
    plan = PlanDisplayCriteria(video, settings);
  }
  if (!plan.has_value()) {
    OnStop();
    return;
  }
  if (applied_ == plan) {
    return;
  }
  manager_->SetPreferredCriteria(plan);
  applied_ = plan;
}

void DisplayCriteriaController::OnStop() {
  if (!applied_.has_value()) {
    return;
  }
  manager_->SetPreferredCriteria(std::nullopt);
  applied_.reset();
}

}
