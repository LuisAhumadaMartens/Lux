#include "umbra/manifest/hls_live.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/base/time_ticks.h"
#include "umbra/manifest/hls_delivery.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/hls_refresh.h"
#include "umbra/manifest/ids.h"
#include "umbra/manifest/manifest_error.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/refresh.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"
#include "umbra/source/cmcd.h"
#include "umbra/source/url.h"

namespace umbra::manifest {
namespace {

constexpr absl::Duration kRenditionReportMaxAge = absl::Seconds(10);

using penumbra::TimeDelta;

std::string CanonicalUri(const std::string& uri) {
  const auto resolved = source::ResolveReference(uri, uri);
  return resolved.ok() ? resolved->ToString() : uri;
}

absl::Duration ToAbslDuration(TimeDelta duration) {
  return absl::Microseconds(duration.InMicroseconds());
}

absl::Status HttpStatusError(int status) {
  const std::string message =
      absl::StrCat("HLS media playlist HTTP status ", status);
  if (status == 401 || status == 403) {
    return absl::PermissionDeniedError(message);
  }
  if (status == 404 || status == 410) {
    return absl::NotFoundError(message);
  }
  if (status == 408 || status == 504) {
    return absl::DeadlineExceededError(message);
  }
  if (status == 429 || status >= 500) {
    return absl::UnavailableError(message);
  }
  return absl::InvalidArgumentError(message);
}

std::shared_ptr<const Track> FindTrack(const Presentation& presentation,
                                       const TrackId& id) {
  for (const auto& period : presentation.periods) {
    if (period == nullptr) {
      continue;
    }
    for (const auto& set : period->switching_sets) {
      if (set == nullptr) {
        continue;
      }
      for (const auto& track : set->tracks) {
        if (track != nullptr && track->id == id) {
          return track;
        }
      }
    }
  }
  return nullptr;
}

absl::StatusOr<std::shared_ptr<const SegmentIndex>> PlaylistIndex(
    const std::shared_ptr<const SegmentIndex>& index) {
  if (index == nullptr || index->empty()) {
    return InvalidManifest("HLS media playlist contains no complete segments");
  }
  return index;
}

std::optional<Segment> FirstDatedSegment(const SegmentIndex& index) {
  for (std::size_t position = 0; position < index.size(); ++position) {
    Segment segment = index.At(position);
    if (segment.program_date_time.has_value() && segment.start.is_finite()) {
      return segment;
    }
  }
  return std::nullopt;
}

std::optional<TimeDelta> OffsetFromReferences(
    const Presentation& previous, const std::vector<TrackId>& references,
    const SegmentIndex& incoming) {
  const std::optional<Segment> anchor = FirstDatedSegment(incoming);
  if (!anchor.has_value()) {
    return std::nullopt;
  }
  for (const TrackId& reference : references) {
    const std::shared_ptr<const Track> track = FindTrack(previous, reference);
    const SegmentIndex* index =
        track == nullptr ? nullptr : track->segments.Index();
    if (index == nullptr || index->empty()) {
      continue;
    }
    const std::optional<Segment> dated = FirstDatedSegment(*index);
    if (!dated.has_value()) {
      continue;
    }
    const absl::Time anchor_time =
        anchor->program_date_time.value_or(absl::InfinitePast());
    const absl::Time dated_time =
        dated->program_date_time.value_or(absl::InfinitePast());
    const absl::Duration elapsed = anchor_time - dated_time;
    return dated->start - anchor->start +
           TimeDelta::FromMicroseconds(absl::ToInt64Microseconds(elapsed));
  }
  return std::nullopt;
}

std::shared_ptr<const SegmentIndex> ShiftedIndex(
    const std::shared_ptr<const SegmentIndex>& incoming, TimeDelta offset,
    absl::Status& status) {
  ExplicitSegmentIndexParameters parameters;
  parameters.first_sequence_number = incoming->FirstSequenceNumber();
  parameters.init_sections = incoming->InitSections();
  parameters.key_references = incoming->KeyReferences();
  parameters.segments.reserve(incoming->size());
  for (std::size_t position = 0; position < incoming->size(); ++position) {
    Segment segment = incoming->At(position);
    segment.start = segment.start + offset;
    parameters.segments.push_back(std::move(segment));
  }
  if (const HlsOpenSegment* open = incoming->OpenSegment(); open != nullptr) {
    parameters.open_segment = *open;
    parameters.open_segment->segment.start = open->segment.start + offset;
  }
  auto shifted = ExplicitSegmentIndex::Create(std::move(parameters));
  if (!shifted.ok()) {
    status = shifted.status();
    return nullptr;
  }
  return {*std::move(shifted)};
}

absl::StatusOr<std::pair<std::shared_ptr<const SegmentIndex>, TimeDelta>>
AlignPlaylistIndex(const Presentation& previous, const TrackId& track_id,
                   const std::vector<TrackId>& references,
                   const std::shared_ptr<const SegmentIndex>& incoming) {
  const std::shared_ptr<const Track> track = FindTrack(previous, track_id);
  const SegmentIndex* before =
      track == nullptr ? nullptr : track->segments.Index();
  if (before == nullptr || before->empty()) {
    const std::optional<TimeDelta> offset =
        OffsetFromReferences(previous, references, *incoming);
    if (!offset.has_value() || offset->InMicroseconds() == 0) {
      return std::pair(incoming, TimeDelta::Zero());
    }
    absl::Status status = absl::OkStatus();
    auto shifted = ShiftedIndex(incoming, *offset, status);
    if (!status.ok()) {
      return status;
    }
    return std::pair(std::move(shifted), *offset);
  }
  TimeDelta offset = TimeDelta::Zero();
  const std::int64_t first =
      std::max(before->FirstSequenceNumber(), incoming->FirstSequenceNumber());
  const std::int64_t last =
      std::min(before->LastSequenceNumber(), incoming->LastSequenceNumber());
  if (first <= last) {
    const Segment old_segment = before->At(
        static_cast<std::size_t>(first - before->FirstSequenceNumber()));
    const Segment new_segment = incoming->At(
        static_cast<std::size_t>(first - incoming->FirstSequenceNumber()));
    offset = old_segment.start - new_segment.start;
  } else if (before->LastSequenceNumber() !=
                 std::numeric_limits<std::int64_t>::max() &&
             incoming->FirstSequenceNumber() ==
                 before->LastSequenceNumber() + 1) {
    offset = before->End() - incoming->Start();
  } else {
    const Segment old_segment = before->At(before->size() - 1);
    const Segment new_segment = incoming->At(0);
    if (old_segment.program_date_time.has_value() &&
        new_segment.program_date_time.has_value()) {
      const absl::Duration elapsed = *new_segment.program_date_time -
                                     (*old_segment.program_date_time +
                                      ToAbslDuration(old_segment.duration));
      const TimeDelta media_elapsed =
          TimeDelta::FromMicroseconds(absl::ToInt64Microseconds(elapsed));
      offset = before->End() + media_elapsed - incoming->Start();
    } else {
      return InvalidManifest(
          "a refreshed HLS playlist has no overlap to establish its timeline");
    }
  }
  if (offset.InMicroseconds() == 0) {
    return std::pair(incoming, offset);
  }
  absl::Status status = absl::OkStatus();
  auto shifted = ShiftedIndex(incoming, offset, status);
  if (!status.ok()) {
    return status;
  }
  return std::pair(std::move(shifted), offset);
}

std::optional<TrackId> FirstTrackId(
    const std::vector<HlsMediaPlaylistTarget>& targets) {
  if (targets.empty()) {
    return std::nullopt;
  }
  return targets.front().track;
}

bool SharesTrack(const std::vector<HlsMediaPlaylistTarget>& first,
                 const std::vector<HlsMediaPlaylistTarget>& second) {
  return std::ranges::any_of(first, [&second](const auto& target) {
    return std::ranges::any_of(second, [&target](const auto& other) {
      return target.track == other.track;
    });
  });
}

bool IsInvalidManifestStatus(const absl::Status& status) {
  const auto detail = base::GetErrorDetail(status);
  return detail.ok() && detail->has_value() &&
         detail->value().code == base::ErrorCode::kManifestInvalid;
}

struct PlaylistJobSnapshot {
  std::vector<HlsMediaPlaylistTarget> targets;
  std::optional<PresentationType> type;
  std::optional<LiveInfo> live;
  bool refreshed_since_conflict = true;
};

struct RefreshedPresentation {
  std::shared_ptr<const Presentation> presentation;
  bool window_pending = false;
};

struct ParsedPlaylistUpdate {
  std::shared_ptr<const Presentation> presentation;
  PresentationType type = PresentationType::kDynamic;
  std::optional<LiveInfo> live;
  bool changed = false;
  bool window_pending = false;
  bool progressed = false;
  std::string final_url;
  std::vector<HlsRenditionReport> rendition_reports;
  HlsDeliveryState delivery;
};

absl::Status ReplacePlaylistTrack(
    Presentation& presentation, const HlsMediaPlaylistTarget& target,
    const std::shared_ptr<const SegmentIndex>& index,
    const std::string& final_url) {
  for (std::shared_ptr<const Period>& period : presentation.periods) {
    if (period == nullptr) {
      continue;
    }
    Period period_copy = *period;
    bool period_changed = false;
    for (std::shared_ptr<const SwitchingSet>& set :
         period_copy.switching_sets) {
      if (set == nullptr) {
        continue;
      }
      SwitchingSet set_copy = *set;
      bool set_changed = false;
      for (std::shared_ptr<const Track>& track : set_copy.tracks) {
        if (track == nullptr || track->id != target.track) {
          continue;
        }
        Track track_copy = *track;
        IndexLocation location;
        location.source = IndexLocation::Source::kHlsMediaPlaylist;
        location.uri = final_url.empty() ? target.uri : final_url;
        track_copy.segments =
            SegmentIndexProvider::Deferred(std::move(location))
                .WithIndex(index);
        track = Freeze(std::move(track_copy));
        set = Freeze(std::move(set_copy));
        period_changed = true;
        set_changed = true;
        break;
      }
      if (set_changed) {
        break;
      }
    }
    if (period_changed) {
      period = Freeze(std::move(period_copy));
      return absl::OkStatus();
    }
  }
  return absl::NotFoundError(
      "selected HLS playlist track disappeared during refresh");
}

void UpdateHlsExtension(Presentation& next, const Presentation& media_playlist,
                        const std::string& final_url) {
  if (!media_playlist.hls.has_value()) {
    return;
  }
  if (!next.hls.has_value()) {
    next.hls = HlsPresentationExtension();
  }
  if (media_playlist.hls->start_offset.has_value()) {
    next.hls->start_offset = media_playlist.hls->start_offset;
    next.hls->start_time_precise = media_playlist.hls->start_time_precise;
  }
  if (!final_url.empty()) {
    next.hls->media_playlist_uri = final_url;
  }
  next.hls->part_target_duration = media_playlist.hls->part_target_duration;
  next.hls->can_block_reload = media_playlist.hls->can_block_reload;
  next.hls->playlist_protocol = media_playlist.hls->playlist_protocol;
  for (const HlsDateRange& date_range : media_playlist.hls->date_ranges) {
    const auto existing = std::ranges::find_if(
        next.hls->date_ranges, [&date_range](const HlsDateRange& value) {
          return value.id == date_range.id;
        });
    if (existing == next.hls->date_ranges.end()) {
      next.hls->date_ranges.push_back(date_range);
    } else {
      *existing = date_range;
    }
  }
}

bool AllStatic(const std::vector<PlaylistJobSnapshot>& jobs) {
  return !jobs.empty() &&
         std::ranges::all_of(jobs, [](const PlaylistJobSnapshot& job) {
           return job.type == PresentationType::kStatic;
         });
}

penumbra::MediaTime PresentationEnd(
    const Presentation& presentation,
    const std::vector<PlaylistJobSnapshot>& jobs) {
  penumbra::MediaTime end = penumbra::MediaTime::Zero();
  for (const PlaylistJobSnapshot& job : jobs) {
    for (const HlsMediaPlaylistTarget& target : job.targets) {
      const std::shared_ptr<const Track> track =
          FindTrack(presentation, target.track);
      if (track != nullptr && track->segments.Index() != nullptr &&
          !track->segments.Index()->empty()) {
        end = std::max(end, track->segments.Index()->End());
      }
    }
  }
  return end;
}

std::optional<LiveInfo> LatestLiveInfo(
    const std::vector<PlaylistJobSnapshot>& jobs) {
  std::optional<LiveInfo> live;
  for (const PlaylistJobSnapshot& job : jobs) {
    if (job.live.has_value()) {
      live = job.live;
    }
  }
  if (live) {
    live->growing_window = std::ranges::all_of(jobs, [](const auto& job) {
      return job.live && job.live->growing_window;
    });
  }
  return live;
}

bool AllRefreshedSinceConflict(const std::vector<PlaylistJobSnapshot>& jobs) {
  return std::ranges::all_of(jobs, [](const PlaylistJobSnapshot& job) {
    return job.refreshed_since_conflict;
  });
}

bool UsableWindow(const LiveInfo& live) {
  return live.window_start.is_finite() && live.window_end.is_finite() &&
         live.window_end > live.window_start;
}

void PlacePlaylist(Presentation& media_playlist, TimeDelta offset,
                   penumbra::HttpProtocol protocol) {
  if (media_playlist.hls.has_value()) {
    media_playlist.hls->playlist_protocol = protocol;
  }
  if (!media_playlist.live.has_value()) {
    return;
  }
  LiveInfo& live = *media_playlist.live;
  live.window_start = live.window_start + offset;
  live.window_end = live.window_end + offset;
  if (live.partial_window_end.has_value()) {
    live.partial_window_end = *live.partial_window_end + offset;
  }
}

void NarrowPartialEnd(LiveInfo& live, const SegmentIndex& index) {
  const penumbra::MediaTime partial_end = OpenSegmentEnd(index);
  if (!live.partial_window_end.has_value() ||
      partial_end < *live.partial_window_end) {
    live.partial_window_end = partial_end;
  }
}

void DropPartialEndWithinTheWindow(LiveInfo& live) {
  if (live.partial_window_end.has_value() &&
      (!live.window_end.is_finite() ||
       *live.partial_window_end <= live.window_end)) {
    live.partial_window_end.reset();
  }
}

bool IntersectLiveWindows(LiveInfo& live, const Presentation& presentation,
                          const std::vector<PlaylistJobSnapshot>& jobs) {
  bool found_index = false;
  live.partial_window_end.reset();
  for (const PlaylistJobSnapshot& job : jobs) {
    for (const HlsMediaPlaylistTarget& target : job.targets) {
      const std::shared_ptr<const Track> track =
          FindTrack(presentation, target.track);
      if (track == nullptr || track->segments.Index() == nullptr ||
          track->segments.Index()->empty()) {
        continue;
      }
      const SegmentIndex* index = track->segments.Index();
      if (!index->Start().is_finite() || !index->End().is_finite()) {
        continue;
      }
      if (!live.window_start.is_finite() ||
          index->Start() > live.window_start) {
        live.window_start = index->Start();
      }
      if (!live.window_end.is_finite() || index->End() < live.window_end) {
        live.window_end = index->End();
      }
      NarrowPartialEnd(live, *index);
      found_index = true;
    }
  }
  DropPartialEndWithinTheWindow(live);
  return found_index;
}

absl::StatusOr<bool> UpdateLiveWindow(
    LiveInfo& live, const Presentation& presentation,
    const std::vector<PlaylistJobSnapshot>& jobs,
    const std::optional<LiveInfo>& previous_live, bool conflict_open) {
  if (!IntersectLiveWindows(live, presentation, jobs) ||
      live.window_end > live.window_start) {
    return false;
  }
  if (!previous_live.has_value() || !UsableWindow(*previous_live) ||
      (conflict_open && AllRefreshedSinceConflict(jobs))) {
    return InvalidManifest(
        "selected HLS media playlists have no common live window");
  }
  live.window_start = previous_live->window_start;
  live.window_end = previous_live->window_end;
  live.partial_window_end = previous_live->partial_window_end;
  return true;
}

void CloseLastPeriod(Presentation& presentation, penumbra::MediaTime end) {
  if (presentation.periods.empty() || presentation.periods.back() == nullptr) {
    return;
  }
  const Period& last = *presentation.periods.back();
  if (!last.duration.is_unknown() || !last.start.is_finite() ||
      end <= last.start) {
    return;
  }
  Period closed = last;
  closed.duration = end - last.start;
  presentation.periods.back() = Freeze(std::move(closed));
}

absl::StatusOr<RefreshedPresentation> BuildRefreshedPresentation(
    const std::shared_ptr<const Presentation>& previous,
    const std::vector<PlaylistJobSnapshot>& jobs,
    const std::vector<HlsMediaPlaylistTarget>& current_targets,
    const Presentation& media_playlist,
    const std::shared_ptr<const SegmentIndex>& index,
    const std::string& final_url, bool conflict_open) {
  Presentation next = *previous;
  bool window_pending = false;
  for (const HlsMediaPlaylistTarget& target : current_targets) {
    absl::Status status = ReplacePlaylistTrack(next, target, index, final_url);
    if (!status.ok()) {
      return status;
    }
  }
  UpdateHlsExtension(next, media_playlist, final_url);
  if (AllStatic(jobs)) {
    next.type = PresentationType::kStatic;
    next.live.reset();
    const penumbra::MediaTime end = PresentationEnd(next, jobs);
    if (end.is_finite()) {
      next.duration =
          penumbra::TimeDelta::FromMicroseconds(end.InMicroseconds());
      CloseLastPeriod(next, end);
    }
  } else if (std::ranges::any_of(jobs, [](const PlaylistJobSnapshot& job) {
               return job.type == PresentationType::kDynamic;
             })) {
    next.type = PresentationType::kDynamic;
    std::optional<LiveInfo> live = LatestLiveInfo(jobs);
    if (live.has_value()) {
      auto pending =
          UpdateLiveWindow(*live, next, jobs, previous->live, conflict_open);
      if (!pending.ok()) {
        return pending.status();
      }
      window_pending = *pending;
      next.live = live;
    }
  }
  auto refreshed = RefreshPresentation(previous, std::move(next));
  if (!refreshed.ok()) {
    return refreshed.status();
  }
  return RefreshedPresentation{.presentation = *std::move(refreshed),
                               .window_pending = window_pending};
}

class HlsMediaPlaylistRefresherHandle final : public HlsMediaPlaylistRefresher {
 public:
  explicit HlsMediaPlaylistRefresherHandle(
      HlsMediaPlaylistRefresherConfig config);
  ~HlsMediaPlaylistRefresherHandle() override;
  HlsMediaPlaylistRefresherHandle(const HlsMediaPlaylistRefresherHandle&) =
      delete;
  HlsMediaPlaylistRefresherHandle& operator=(
      const HlsMediaPlaylistRefresherHandle&) = delete;
  void Start() override;
  void UpdateSelection(std::shared_ptr<const Presentation> presentation,
                       std::vector<HlsMediaPlaylistTarget> targets) override;
  void DeferRetry(const std::string& playlist_uri,
                  absl::Duration delay) override;
  [[nodiscard]] std::optional<std::string> TakeRenditionReportRequest(
      const std::string& playlist_uri) override;
  void Stop() override;

 private:
  class Impl;
  std::shared_ptr<Impl> impl_;
};

class HlsMediaPlaylistRefresherHandle::Impl final
    : public std::enable_shared_from_this<
          HlsMediaPlaylistRefresherHandle::Impl> {
 public:
  class Receiver final : public penumbra::HttpTransportCallbacks {
   public:
    Receiver(std::weak_ptr<Impl> owner, std::uint64_t generation,
             std::string requested_url, std::size_t max_bytes, bool strict,
             std::shared_ptr<const Presentation> previous,
             std::vector<PlaylistJobSnapshot> jobs,
             std::vector<HlsMediaPlaylistTarget> targets, bool conflict_open,
             std::string wire_url, std::string injected_cmcd,
             HlsDeliveryState delivery, const base::TickClock* clock,
             std::shared_ptr<std::atomic_bool> active)
        : owner_(std::move(owner)),
          generation_(generation),
          requested_url_(std::move(requested_url)),
          wire_url_(std::move(wire_url)),
          injected_cmcd_(std::move(injected_cmcd)),
          max_bytes_(max_bytes),
          strict_(strict),
          previous_(std::move(previous)),
          jobs_(std::move(jobs)),
          targets_(std::move(targets)),
          conflict_open_(conflict_open),
          delivery_(std::move(delivery)),
          clock_(clock),
          active_(std::move(active)) {}

    absl::Status OnResponse(penumbra::HttpResponseHead head) override {
      if (!active_->load()) {
        return absl::OkStatus();
      }
      if (head.status < 200 || head.status >= 300) {
        rejected_ = true;
        PostFailure(HttpStatusError(head.status), head.status,
                    std::move(head.headers));
        return absl::OkStatus();
      }
      response_url_ = std::move(head.final_url);
      protocol_ = head.protocol;
      return absl::OkStatus();
    }

    absl::Status OnChunk(penumbra::HttpChunk chunk) override {
      if (rejected_ || !active_->load()) {
        return absl::OkStatus();
      }
      if (chunk.data.size() > max_bytes_ - std::min(max_bytes_, body_.size())) {
        rejected_ = true;
        PostFailure(InvalidManifest(
            "refreshed HLS media playlist exceeds configured byte limit"));
        return absl::OkStatus();
      }
      body_.insert(body_.end(), chunk.data.span().begin(),
                   chunk.data.span().end());
      return absl::OkStatus();
    }

    absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
      if (rejected_ || !active_->load()) {
        return absl::OkStatus();
      }
      std::string final_url = std::move(response_url_);
      if (final_url.empty()) {
        final_url = metrics.final_url.empty() ? requested_url_
                                              : std::move(metrics.final_url);
      }
      if (!injected_cmcd_.empty() && final_url == wire_url_) {
        final_url = requested_url_;
      } else if (!injected_cmcd_.empty()) {
        auto logical = source::RemoveInjectedCmcdQuery(std::move(final_url),
                                                       injected_cmcd_);
        if (!logical.ok()) {
          PostFailure(logical.status());
          return absl::OkStatus();
        }
        final_url = *std::move(logical);
      }
      final_url = StripHlsDeliveryDirectives(final_url);
      std::string text;
      bool progressed = false;
      if (!Deliver(text, progressed)) {
        return absl::OkStatus();
      }
      HlsParserOptions options;
      options.base_uri = final_url;
      options.strict = strict_;
      if (previous_->hls.has_value()) {
        options.imported_variables = previous_->hls->variables;
      }
      auto playlist = ParseHlsMediaPlaylistWithPresentation(text, options);
      if (!playlist.ok()) {
        PostFailure(playlist.status());
        return absl::OkStatus();
      }
      Presentation media_playlist = std::move(playlist->presentation);
      if (jobs_.empty()) {
        PostFailure(absl::FailedPreconditionError(
            "HLS playlist refresh has no selected tracks"));
        return absl::OkStatus();
      }
      jobs_.back().type = media_playlist.type;
      jobs_.back().live = media_playlist.live;
      const auto identity = FirstTrackId(targets_);
      if (!identity.has_value()) {
        PostFailure(absl::FailedPreconditionError(
            "HLS playlist refresh has no track identity"));
        return absl::OkStatus();
      }
      auto index = PlaylistIndex(playlist->index);
      if (!index.ok()) {
        PostFailure(index.status());
        return absl::OkStatus();
      }
      std::vector<TrackId> references;
      for (std::size_t job = 0; job + 1 < jobs_.size(); ++job) {
        for (const HlsMediaPlaylistTarget& other : jobs_[job].targets) {
          references.push_back(other.track);
        }
      }
      auto aligned =
          AlignPlaylistIndex(*previous_, *identity, references, *index);
      if (!aligned.ok()) {
        PostFailure(aligned.status());
        return absl::OkStatus();
      }
      PlacePlaylist(media_playlist, aligned->second, protocol_);
      jobs_.back().live = media_playlist.live;
      const std::shared_ptr<const Track> before =
          FindTrack(*previous_, *identity);
      const SegmentIndex* before_index =
          before == nullptr ? nullptr : before->segments.Index();
      const bool changed =
          before_index == nullptr || !before_index->Equals(*aligned->first);
      auto refreshed =
          BuildRefreshedPresentation(previous_, jobs_, targets_, media_playlist,
                                     aligned->first, final_url, conflict_open_);
      if (!refreshed.ok()) {
        PostFailure(refreshed.status());
        return absl::OkStatus();
      }
      PostResult(ParsedPlaylistUpdate{
          .presentation = std::move(refreshed->presentation),
          .type = media_playlist.type,
          .live = media_playlist.live,
          .changed = changed,
          .window_pending = refreshed->window_pending,
          .progressed = progressed,
          .final_url = std::move(final_url),
          .rendition_reports = media_playlist.hls.has_value()
                                   ? media_playlist.hls->rendition_reports
                                   : std::vector<HlsRenditionReport>(),
          .delivery = std::move(delivery_)});
      return absl::OkStatus();
    }

    absl::Status OnError(absl::Status error) override {
      if (!rejected_ && active_->load()) {
        rejected_ = true;
        PostFailure(std::move(error));
      }
      return absl::OkStatus();
    }

   private:
    bool Deliver(std::string& text, bool& progressed) {
      auto delivered = delivery_.OnPlaylist(
          std::string(body_.begin(), body_.end()), clock_->NowTicks());
      if (!delivered.ok()) {
        PostFailure(delivered.status());
        return false;
      }
      if (delivered->kind == HlsPlaylistKind::kReloadInFull) {
        PostReloadInFull(std::move(delivery_));
        return false;
      }
      if (delivered->text.size() > max_bytes_ &&
          delivered->kind == HlsPlaylistKind::kDeltaMerged) {
        delivery_.ForceFullReload();
        PostReloadInFull(std::move(delivery_));
        return false;
      }
      if (delivered->text.size() > max_bytes_) {
        PostFailure(InvalidManifest(
            "refreshed HLS media playlist exceeds configured byte limit"));
        return false;
      }
      text = std::move(delivered->text);
      progressed = delivered->progressed;
      return true;
    }

    void PostFailure(absl::Status error, int http_status = 0,
                     std::vector<penumbra::HttpHeader> headers = {}) {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->PostCallback([owner, generation, error = std::move(error),
                             http_status,
                             headers = std::move(headers)]() mutable {
          owner->RequestFailed(generation, std::move(error), http_status,
                               std::move(headers));
        });
      }
    }

    void PostReloadInFull(HlsDeliveryState delivery) {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->PostCallback(
            [owner, generation, delivery = std::move(delivery)]() mutable {
              owner->ReloadInFull(generation, std::move(delivery));
            });
      }
    }

    void PostResult(ParsedPlaylistUpdate result) {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->PostCallback(
            [owner, generation, result = std::move(result)]() mutable {
              owner->RequestCompleted(generation, std::move(result));
            });
      }
    }

    std::weak_ptr<Impl> owner_;
    std::uint64_t generation_ = 0;
    std::string requested_url_;
    std::string response_url_;
    penumbra::HttpProtocol protocol_ = penumbra::HttpProtocol::kUnknown;
    std::string wire_url_;
    std::string injected_cmcd_;
    std::size_t max_bytes_ = 0;
    bool strict_ = false;
    bool rejected_ = false;
    std::vector<std::uint8_t> body_;
    std::shared_ptr<const Presentation> previous_;
    std::vector<PlaylistJobSnapshot> jobs_;
    std::vector<HlsMediaPlaylistTarget> targets_;
    bool conflict_open_ = false;
    HlsDeliveryState delivery_;
    const base::TickClock* clock_ = nullptr;
    std::shared_ptr<std::atomic_bool> active_;
  };

  struct Job {
    std::string uri;
    std::vector<HlsMediaPlaylistTarget> targets;
    HlsPlaylistReloadPolicy policy;
    HlsDeliveryState delivery;
    base::TimeTicks due;
    std::optional<LiveInfo> live;
    std::optional<PresentationType> type;
    bool ended = false;
    std::uint64_t response_serial = 0;
  };

  explicit Impl(HlsMediaPlaylistRefresherConfig config)
      : config_(std::move(config)),
        presentation_(config_.presentation),
        clock_(config_.clock == nullptr ? &base::GetDefaultTickClock()
                                        : config_.clock) {
    SetJobs(config_.targets);
  }

  ~Impl() {
    if (request_active_ != nullptr) {
      request_active_->store(false);
    }
    if (handle_ != nullptr) {
      handle_->Cancel();
    }
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void Start() {
    if (stopped_ || started_) {
      return;
    }
    started_ = true;
    for (Job& job : jobs_) {
      job.due = clock_->NowTicks();
    }
    Schedule();
  }

  void UpdateSelection(std::shared_ptr<const Presentation> presentation,
                       std::vector<HlsMediaPlaylistTarget> targets) {
    if (stopped_ || presentation == nullptr) {
      return;
    }
    const bool changed =
        targets != config_.targets || presentation != presentation_;
    config_.targets = std::move(targets);
    presentation_ = std::move(presentation);
    if (!changed) {
      return;
    }
    ++generation_;
    if (request_active_ != nullptr) {
      request_active_->store(false);
      request_active_.reset();
    }
    if (handle_ != nullptr) {
      handle_->Cancel();
      handle_.reset();
    }
    active_job_.reset();
    SetJobs(config_.targets);
    if (started_) {
      for (Job& job : jobs_) {
        if (!job.type.has_value()) {
          job.due = clock_->NowTicks();
        }
      }
      Schedule();
    }
  }

  void Stop() {
    stopped_ = true;
    ++generation_;
    if (request_active_ != nullptr) {
      request_active_->store(false);
      request_active_.reset();
    }
    if (handle_ != nullptr) {
      handle_->Cancel();
      handle_.reset();
    }
    active_job_.reset();
  }

  void DeferRetry(const std::string& uri, absl::Duration delay) {
    for (Job& job : jobs_) {
      if (job.uri == uri) {
        job.due = clock_->NowTicks() + std::max(delay, absl::ZeroDuration());
      }
    }
  }

  bool Post(std::function<void()> task) const {
    if (config_.runner->RunsTasksInCurrentSequence()) {
      task();
      return true;
    }
    return config_.runner->PostTask(std::move(task));
  }

  bool PostCallback(std::function<void()> task) const {
    return config_.runner->PostTask(std::move(task));
  }

  std::optional<std::string> TakeRenditionReportRequest(
      const std::string& playlist_uri) {
    if (!config_.blocking_reload) {
      return std::nullopt;
    }
    HlsDeliveryState delivery;
    SeedFromRenditionReport(playlist_uri, delivery);
    auto request = delivery.NextRequest(playlist_uri, clock_->NowTicks());
    if (!request.blocking) {
      return std::nullopt;
    }
    return std::move(request.uri);
  }

 private:
  void SetJobs(const std::vector<HlsMediaPlaylistTarget>& targets) {
    std::vector<Job> next;
    for (const HlsMediaPlaylistTarget& target : targets) {
      if (target.uri.empty()) {
        continue;
      }
      auto found = std::ranges::find_if(
          next, [&target](const Job& job) { return job.uri == target.uri; });
      if (found == next.end()) {
        Job job;
        job.uri = target.uri;
        job.delivery =
            HlsDeliveryState({.blocking_reload = config_.blocking_reload,
                              .delta_updates = config_.delta_updates,
                              .blocking_reload_timeout_factor =
                                  config_.blocking_reload_timeout_factor});
        SeedFromRenditionReport(job.uri, job.delivery);
        const auto old =
            std::ranges::find_if(jobs_, [&target](const Job& candidate) {
              return candidate.uri == target.uri &&
                     SharesTrack(candidate.targets, {target});
            });
        if (old != jobs_.end()) {
          job.policy = old->policy;
          job.delivery = old->delivery;
          job.due = old->due;
          job.live = old->live;
          job.type = old->type;
          job.ended = old->ended;
          job.response_serial = old->response_serial;
        }
        next.push_back(std::move(job));
        found = std::prev(next.end());
      }
      const auto old_target =
          std::ranges::find_if(jobs_, [&target](const Job& job) {
            return job.uri == target.uri && SharesTrack(job.targets, {target});
          });
      if (old_target == jobs_.end()) {
        found->ended = false;
        found->type.reset();
        found->live.reset();
      }
      if (std::ranges::find(found->targets, target) == found->targets.end()) {
        found->targets.push_back(target);
      }
    }
    jobs_ = std::move(next);
    ++jobs_epoch_;
  }

  void Schedule() {
    if (stopped_ || !started_ || dispatching_failure_ ||
        active_job_.has_value() || jobs_.empty()) {
      return;
    }
    std::optional<std::size_t> next;
    for (std::size_t index = 0; index < jobs_.size(); ++index) {
      if (jobs_[index].ended) {
        continue;
      }
      if (!next.has_value() || jobs_[index].due < jobs_[*next].due) {
        next = index;
      }
    }
    if (!next.has_value()) {
      return;
    }
    const base::TimeTicks now = clock_->NowTicks();
    if (jobs_[*next].due > now) {
      const std::uint64_t schedule_generation = generation_;
      const absl::Duration delay = jobs_[*next].due - now;
      const std::weak_ptr<Impl> weak = weak_from_this();
      config_.runner->PostDelayedTask(
          [weak, schedule_generation] {
            if (const std::shared_ptr<Impl> owner = weak.lock();
                owner != nullptr && owner->generation_ == schedule_generation) {
              owner->Schedule();
            }
          },
          delay);
      return;
    }
    StartRequest(*next);
  }

  absl::Status AddCmcd(penumbra::HttpRequest& request,
                       std::string& injected_cmcd) const {
    if (!config_.cmcd.has_value()) {
      return absl::OkStatus();
    }
    source::CmcdData data;
    data.object_type = source::CmcdObjectType::kManifest;
    data.streaming_format = source::CmcdStreamingFormat::kHls;
    data.session_id = config_.cmcd->session_id;
    if (!config_.cmcd->content_id.empty()) {
      data.content_id = config_.cmcd->content_id;
    }
    data.stream_type = source::CmcdStreamType::kLive;
    if (config_.cmcd->query) {
      auto query = source::SerializeCmcdQuery(data);
      if (!query.ok()) {
        return query.status();
      }
      if (absl::Status status = source::AddCmcdQuery(request.url, *query);
          !status.ok()) {
        return status;
      }
      injected_cmcd = *std::move(query);
      return absl::OkStatus();
    }
    auto headers = source::SerializeCmcdHeaders(data);
    if (!headers.ok()) {
      return headers.status();
    }
    for (auto& [name, value] : *headers) {
      request.headers.push_back(
          {.name = std::move(name), .value = std::move(value)});
    }
    return absl::OkStatus();
  }

  void RememberRenditionReports(const std::vector<HlsRenditionReport>& reports,
                                bool blocking) {
    if (!config_.use_rendition_reports) {
      return;
    }
    const base::TimeTicks now = clock_->NowTicks();
    for (auto it = reports_.begin(); it != reports_.end();) {
      it = now - it->second.received_at > kRenditionReportMaxAge
               ? reports_.erase(it)
               : std::next(it);
    }
    for (const HlsRenditionReport& report : reports) {
      const std::string key = CanonicalUri(report.uri);
      if (!blocking || !report.last_msn.has_value()) {
        reports_.erase(key);
        continue;
      }
      reports_[key] = {.last_msn = *report.last_msn,
                       .last_part = report.last_part,
                       .received_at = now};
    }
  }

  void SeedFromRenditionReport(const std::string& uri,
                               HlsDeliveryState& delivery) {
    const auto found = reports_.find(CanonicalUri(uri));
    if (found == reports_.end()) {
      return;
    }
    if (clock_->NowTicks() - found->second.received_at <=
        kRenditionReportMaxAge) {
      delivery.SeedFromRenditionReport(found->second.last_msn,
                                       found->second.last_part);
    }
    reports_.erase(found);
  }

  void StartRequest(std::size_t index) {
    if (stopped_ || index >= jobs_.size()) {
      return;
    }
    active_job_ = index;
    const std::uint64_t request_generation = ++generation_;
    request_active_ = std::make_shared<std::atomic_bool>(true);
    penumbra::HttpRequest request;
    request.method = penumbra::HttpMethod::kGet;
    const base::TimeTicks now = clock_->NowTicks();
    const std::optional<base::TimeTicks> other_due = EarliestOtherDue(index);
    const HlsReloadRequest reload = jobs_[index].delivery.NextRequest(
        jobs_[index].uri, now, !other_due.has_value() || *other_due > now);
    request.url = reload.uri;
    request.request_class = penumbra::RequestClass::kManifest;
    request.priority = penumbra::RequestPriority::kHigh;
    request.connect_timeout = config_.connect_timeout;
    request.include_credentials = config_.include_credentials;
    const std::string logical_url = request.url;
    std::string injected_cmcd;
    if (absl::Status cmcd_status = AddCmcd(request, injected_cmcd);
        !cmcd_status.ok()) {
      RequestFailed(request_generation, std::move(cmcd_status), 0, {});
      return;
    }
    std::vector<PlaylistJobSnapshot> snapshots;
    snapshots.reserve(jobs_.size());
    for (std::size_t job_index = 0; job_index < jobs_.size(); ++job_index) {
      if (job_index == index) {
        continue;
      }
      snapshots.push_back(
          {.targets = jobs_[job_index].targets,
           .type = jobs_[job_index].type,
           .live = jobs_[job_index].live,
           .refreshed_since_conflict =
               conflict_open_ &&
               jobs_[job_index].response_serial >= conflict_serial_});
    }
    snapshots.push_back({.targets = jobs_[index].targets,
                         .type = jobs_[index].type,
                         .live = jobs_[index].live,
                         .refreshed_since_conflict = true});
    auto receiver = std::make_shared<Receiver>(
        weak_from_this(), request_generation, logical_url,
        config_.max_playlist_bytes, config_.strict, presentation_,
        std::move(snapshots), jobs_[index].targets, conflict_open_, request.url,
        std::move(injected_cmcd), jobs_[index].delivery, clock_,
        request_active_);
    auto started = config_.transport->Start(std::move(request), receiver);
    if (!started.ok()) {
      RequestFailed(request_generation, started.status(), 0, {});
      return;
    }
    handle_ = std::move(*started);
    if (reload.blocking && other_due.has_value() &&
        (!reload.timeout.has_value() || *other_due - now < *reload.timeout)) {
      const std::weak_ptr<Impl> weak = weak_from_this();
      config_.runner->PostDelayedTask(
          [weak, request_generation] {
            if (const std::shared_ptr<Impl> owner = weak.lock()) {
              owner->YieldBlockingRequest(request_generation);
            }
          },
          *other_due - now);
    } else if (reload.timeout.has_value()) {
      const std::weak_ptr<Impl> weak = weak_from_this();
      config_.runner->PostDelayedTask(
          [weak, request_generation] {
            if (const std::shared_ptr<Impl> owner = weak.lock()) {
              owner->BlockingTimedOut(request_generation);
            }
          },
          *reload.timeout);
    }
  }

  [[nodiscard]] std::optional<base::TimeTicks> EarliestOtherDue(
      std::size_t index) const {
    std::optional<base::TimeTicks> earliest;
    for (std::size_t other = 0; other < jobs_.size(); ++other) {
      if (other == index || jobs_[other].ended) {
        continue;
      }
      if (!earliest.has_value() || jobs_[other].due < *earliest) {
        earliest = jobs_[other].due;
      }
    }
    return earliest;
  }

  void YieldBlockingRequest(std::uint64_t request_generation) {
    if (stopped_ || request_generation != generation_ ||
        !active_job_.has_value()) {
      return;
    }
    const std::size_t index = *active_job_;
    ReleaseRequest();
    jobs_[index].due = clock_->NowTicks();
    Schedule();
  }

  void BlockingTimedOut(std::uint64_t request_generation) {
    if (stopped_ || request_generation != generation_ ||
        !active_job_.has_value()) {
      return;
    }
    const std::size_t index = *active_job_;
    ReleaseRequest();
    static_cast<void>(jobs_[index].delivery.OnBlockingTimeout());
    jobs_[index].due = clock_->NowTicks();
    Schedule();
  }

  void ReloadInFull(std::uint64_t request_generation,
                    HlsDeliveryState delivery) {
    if (stopped_ || request_generation != generation_ ||
        !active_job_.has_value()) {
      return;
    }
    const std::size_t index = *active_job_;
    ReleaseRequest();
    jobs_[index].delivery = std::move(delivery);
    jobs_[index].due = clock_->NowTicks();
    Schedule();
  }

  void ReleaseRequest() {
    if (handle_ != nullptr) {
      handle_->Cancel();
    }
    handle_.reset();
    if (request_active_ != nullptr) {
      request_active_->store(false);
      request_active_.reset();
    }
    active_job_.reset();
  }

  void RequestFailed(std::uint64_t request_generation, absl::Status status,
                     int http_status,
                     std::vector<penumbra::HttpHeader> headers) {
    if (stopped_ || request_generation != generation_ ||
        !active_job_.has_value()) {
      return;
    }
    const std::size_t index = *active_job_;
    handle_.reset();
    if (request_active_ != nullptr) {
      request_active_->store(false);
      request_active_.reset();
    }
    active_job_.reset();
    HlsReloadFailure plan;
    if (http_status > 0) {
      plan = jobs_[index].delivery.OnHttpFailure(http_status);
    } else if (!IsInvalidManifestStatus(status)) {
      jobs_[index].delivery.OnTransportFailure();
    }
    if (plan.action == HlsReloadFailureAction::kResync) {
      jobs_[index].due = clock_->NowTicks();
      Schedule();
      return;
    }
    const bool fatal = IsInvalidManifestStatus(status);
    const Job& job = jobs_[index];
    const base::TimeTicks planned_due =
        clock_->NowTicks() + (plan.action == HlsReloadFailureAction::kNone
                                  ? absl::Seconds(1)
                                  : plan.delay);
    jobs_[index].due = planned_due;
    const std::uint64_t jobs_epoch = jobs_epoch_;
    const std::string failed_uri = job.uri;
    dispatching_failure_ = true;
    config_.on_update(
        HlsMediaPlaylistRefreshUpdate{.presentation = presentation_,
                                      .targets = job.targets,
                                      .stale_targets = {},
                                      .initial = !initial_update_delivered_,
                                      .status = std::move(status),
                                      .http_status = http_status,
                                      .playlist_uri = job.uri,
                                      .response_headers = std::move(headers)});
    dispatching_failure_ = false;
    if (plan.action == HlsReloadFailureAction::kRetryWithBackoff &&
        jobs_epoch == jobs_epoch_) {
      for (Job& retried : jobs_) {
        if (retried.uri == failed_uri && retried.due < planned_due) {
          retried.due = planned_due;
        }
      }
    }
    if (fatal) {
      Stop();
    } else {
      Schedule();
    }
  }

  void RequestCompleted(std::uint64_t request_generation,
                        ParsedPlaylistUpdate parsed) {
    if (stopped_ || request_generation != generation_ ||
        !active_job_.has_value()) {
      return;
    }
    const std::size_t index = *active_job_;
    handle_.reset();
    if (request_active_ != nullptr) {
      request_active_->store(false);
      request_active_.reset();
    }
    const std::vector<HlsMediaPlaylistTarget> job_targets =
        jobs_[index].targets;
    const std::optional<TrackId> identity = FirstTrackId(job_targets);
    if (!identity.has_value()) {
      jobs_[index].ended = true;
      active_job_.reset();
      Schedule();
      return;
    }
    jobs_[index].response_serial = ++response_serial_;
    if (!parsed.window_pending) {
      conflict_open_ = false;
    } else if (!conflict_open_) {
      conflict_open_ = true;
      conflict_serial_ = jobs_[index].response_serial;
    }
    jobs_[index].type = parsed.type;
    jobs_[index].live = parsed.live;
    active_job_.reset();
    presentation_ = std::move(parsed.presentation);
    jobs_[index].uri = std::move(parsed.final_url);
    jobs_[index].delivery = std::move(parsed.delivery);
    RememberRenditionReports(parsed.rendition_reports,
                             jobs_[index].delivery.BlockingAdvertised());
    if (jobs_[index].type == PresentationType::kStatic) {
      jobs_[index].ended = true;
    }
    HlsReloadDecision decision;
    if (!jobs_[index].ended &&
        presentation_->type == PresentationType::kDynamic) {
      decision = jobs_[index].policy.OnResponse(
          *presentation_, *identity, parsed.changed, clock_->NowTicks(),
          config_.stale_playlist_failover);
    }
    if (jobs_[index].ended ||
        (parsed.progressed && jobs_[index].delivery.BlockingAdvertised())) {
      jobs_[index].due = clock_->NowTicks();
    } else if (!decision.reload) {
      jobs_[index].due = clock_->NowTicks() + absl::Seconds(1);
    } else {
      jobs_[index].due = clock_->NowTicks() + decision.delay;
    }
    std::vector<HlsMediaPlaylistTarget> stale_targets;
    if (decision.failover) {
      stale_targets = jobs_[index].targets;
    }
    const bool initial = !initial_update_delivered_;
    initial_update_delivered_ = true;
    const std::uint64_t completed_generation = generation_;
    config_.on_update(
        HlsMediaPlaylistRefreshUpdate{.presentation = presentation_,
                                      .targets = job_targets,
                                      .stale_targets = std::move(stale_targets),
                                      .initial = initial,
                                      .status = absl::OkStatus(),
                                      .http_status = 0,
                                      .playlist_uri = jobs_[index].uri,
                                      .response_headers = {}});
    if (generation_ == completed_generation) {
      Schedule();
    }
  }

  HlsMediaPlaylistRefresherConfig config_;
  std::shared_ptr<const Presentation> presentation_;
  struct RememberedReport {
    std::int64_t last_msn = 0;
    std::optional<std::int64_t> last_part;
    base::TimeTicks received_at;
  };

  std::vector<Job> jobs_;
  std::map<std::string, RememberedReport, std::less<>> reports_;
  const base::TickClock* clock_;
  std::unique_ptr<penumbra::HttpRequestHandle> handle_;
  std::shared_ptr<std::atomic_bool> request_active_;
  std::optional<std::size_t> active_job_;
  std::uint64_t generation_ = 0;
  std::uint64_t jobs_epoch_ = 0;
  std::uint64_t response_serial_ = 0;
  std::uint64_t conflict_serial_ = 0;
  bool conflict_open_ = false;
  bool started_ = false;
  bool stopped_ = false;
  bool initial_update_delivered_ = false;
  bool dispatching_failure_ = false;
};

HlsMediaPlaylistRefresherHandle::HlsMediaPlaylistRefresherHandle(
    HlsMediaPlaylistRefresherConfig config)
    : impl_(std::make_shared<Impl>(std::move(config))) {}

HlsMediaPlaylistRefresherHandle::~HlsMediaPlaylistRefresherHandle() { Stop(); }

void HlsMediaPlaylistRefresherHandle::Start() {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = impl_;
    impl->Post([impl] { impl->Start(); });
  }
}

void HlsMediaPlaylistRefresherHandle::UpdateSelection(
    std::shared_ptr<const Presentation> presentation,
    std::vector<HlsMediaPlaylistTarget> targets) {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = impl_;
    impl->Post([impl, presentation = std::move(presentation),
                targets = std::move(targets)]() mutable {
      impl->UpdateSelection(std::move(presentation), std::move(targets));
    });
  }
}

void HlsMediaPlaylistRefresherHandle::DeferRetry(
    const std::string& playlist_uri, absl::Duration delay) {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = impl_;
    impl->Post(
        [impl, playlist_uri, delay] { impl->DeferRetry(playlist_uri, delay); });
  }
}

void HlsMediaPlaylistRefresherHandle::Stop() {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = std::move(impl_);
    impl->Post([impl] { impl->Stop(); });
  }
}

std::optional<std::string>
HlsMediaPlaylistRefresherHandle::TakeRenditionReportRequest(
    const std::string& playlist_uri) {
  return impl_ != nullptr ? impl_->TakeRenditionReportRequest(playlist_uri)
                          : std::nullopt;
}

}

absl::StatusOr<std::unique_ptr<HlsMediaPlaylistRefresher>>
HlsMediaPlaylistRefresher::Create(HlsMediaPlaylistRefresherConfig config) {
  if (config.presentation == nullptr ||
      config.presentation->protocol != Protocol::kHls ||
      config.transport == nullptr || config.runner == nullptr ||
      config.on_update == nullptr || config.max_playlist_bytes == 0 ||
      config.connect_timeout <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError(
        "invalid HLS media playlist refresher configuration");
  }
  return std::make_unique<HlsMediaPlaylistRefresherHandle>(std::move(config));
}

}
