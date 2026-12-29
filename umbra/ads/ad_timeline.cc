#include "umbra/ads/ad_timeline.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/media_time.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

struct BreakOrder {
  MediaTime start;
  std::size_t index;

  friend auto operator<=>(const BreakOrder&, const BreakOrder&) = default;
};

template <typename Break>
std::vector<BreakOrder> ChronologicalOrder(const std::vector<Break>& breaks,
                                           MediaTime Break::* start) {
  std::vector<BreakOrder> order;
  order.reserve(breaks.size());
  for (std::size_t i = 0; i < breaks.size(); ++i) {
    order.push_back({.start = breaks[i].*start, .index = i});
  }
  std::ranges::make_heap(order);
  std::ranges::sort_heap(order);
  return order;
}

bool IsFiniteNonNegative(MediaTime time) {
  return time.is_finite() && time >= MediaTime::Zero();
}

bool IsFiniteNonNegative(TimeDelta delta) {
  return delta.is_finite() && delta >= TimeDelta::Zero();
}

absl::Status Validate(const std::string& id, MediaTime start,
                      TimeDelta ad_duration, TimeDelta content_advance) {
  if (!IsFiniteNonNegative(start)) {
    return absl::InvalidArgumentError(
        absl::StrCat("ad break '", id, "' has no finite start time"));
  }
  if (!IsFiniteNonNegative(ad_duration)) {
    return absl::InvalidArgumentError(
        absl::StrCat("ad break '", id, "' has no finite duration"));
  }
  if (!IsFiniteNonNegative(content_advance)) {
    return absl::InvalidArgumentError(
        absl::StrCat("ad break '", id, "' has no finite content advance"));
  }
  return absl::OkStatus();
}

}

absl::StatusOr<AdTimeline> AdTimeline::FromContentBreaks(
    std::vector<ContentBreak> breaks) {
  std::vector<TimelineBreak> resolved;
  resolved.reserve(breaks.size());
  TimeDelta offset = TimeDelta::Zero();
  MediaTime previous_resume = MediaTime::Zero();
  for (const auto& [start, index] :
       ChronologicalOrder(breaks, &ContentBreak::content_start)) {
    ContentBreak& ad_break = breaks[index];
    absl::Status status = Validate(ad_break.id, start, ad_break.ad_duration,
                                   ad_break.content_advance);
    if (!status.ok()) {
      return status;
    }
    if (start < previous_resume) {
      return absl::InvalidArgumentError(absl::StrCat(
          "ad break '", ad_break.id, "' starts inside the content that the ",
          "previous break replaces"));
    }
    TimelineBreak entry;
    entry.id = std::move(ad_break.id);
    entry.content_start = start;
    entry.content_resume = start + ad_break.content_advance;
    entry.stream_start = start + offset;
    entry.stream_end = entry.stream_start + ad_break.ad_duration;
    offset = entry.stream_end - entry.content_resume;
    previous_resume = entry.content_resume;
    resolved.push_back(std::move(entry));
  }
  return AdTimeline(std::move(resolved));
}

absl::StatusOr<AdTimeline> AdTimeline::FromStreamBreaks(
    std::vector<StreamBreak> breaks) {
  std::vector<TimelineBreak> resolved;
  resolved.reserve(breaks.size());
  TimeDelta offset = TimeDelta::Zero();
  MediaTime previous_end = MediaTime::Zero();
  for (const auto& [start, index] :
       ChronologicalOrder(breaks, &StreamBreak::stream_start)) {
    StreamBreak& ad_break = breaks[index];
    absl::Status status =
        Validate(ad_break.id, start, ad_break.ad_duration, TimeDelta::Zero());
    if (!status.ok()) {
      return status;
    }
    if (start < previous_end) {
      return absl::InvalidArgumentError(
          absl::StrCat("ad break '", ad_break.id,
                       "' overlaps the previous break in stream time"));
    }
    TimelineBreak entry;
    entry.id = std::move(ad_break.id);
    entry.stream_start = start;
    entry.stream_end = entry.stream_start + ad_break.ad_duration;
    entry.content_start = entry.stream_start - offset;
    entry.content_resume = entry.content_start;
    offset = offset + ad_break.ad_duration;
    previous_end = entry.stream_end;
    resolved.push_back(std::move(entry));
  }
  return AdTimeline(std::move(resolved));
}

absl::StatusOr<AdTimeline> AdTimeline::FromLiveStreamBreaks(
    std::vector<StreamBreak> breaks) {
  absl::StatusOr<AdTimeline> timeline = FromStreamBreaks(std::move(breaks));
  if (timeline.ok()) {
    timeline->UseLiveStreamTime();
  }
  return timeline;
}

void AdTimeline::UseLiveStreamTime() {
  for (TimelineBreak& entry : breaks_) {
    entry.content_start = entry.stream_start;
    entry.content_resume = entry.stream_end;
  }
  content_equals_stream_ = true;
}

MediaTime AdTimeline::ContentTimeForStreamTime(MediaTime stream_time) const {
  if (!stream_time.is_finite() || content_equals_stream_) {
    return stream_time;
  }
  auto after = std::ranges::upper_bound(breaks_, stream_time, {},
                                        &TimelineBreak::stream_start);
  if (after == breaks_.begin()) {
    return stream_time;
  }
  const TimelineBreak& entry = *(after - 1);
  if (stream_time < entry.stream_end) {
    return entry.content_start;
  }
  return entry.content_resume + (stream_time - entry.stream_end);
}

MediaTime AdTimeline::StreamTimeForContentTime(
    MediaTime content_time, BoundaryPreference preference) const {
  if (!content_time.is_finite() || content_equals_stream_) {
    return content_time;
  }
  auto after = breaks_.begin();
  if (preference == BoundaryPreference::kAfterBreak) {
    after = std::ranges::upper_bound(breaks_, content_time, {},
                                     &TimelineBreak::content_start);
  } else {
    after = std::ranges::lower_bound(breaks_, content_time, {},
                                     &TimelineBreak::content_start);
  }
  if (after == breaks_.begin()) {
    return content_time;
  }
  const TimelineBreak& entry = *(after - 1);
  if (content_time < entry.content_resume) {
    return preference == BoundaryPreference::kAfterBreak ? entry.stream_end
                                                         : entry.stream_start;
  }
  return entry.stream_end + (content_time - entry.content_resume);
}

std::optional<TimelineBreak> AdTimeline::PreviousBreakForStreamTime(
    MediaTime stream_time) const {
  if (!stream_time.is_finite()) {
    return std::nullopt;
  }
  auto after = std::ranges::upper_bound(breaks_, stream_time, {},
                                        &TimelineBreak::stream_start);
  if (after == breaks_.begin()) {
    return std::nullopt;
  }
  return *(after - 1);
}

std::optional<BreakPosition> AdTimeline::BreakAtStreamTime(
    MediaTime stream_time) const {
  std::optional<TimelineBreak> previous =
      PreviousBreakForStreamTime(stream_time);
  if (!previous.has_value() || stream_time >= previous->stream_end) {
    return std::nullopt;
  }
  BreakPosition position;
  position.offset = stream_time - previous->stream_start;
  position.ad_break = *std::move(previous);
  return position;
}

TimeDelta AdTimeline::TotalAdDuration() const {
  TimeDelta total = TimeDelta::Zero();
  for (const TimelineBreak& entry : breaks_) {
    total = total + (entry.stream_end - entry.stream_start);
  }
  return total;
}

ElementTimes ElementTimesForStreamTime(AdModel model,
                                       const AdTimeline& timeline,
                                       MediaTime stream_time) {
  if (model == AdModel::kNone || model == AdModel::kClientSide) {
    return ElementTimes{.current_time = stream_time,
                        .content_time = stream_time,
                        .current_break = std::nullopt};
  }
  const MediaTime content_time = timeline.ContentTimeForStreamTime(stream_time);
  return ElementTimes{
      .current_time = model == AdModel::kStitched ? stream_time : content_time,
      .content_time = content_time,
      .current_break = timeline.BreakAtStreamTime(stream_time)};
}

MediaTime StreamTimeForCurrentTime(AdModel model, const AdTimeline& timeline,
                                   MediaTime current_time,
                                   BoundaryPreference preference) {
  if (model != AdModel::kServerGuided) {
    return current_time;
  }
  return timeline.StreamTimeForContentTime(current_time, preference);
}

TimeDelta ContentDuration(const AdTimeline& timeline,
                          TimeDelta stream_duration) {
  if (!stream_duration.is_finite()) {
    return stream_duration;
  }
  return timeline.ContentTimeForStreamTime(MediaTime::Zero() +
                                           stream_duration) -
         MediaTime::Zero();
}

TimeDelta ElementDuration(AdModel model, const AdTimeline& timeline,
                          TimeDelta stream_duration) {
  switch (model) {
    case AdModel::kNone:
    case AdModel::kClientSide:
    case AdModel::kStitched:
      return stream_duration;
    case AdModel::kServerGuided:
      return ContentDuration(timeline, stream_duration);
  }
  return stream_duration;
}

}
