#include "umbra/ads/ad_clock.h"

#include <optional>
#include <utility>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {

using penumbra::MediaTime;

AdClock::AdClock(AdModel model, AdTimeline timeline)
    : model_(model), timeline_(std::move(timeline)) {}

void AdClock::SetTimeline(AdTimeline timeline) {
  timeline_ = std::move(timeline);
}

void AdClock::SetProviderMapping(const ProviderTimeMapping* mapping) {
  provider_ = mapping;
}

bool AdClock::ProviderOwnsMapping() const {
  return provider_ != nullptr && provider_->HasMapping();
}

AdTimes AdClock::TimesAt(MediaTime stream_time) const {
  AdTimes times;
  times.content_time = ContentTimeForStreamTime(stream_time);
  times.current_time =
      model_ == AdModel::kStitched ? stream_time : times.content_time;
  times.current_break = BreakAtStreamTime(stream_time);
  return times;
}

MediaTime AdClock::CurrentTimeForStreamTime(MediaTime stream_time) const {
  if (model_ == AdModel::kStitched) {
    return stream_time;
  }
  return ContentTimeForStreamTime(stream_time);
}

MediaTime AdClock::StreamTimeForCurrentTime(MediaTime current_time) const {
  if (model_ == AdModel::kStitched) {
    return current_time;
  }
  return StreamTimeForContentTime(current_time);
}

MediaTime AdClock::ContentTimeForStreamTime(MediaTime stream_time) const {
  if (!stream_time.is_finite()) {
    return stream_time;
  }
  if (ProviderOwnsMapping()) {
    return provider_->ContentTimeForStreamTime(stream_time);
  }
  return timeline_.ContentTimeForStreamTime(stream_time);
}

MediaTime AdClock::StreamTimeForContentTime(MediaTime content_time) const {
  if (!content_time.is_finite()) {
    return content_time;
  }
  if (ProviderOwnsMapping()) {
    return provider_->StreamTimeForContentTime(content_time);
  }
  return timeline_.StreamTimeForContentTime(content_time);
}

std::optional<TimelineBreak> AdClock::PreviousBreakForStreamTime(
    MediaTime stream_time) const {
  if (!stream_time.is_finite()) {
    return std::nullopt;
  }
  if (ProviderOwnsMapping()) {
    return provider_->PreviousBreakForStreamTime(stream_time);
  }
  return timeline_.PreviousBreakForStreamTime(stream_time);
}

std::optional<BreakPosition> AdClock::BreakAtStreamTime(
    MediaTime stream_time) const {
  std::optional<TimelineBreak> previous =
      PreviousBreakForStreamTime(stream_time);
  if (!previous.has_value() || stream_time < previous->stream_start ||
      stream_time >= previous->stream_end) {
    return std::nullopt;
  }
  BreakPosition position;
  position.offset = stream_time - previous->stream_start;
  position.ad_break = *std::move(previous);
  return position;
}

}
