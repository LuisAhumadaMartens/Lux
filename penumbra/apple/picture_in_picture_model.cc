#include "penumbra/apple/picture_in_picture_model.h"

#include <algorithm>
#include <cmath>

#include "penumbra/apple/now_playing_controller.h"

namespace penumbra::apple {

PictureInPictureTimeRange ComputePictureInPictureTimeRange(
    const PictureInPictureTimeline& timeline) {
  PictureInPictureTimeRange range;
  if (timeline.live) {
    const double window =
        timeline.seekable_end_seconds - timeline.seekable_start_seconds;
    if (timeline.seekable && std::isfinite(window) && window > 0.0) {
      range.start_seconds = timeline.seekable_start_seconds;
      range.duration_seconds = window;
      return range;
    }
    range.indefinite = true;
    return range;
  }
  if (std::isfinite(timeline.duration_seconds) &&
      timeline.duration_seconds > 0.0) {
    range.duration_seconds = timeline.duration_seconds;
    return range;
  }
  range.indefinite = true;
  return range;
}

PictureInPictureModel::PictureInPictureModel(
    const PictureInPictureConfig& config, TransportControl& transport)
    : config_(config), transport_(transport) {}

void PictureInPictureModel::UpdateTimeline(
    const PictureInPictureTimeline& timeline) {
  timeline_ = timeline;
  has_timeline_ = true;
}

bool PictureInPictureModel::CanStart() const {
  return config_.enabled && has_timeline_;
}

bool PictureInPictureModel::StartsAutomaticallyFromInline() const {
  return CanStart() && config_.start_automatically_from_inline &&
         timeline_.playing;
}

PictureInPictureTimeRange PictureInPictureModel::TimeRange() const {
  return ComputePictureInPictureTimeRange(timeline_);
}

bool PictureInPictureModel::SkipAllowed() const {
  return CanStart() && timeline_.seekable && !timeline_.seek_locked &&
         !TimeRange().indefinite;
}

void PictureInPictureModel::SetPlaying(bool playing) {
  if (!CanStart()) {
    return;
  }
  if (playing) {
    transport_.Play();
  } else {
    transport_.Pause();
  }
}

PictureInPictureSkipResult PictureInPictureModel::SkipByInterval(
    double delta_seconds) {
  if (!SkipAllowed() || !std::isfinite(delta_seconds)) {
    return PictureInPictureSkipResult::kRejected;
  }
  const PictureInPictureTimeRange range = TimeRange();
  const double low = range.start_seconds;
  const double high = range.start_seconds + range.duration_seconds;
  const double target = transport_.CurrentTimeSeconds() + delta_seconds;
  const double clamped = std::clamp(target, low, high);
  transport_.SeekTo(clamped);
  return clamped == target ? PictureInPictureSkipResult::kSkipped
                           : PictureInPictureSkipResult::kClamped;
}

}
