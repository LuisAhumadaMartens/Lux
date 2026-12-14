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
#include "umbra/ads/interstitial_schedule.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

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
  std::ranges::stable_sort(breaks, {}, &ContentBreak::content_start);
  std::vector<TimelineBreak> resolved;
  resolved.reserve(breaks.size());
  TimeDelta offset = TimeDelta::Zero();
  MediaTime previous_resume = MediaTime::Zero();
  for (ContentBreak& ad_break : breaks) {
    absl::Status status =
        Validate(ad_break.id, ad_break.content_start, ad_break.ad_duration,
                 ad_break.content_advance);
    if (!status.ok()) {
      return status;
    }
    if (ad_break.content_start < previous_resume) {
      return absl::InvalidArgumentError(absl::StrCat(
          "ad break '", ad_break.id, "' starts inside the content that the ",
          "previous break replaces"));
    }
    TimelineBreak entry;
    entry.id = std::move(ad_break.id);
    entry.content_start = ad_break.content_start;
    entry.content_resume = ad_break.content_start + ad_break.content_advance;
    entry.stream_start = ad_break.content_start + offset;
    entry.stream_end = entry.stream_start + ad_break.ad_duration;
    offset = entry.stream_end - entry.content_resume;
    previous_resume = entry.content_resume;
    resolved.push_back(std::move(entry));
  }
  return AdTimeline(std::move(resolved), false);
}

absl::StatusOr<AdTimeline> AdTimeline::FromStreamBreaks(
    std::vector<StreamBreak> breaks) {
  std::ranges::stable_sort(breaks, {}, &StreamBreak::stream_start);
  std::vector<TimelineBreak> resolved;
  resolved.reserve(breaks.size());
  TimeDelta offset = TimeDelta::Zero();
  MediaTime previous_end = MediaTime::Zero();
  for (StreamBreak& ad_break : breaks) {
    absl::Status status = Validate(ad_break.id, ad_break.stream_start,
                                   ad_break.ad_duration, TimeDelta::Zero());
    if (!status.ok()) {
      return status;
    }
    if (ad_break.stream_start < previous_end) {
      return absl::InvalidArgumentError(
          absl::StrCat("ad break '", ad_break.id,
                       "' overlaps the previous break in stream time"));
    }
    TimelineBreak entry;
    entry.id = std::move(ad_break.id);
    entry.stream_start = ad_break.stream_start;
    entry.stream_end = entry.stream_start + ad_break.ad_duration;
    entry.content_start = entry.stream_start - offset;
    entry.content_resume = entry.content_start;
    offset = offset + ad_break.ad_duration;
    previous_end = entry.stream_end;
    resolved.push_back(std::move(entry));
  }
  return AdTimeline(std::move(resolved), false);
}

absl::StatusOr<AdTimeline> AdTimeline::FromLiveStreamBreaks(
    std::vector<StreamBreak> breaks) {
  absl::StatusOr<AdTimeline> timeline = FromStreamBreaks(std::move(breaks));
  if (!timeline.ok()) {
    return timeline;
  }
  std::vector<TimelineBreak> resolved = std::move(timeline->breaks_);
  for (TimelineBreak& entry : resolved) {
    entry.content_start = entry.stream_start;
    entry.content_resume = entry.stream_end;
  }
  return AdTimeline(std::move(resolved), true);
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

InterstitialContentBreaks ContentBreaksFromInterstitials(
    const InterstitialSchedule& schedule) {
  InterstitialContentBreaks result;
  MediaTime previous_resume = MediaTime::Zero();
  for (const ScheduledInterstitial& entry : schedule.entries) {
    const std::string& id = entry.ad_break.id;
    if (!IsFiniteNonNegative(entry.start)) {
      result.warnings.push_back(
          absl::StrCat("interstitial '", id, "' has no start time"));
      continue;
    }
    TimeDelta ad_duration = entry.ad_break.duration;
    if (entry.ad_break.playout_limit.has_value() &&
        (!ad_duration.is_finite() ||
         *entry.ad_break.playout_limit < ad_duration)) {
      ad_duration = *entry.ad_break.playout_limit;
    }
    if (!IsFiniteNonNegative(ad_duration)) {
      result.warnings.push_back(
          absl::StrCat("interstitial '", id, "' has no known duration"));
      continue;
    }
    if (entry.start < previous_resume) {
      result.warnings.push_back(absl::StrCat(
          "interstitial '", id,
          "' starts inside content that an earlier interstitial replaces"));
      continue;
    }
    TimeDelta advance = entry.resume_at.is_finite()
                            ? entry.resume_at - entry.start
                            : TimeDelta::Zero();
    if (!IsFiniteNonNegative(advance)) {
      advance = TimeDelta::Zero();
    }
    previous_resume = entry.start + advance;
    ContentBreak content_break;
    content_break.id = id;
    content_break.content_start = entry.start;
    content_break.ad_duration = ad_duration;
    content_break.content_advance = advance;
    result.breaks.push_back(std::move(content_break));
  }
  return result;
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
