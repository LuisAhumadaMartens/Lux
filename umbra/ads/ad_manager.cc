#include "umbra/ads/ad_manager.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/manifest_bridge.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/manifest/presentation.h"

namespace umbra::ads {
namespace {

bool IsFiniteDuration(penumbra::TimeDelta duration) {
  return duration.is_finite() && duration >= penumbra::TimeDelta::Zero();
}

}

std::optional<penumbra::MediaTime> ResolveOffset(
    const AdOffset& offset, penumbra::TimeDelta content_duration) {
  if (!IsFiniteDuration(content_duration)) {
    return std::nullopt;
  }
  switch (offset.kind) {
    case OffsetKind::kStart:
      return penumbra::MediaTime::Zero();
    case OffsetKind::kEnd:
      return penumbra::MediaTime::FromMicroseconds(
          content_duration.InMicroseconds());
    case OffsetKind::kAbsolute: {
      if (!std::isfinite(offset.value) || offset.value < 0.0 ||
          offset.value >
              static_cast<double>(std::numeric_limits<int64_t>::max()) /
                  1'000'000.0) {
        return std::nullopt;
      }
      return penumbra::MediaTime::FromMicroseconds(
          static_cast<int64_t>(std::llround(offset.value * 1'000'000.0)));
    }
    case OffsetKind::kPercentage: {
      if (!std::isfinite(offset.value) || offset.value < 0.0 ||
          offset.value > 100.0) {
        return std::nullopt;
      }
      const long double micros =
          static_cast<long double>(content_duration.InMicroseconds()) *
          static_cast<long double>(offset.value) / 100.0L;
      if (micros >
          static_cast<long double>(std::numeric_limits<int64_t>::max())) {
        return std::nullopt;
      }
      return penumbra::MediaTime::FromMicroseconds(
          static_cast<int64_t>(std::llround(micros)));
    }
  }
  return std::nullopt;
}

std::optional<AdBreak> FromManifestCue(const umbra::manifest::AdBreak& cue) {
  if (cue.id.empty() || !cue.start.is_finite()) {
    return std::nullopt;
  }
  AdBreak ad_break;
  ad_break.id = cue.id;
  if (cue.interstitial) {
    const umbra::manifest::HlsInterstitial& interstitial = *cue.interstitial;
    ad_break.restrict_skip = interstitial.restrict_skip;
    ad_break.restrict_jump = interstitial.restrict_jump;
    ad_break.timeline_occupies =
        interstitial.timeline_occupies ==
                umbra::manifest::InterstitialTimelineOccupies::kRange
            ? TimelineOccupies::kRange
            : TimelineOccupies::kPoint;
    ad_break.timeline_style =
        interstitial.timeline_style ==
                umbra::manifest::InterstitialTimelineStyle::kPrimary
            ? TimelineStyle::kPrimary
            : TimelineStyle::kHighlight;
  }
  ad_break.offset = {
      .kind = OffsetKind::kAbsolute,
      .value = static_cast<double>(cue.start.InMicroseconds()) / 1'000'000.0};
  if (cue.duration.is_finite()) {
    ad_break.scheduled_duration = cue.duration;
  }
  return ad_break;
}

ProviderResult AdProvider::StartScheduledAd(const AdBreak& ad_break,
                                            std::size_t pod_index) {
  if (pod_index >= ad_break.pod.ads.size()) {
    return {.ok = false,
            .provider_code = "invalid-pod-index",
            .message = "ad index is outside the scheduled pod"};
  }
  return Start(ad_break.pod.ads[pod_index]);
}

std::optional<ProviderMediaProgress> AdProvider::AdvanceMedia(
    penumbra::MediaTime now) {
  static_cast<void>(now);
  return std::nullopt;
}

AdManager::AdManager(AdManagerOptions options, ContentController& content,
                     AdProvider& provider,
                     std::function<void(const AdErrorEvent&)> on_ad_error)
    : options_(std::move(options)),
      content_(content),
      provider_(provider),
      on_ad_error_(std::move(on_ad_error)) {}

AdManager::~AdManager() = default;

ScheduleResult AdManager::SetBreaks(std::vector<AdBreak> breaks,
                                    penumbra::TimeDelta content_duration) {
  if (active_break_ || content_start_pending_) {
    return {.ok = false, .message = "cannot replace an active ad schedule"};
  }
  if (!IsFiniteDuration(content_duration)) {
    return {.ok = false, .message = "content duration must be finite"};
  }
  std::set<std::string> ids;
  std::vector<ScheduledBreak> scheduled;
  scheduled.reserve(breaks.size());
  for (AdBreak& ad_break : breaks) {
    if (ad_break.id.empty() || !ids.insert(ad_break.id).second) {
      return {.ok = false, .message = "ad break ids must be unique"};
    }
    const std::optional<penumbra::MediaTime> time =
        ResolveOffset(ad_break.offset, content_duration);
    if (!time || *time > penumbra::MediaTime::FromMicroseconds(
                             content_duration.InMicroseconds())) {
      return {.ok = false, .message = "ad break offset is invalid"};
    }
    if (ad_break.pod.size == 0) {
      ad_break.pod.size = ad_break.pod.ads.size();
    }
    for (const Ad& ad : ad_break.pod.ads) {
      if (ad.id.empty() ||
          (ad.duration.is_finite() &&
           ad.duration < penumbra::TimeDelta::Zero()) ||
          (ad.skip_offset.is_finite() &&
           ad.skip_offset < penumbra::TimeDelta::Zero())) {
        return {.ok = false, .message = "ad metadata is invalid"};
      }
    }
    scheduled.push_back({std::move(ad_break), *time});
  }
  std::ranges::stable_sort(
      scheduled, [](const ScheduledBreak& left, const ScheduledBreak& right) {
        return left.time < right.time;
      });
  breaks_ = std::move(scheduled);
  prefetched_.assign(breaks_.size(), false);
  content_duration_ = content_duration;
  queued_.clear();
  active_break_.reset();
  return {};
}

void AdManager::StartContent(penumbra::MediaTime now) {
  last_now_ = now;
  if (content_started_) {
    return;
  }
  content_started_ = true;
  PrefetchDue(penumbra::MediaTime::Zero());
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    if (breaks_[index].time == penumbra::MediaTime::Zero() &&
        !IsPlayed(breaks_[index])) {
      queued_.push_back(index);
    }
  }
  if (queued_.empty()) {
    content_.BeginContent();
  } else {
    content_start_pending_ = true;
    PlayQueued(now);
  }
}

void AdManager::OnContentTime(penumbra::MediaTime previous,
                              penumbra::MediaTime current,
                              penumbra::MediaTime now) {
  last_now_ = now;
  if (!content_started_ || active_break_ || current < previous) {
    return;
  }
  PrefetchDue(current);
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    const ScheduledBreak& scheduled = breaks_[index];
    if (scheduled.time > previous && scheduled.time <= current &&
        scheduled.time != penumbra::MediaTime::FromMicroseconds(
                              content_duration_.InMicroseconds()) &&
        !IsPlayed(scheduled)) {
      queued_.push_back(index);
    }
  }
  PlayQueued(now);
}

std::vector<std::string> AdManager::QueueCrossed(penumbra::MediaTime previous,
                                                 penumbra::MediaTime target) {
  std::vector<std::size_t> crossed;
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    if (breaks_[index].time > previous && breaks_[index].time <= target &&
        !IsPlayed(breaks_[index])) {
      crossed.push_back(index);
    }
  }
  std::vector<std::size_t> selected;
  if (options_.seek_policy == SeekPolicy::kAll) {
    selected = crossed;
  } else if (options_.seek_policy == SeekPolicy::kLast && !crossed.empty()) {
    selected.push_back(crossed.back());
  }
  std::vector<std::size_t> to_play;
  std::vector<std::string> queued_ids;
  for (const std::size_t index : crossed) {
    const bool selected_break =
        std::ranges::find(selected, index) != selected.end();
    if (selected_break || breaks_[index].ad_break.restrict_jump) {
      to_play.push_back(index);
      queued_ids.push_back(breaks_[index].ad_break.id);
    } else {
      breaks_[index].ad_break.played = true;
    }
  }
  queued_.insert(queued_.end(), to_play.begin(), to_play.end());
  return queued_ids;
}

bool AdManager::ActiveBreakRestrictsSkip() const {
  return active_break_ && breaks_[*active_break_].ad_break.restrict_skip;
}

void AdManager::ReportRestriction(RestrictionKind kind) const {
  if (!options_.on_restriction || !active_break_) {
    return;
  }
  const AdBreak& ad_break = breaks_[*active_break_].ad_break;
  AdRestrictionEvent event;
  event.kind = kind;
  event.break_id = ad_break.id;
  if (active_ad_ < ad_break.pod.ads.size()) {
    event.ad_id = ad_break.pod.ads[active_ad_].id;
  }
  options_.on_restriction(event);
}

SeekOutcome AdManager::Seek(penumbra::MediaTime previous,
                            penumbra::MediaTime target,
                            penumbra::MediaTime now) {
  last_now_ = now;
  SeekOutcome outcome;
  if (target > previous && ActiveBreakRestrictsSkip()) {
    outcome.accepted = false;
    ReportRestriction(RestrictionKind::kSeekDuringAd);
    return outcome;
  }
  if (target < previous) {
    content_.SeekContent(target);
    return outcome;
  }
  outcome.queued_break_ids = QueueCrossed(previous, target);
  content_.SeekContent(target);
  PlayQueued(now);
  return outcome;
}

bool AdManager::AllowRate(double rate) {
  if (rate > 1.0 && ActiveBreakRestrictsSkip()) {
    ReportRestriction(RestrictionKind::kRateDuringAd);
    return false;
  }
  return true;
}

void AdManager::ContentEnded(penumbra::MediaTime now) {
  last_now_ = now;
  if (content_ended_) {
    return;
  }
  content_ended_ = true;
  ended_pending_ = true;
  if (!active_break_ && !post_rolls_queued_) {
    for (std::size_t index = 0; index < breaks_.size(); ++index) {
      if (breaks_[index].time == penumbra::MediaTime::FromMicroseconds(
                                     content_duration_.InMicroseconds()) &&
          !IsPlayed(breaks_[index])) {
        queued_.push_back(index);
      }
    }
    post_rolls_queued_ = true;
    PlayQueued(now);
  }
}

bool AdManager::ExpireIfTimedOut(penumbra::MediaTime now) {
  if (watchdog_since_.is_finite() &&
      IsFiniteDuration(options_.provider_timeout) &&
      now - watchdog_since_ >= options_.provider_timeout) {
    FailBreak(ProviderStage::kTimeout, {.ok = false,
                                        .provider_code = "timeout",
                                        .message = "ad provider timed out"});
    return true;
  }
  return false;
}

void AdManager::Tick(penumbra::MediaTime now) {
  if (active_break_ && !std::exchange(provider_ready_, false)) {
    return;
  }
  last_now_ = now;
  if (!active_break_) {
    PlayQueued(now);
    return;
  }
  auto media = provider_.AdvanceMedia(now);
  if (!media && ExpireIfTimedOut(now)) {
    return;
  }
  const ProviderProgress progress =
      media ? std::move(media->progress) : provider_.Advance(now);
  if (!progress.ok) {
    FailBreak(ProviderStage::kAdvance, {.ok = false,
                                        .provider_code = progress.provider_code,
                                        .message = progress.message});
    return;
  }
  if (media) {
    const bool advanced =
        media->media_time.is_finite() && media->media_time > creative_time_;
    if (advanced) {
      creative_time_ = media->media_time;
    }
    if (advanced || media->resumed || ad_paused_) {
      watchdog_since_ = now;
    } else if (!progress.complete && !media->paused && ExpireIfTimedOut(now)) {
      return;
    }
    ad_paused_ = media->paused;
    ReportProgress(now, completed_ads_time_ + creative_time_);
  }
  if (progress.complete) {
    FinishAd(now);
  }
  if (!media) {
    ReportProgress(now);
  }
  if (!progress.complete) {
    provider_ready_ = true;
  }
}

bool AdManager::InAdBreak() const { return active_break_.has_value(); }

bool AdManager::EndedPending() const { return ended_pending_; }

std::vector<penumbra::MediaTime> AdManager::CuePoints() const {
  std::vector<penumbra::MediaTime> cue_points;
  cue_points.reserve(breaks_.size());
  for (const ScheduledBreak& scheduled : breaks_) {
    cue_points.push_back(scheduled.time);
  }
  return cue_points;
}

std::vector<AdMarker> AdManager::Markers() const {
  std::vector<AdMarker> markers;
  markers.reserve(breaks_.size());
  for (const ScheduledBreak& scheduled : breaks_) {
    const AdBreak& ad_break = scheduled.ad_break;
    AdMarker marker;
    marker.break_id = ad_break.id;
    marker.start = scheduled.time;
    marker.occupies = ad_break.timeline_occupies;
    marker.style = ad_break.timeline_style;
    marker.played = ad_break.played;
    if (ad_break.timeline_occupies == TimelineOccupies::kRange &&
        ad_break.scheduled_duration) {
      marker.duration = *ad_break.scheduled_duration;
    }
    markers.push_back(std::move(marker));
  }
  return markers;
}

bool AdManager::BeginBreak(std::size_t index, penumbra::MediaTime now) {
  if (index >= breaks_.size() || breaks_[index].ad_break.pod.ads.empty()) {
    if (index < breaks_.size()) {
      breaks_[index].ad_break.played = true;
    }
    return false;
  }
  active_break_ = index;
  active_ad_ = 0;
  breaks_[index].ad_break.pod.position = 0;
  snapshot_ = content_.Snapshot();
  content_.PauseContent();
  break_started_ = now;
  completed_ads_time_ = penumbra::TimeDelta::Zero();
  creative_time_ = penumbra::TimeDelta::Zero();
  ReportProgress(now);
  const AdBreak& ad_break = breaks_[index].ad_break;
  const ProviderResult prepare_status = provider_.Prepare(ad_break);
  if (!prepare_status.ok) {
    FailBreak(ProviderStage::kPrepare, prepare_status);
    return true;
  }
  if (StartCurrentAd(ad_break, now)) {
    DispatchTracking("breakStart", ad_break);
  }
  return true;
}

bool AdManager::StartCurrentAd(const AdBreak& ad_break,
                               penumbra::MediaTime now) {
  watchdog_since_ = now;
  ad_paused_ = false;
  creative_time_ = penumbra::TimeDelta::Zero();
  const ProviderResult status =
      provider_.StartScheduledAd(ad_break, active_ad_);
  if (!status.ok) {
    FailBreak(ProviderStage::kStart, status);
  } else {
    provider_ready_ = true;
  }
  return status.ok;
}

void AdManager::FinishBreak() {
  if (!active_break_) {
    return;
  }
  breaks_[*active_break_].ad_break.played = true;
  DispatchTracking("breakEnd", breaks_[*active_break_].ad_break);
  if (options_.on_break_end) {
    options_.on_break_end(breaks_[*active_break_].ad_break);
  }
  if (snapshot_) {
    content_.ResumeContent(*snapshot_);
  }
  snapshot_.reset();
  active_break_.reset();
  if (content_ended_ && !post_rolls_queued_) {
    for (std::size_t index = 0; index < breaks_.size(); ++index) {
      if (breaks_[index].time == penumbra::MediaTime::FromMicroseconds(
                                     content_duration_.InMicroseconds()) &&
          !IsPlayed(breaks_[index])) {
        queued_.push_back(index);
      }
    }
    post_rolls_queued_ = true;
  }
  if (queued_.empty() && ended_pending_) {
    ended_pending_ = false;
    content_.DispatchEnded();
  } else {
    PlayQueued(last_now_);
  }
}

void AdManager::ReportProgress(
    penumbra::MediaTime now,
    std::optional<penumbra::TimeDelta> media_elapsed) const {
  if (!active_break_ || !options_.on_break_progress || !now.is_finite() ||
      !break_started_.is_finite()) {
    return;
  }
  options_.on_break_progress(breaks_[*active_break_].ad_break,
                             media_elapsed.value_or(now - break_started_));
}

void AdManager::FailBreak(ProviderStage stage, const ProviderResult& status) {
  if (!active_break_) {
    return;
  }
  const AdBreak& ad_break = breaks_[*active_break_].ad_break;
  const std::string ad_id = active_ad_ < ad_break.pod.ads.size()
                                ? ad_break.pod.ads[active_ad_].id
                                : std::string();
  if (on_ad_error_) {
    on_ad_error_(AdErrorEvent{.break_id = ad_break.id,
                              .ad_id = ad_id,
                              .code = umbra::base::ErrorCode::kAdsUnavailable,
                              .stage = stage,
                              .provider_code = status.provider_code,
                              .message = status.message});
  }
  DispatchTracking("error", ad_break);
  FinishBreak();
}

void AdManager::FinishAd(penumbra::MediaTime now) {
  if (!active_break_) {
    return;
  }
  AdBreak& ad_break = breaks_[*active_break_].ad_break;
  if (active_ad_ < ad_break.pod.ads.size()) {
    ad_break.pod.ads[active_ad_].played = true;
  }
  ++active_ad_;
  ad_break.pod.position = active_ad_;
  if (active_ad_ >= ad_break.pod.ads.size()) {
    FinishBreak();
    return;
  }
  completed_ads_time_ = completed_ads_time_ + creative_time_;
  StartCurrentAd(ad_break, now);
}

void AdManager::PlayQueued(penumbra::MediaTime now) {
  while (!active_break_ && !queued_.empty()) {
    const std::size_t index = queued_.front();
    queued_.erase(queued_.begin());
    if (IsPlayed(breaks_[index])) {
      continue;
    }
    if (BeginBreak(index, now)) {
      return;
    }
  }
  if (queued_.empty() && ended_pending_ && !active_break_) {
    ended_pending_ = false;
    content_.DispatchEnded();
  } else if (queued_.empty() && content_start_pending_ && !active_break_) {
    content_start_pending_ = false;
    content_.BeginContent();
  }
}

bool AdManager::IsPlayed(const ScheduledBreak& scheduled) const {
  if (options_.replay_played_breaks) {
    return false;
  }
  return scheduled.ad_break.played;
}

void AdManager::PrefetchDue(penumbra::MediaTime position) {
  if (!options_.on_prefetch || !position.is_finite() ||
      !options_.prefetch_lead.is_finite() ||
      options_.prefetch_lead < penumbra::TimeDelta::Zero()) {
    return;
  }
  const penumbra::TimeDelta lead = options_.prefetch_lead;
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    if (prefetched_[index] || breaks_[index].ad_break.sources.empty() ||
        breaks_[index].time < position ||
        breaks_[index].time - position > lead) {
      continue;
    }
    prefetched_[index] = true;
    options_.on_prefetch(breaks_[index].ad_break);
  }
}

void AdManager::DispatchTracking(std::string_view event,
                                 const AdBreak& ad_break) const {
  if (!options_.on_tracking_event) {
    return;
  }
  for (const AdBreakTrackingEvent& tracking : ad_break.tracking_events) {
    if (tracking.event == event) {
      options_.on_tracking_event(event, tracking.uri, ad_break);
    }
  }
}

}
