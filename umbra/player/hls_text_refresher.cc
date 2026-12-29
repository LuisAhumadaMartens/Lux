#include "umbra/player/hls_text_refresher.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player::internal {
namespace {

constexpr std::size_t kMaxWindowSegments = 4096;
constexpr absl::Duration kPlacementRetry = absl::Milliseconds(250);
constexpr absl::Duration kMinimumReload = absl::Milliseconds(500);
constexpr int kMaxBackoffSeconds = 30;
constexpr int kMaxBackoffShift = 5;

double Seconds(std::int64_t microseconds) {
  return static_cast<double>(microseconds) / 1000000.0;
}

bool UsesContainerClock(const std::string& payload) {
  return SniffTextFormat(payload) == TextFormat::kWebVtt &&
         ParseWebVttTimestampMap(payload).has_value();
}

std::vector<manifest::Segment> CollectSegments(
    const manifest::Presentation& playlist) {
  std::vector<manifest::Segment> segments;
  for (const auto& period : playlist.periods) {
    for (const auto& switching_set : period->switching_sets) {
      for (const auto& track : switching_set->tracks) {
        const manifest::SegmentIndex* index = track->segments.Index();
        if (index == nullptr) {
          continue;
        }
        const std::size_t count = std::min(index->size(), kMaxWindowSegments);
        for (std::size_t position = index->size() - count;
             position < index->size(); ++position) {
          segments.push_back(index->At(position));
        }
      }
    }
  }
  return segments;
}

}

HlsTextRefresher::HlsTextRefresher(HlsTextRefresherConfig config)
    : config_(std::move(config)) {}

void HlsTextRefresher::Start(const std::optional<std::string>& directed_url) {
  Reload(directed_url);
}

void HlsTextRefresher::Stop() {
  stopped_ = true;
  if (dormant_) {
    dormant_ = false;
    TextTrackModeObserver::Set(*config_.track, {});
  }
}

void HlsTextRefresher::Reload(const std::optional<std::string>& directed_url) {
  if (stopped_) {
    return;
  }
  const bool directed = directed_url.has_value();
  config_.load(directed_url.value_or(config_.playlist_url),
               config_.max_payload_bytes,
               [weak = weak_from_this(),
                directed](const absl::StatusOr<std::string>& payload) {
                 if (const auto self = weak.lock()) {
                   self->OnPlaylist(directed, payload);
                 }
               });
}

void HlsTextRefresher::OnPlaylist(bool directed,
                                  const absl::StatusOr<std::string>& payload) {
  if (stopped_) {
    return;
  }
  const absl::StatusOr<manifest::Presentation> playlist =
      payload.ok() ? manifest::ParseHlsPlaylist(
                         *payload, {.base_uri = config_.playlist_url,
                                    .query_parameters = {},
                                    .imported_variables = {},
                                    .strict = false,
                                    .warning_sink = {}})
                   : absl::StatusOr<manifest::Presentation>(payload.status());
  if (playlist.ok() && ApplyPlaylist(*playlist)) {
    return;
  }
  if (directed) {
    Reload(std::nullopt);
    return;
  }
  OnReloadFailed();
}

void HlsTextRefresher::OnReloadFailed() {
  if (!dynamic_ && !config_.live()) {
    return;
  }
  failures_ = std::min(failures_ + 1, kMaxBackoffShift + 1);
  ScheduleReload(
      absl::Seconds(std::min(kMaxBackoffSeconds, 1 << (failures_ - 1))));
}

bool HlsTextRefresher::ApplyPlaylist(const manifest::Presentation& playlist) {
  std::vector<manifest::Segment> window = CollectSegments(playlist);
  if (window.empty() && (dynamic_ || config_.live())) {
    return false;
  }
  window_ = std::move(window);
  next_segment_ = 0;
  placement_pending_ = false;
  failures_ = 0;
  const bool ongoing = playlist.type == manifest::PresentationType::kDynamic;
  dynamic_ = dynamic_ || ongoing;
  const bool changed = SlideWindow();
  UpdateTargetDuration(playlist);
  RequestSegments();
  if (ongoing) {
    ScheduleReload(changed ? target_duration_
                           : std::max(kMinimumReload, target_duration_ / 2));
  }
  return true;
}

bool HlsTextRefresher::SlideWindow() {
  if (window_.empty()) {
    return false;
  }
  const std::int64_t first = window_.front().sequence_number;
  const std::int64_t last = window_.back().sequence_number;
  const bool changed = last_sequence_ != last;
  if (last_sequence_.has_value() && last < *last_sequence_) {
    ++sequence_epoch_;
    requested_.clear();
    waiting_.clear();
  }
  last_sequence_ = last;
  requested_.erase(requested_.begin(), requested_.lower_bound(first));
  waiting_.erase(waiting_.begin(), waiting_.lower_bound(first));
  return changed;
}

void HlsTextRefresher::UpdateTargetDuration(
    const manifest::Presentation& playlist) {
  std::optional<std::int64_t> target;
  if (playlist.live.has_value() &&
      playlist.live->target_segment_duration.has_value()) {
    target = playlist.live->target_segment_duration->InMicroseconds();
  } else if (!window_.empty()) {
    target = window_.back().duration.InMicroseconds();
  }
  if (target.has_value()) {
    target_duration_ = std::max(kMinimumReload, absl::Microseconds(*target));
  }
}

void HlsTextRefresher::SetMediaLoading(bool enabled) {
  if (media_loading_ == enabled) {
    return;
  }
  media_loading_ = enabled;
  if (enabled) {
    RequestSegments();
  }
}

void HlsTextRefresher::RequestSegments() {
  if (stopped_ || !media_loading_ || segment_in_flight_) {
    return;
  }
  while (next_segment_ < window_.size()) {
    const manifest::Segment& segment = window_[next_segment_++];
    if (segment.gap || segment.uri.empty() ||
        requested_.contains(segment.sequence_number)) {
      continue;
    }
    if (dynamic_ && !config_.place(segment).start.has_value()) {
      placement_pending_ = true;
      ScheduleRetry();
      continue;
    }
    requested_.insert(segment.sequence_number);
    segment_in_flight_ = true;
    config_.load(
        segment.uri, config_.max_payload_bytes,
        [weak = weak_from_this(), segment, sequence_epoch = sequence_epoch_](
            absl::StatusOr<std::string> payload) {
          if (const auto self = weak.lock()) {
            self->OnSegment(segment, sequence_epoch, std::move(payload));
          }
        });
    return;
  }
}

void HlsTextRefresher::OnSegment(const manifest::Segment& segment,
                                 std::uint64_t sequence_epoch,
                                 absl::StatusOr<std::string> payload) {
  if (stopped_) {
    return;
  }
  if (sequence_epoch == sequence_epoch_ &&
      requested_.contains(segment.sequence_number)) {
    if (payload.ok()) {
      Fetched fetched{.segment = segment, .payload = *std::move(payload)};
      if (!Deliver(fetched)) {
        waiting_.insert_or_assign(segment.sequence_number, std::move(fetched));
        ScheduleRetry();
      }
    } else {
      requested_.erase(segment.sequence_number);
    }
  }
  config_.runner->PostTask([weak = weak_from_this()] {
    if (const auto self = weak.lock()) {
      self->segment_in_flight_ = false;
      self->RequestSegments();
    }
  });
}

bool HlsTextRefresher::Deliver(const Fetched& fetched) const {
  const pipeline::HlsTextPlacement placement = config_.place(fetched.segment);
  const std::optional<penumbra::MediaTime> start =
      dynamic_ ? placement.start
               : std::optional<penumbra::MediaTime>(fetched.segment.start);
  if (!start.has_value() || (!placement.container_offset.has_value() &&
                             UsesContainerClock(fetched.payload))) {
    return false;
  }
  config_.deliver(
      fetched.payload,
      {.start_seconds = Seconds(start->InMicroseconds()),
       .container_offset_seconds =
           placement.container_offset.has_value()
               ? Seconds(placement.container_offset->InMicroseconds())
               : 0.0});
  return true;
}

void HlsTextRefresher::DeliverWaiting() {
  for (auto entry = waiting_.begin(); entry != waiting_.end() && !stopped_;) {
    entry = Deliver(entry->second) ? waiting_.erase(entry) : std::next(entry);
  }
  if (!waiting_.empty()) {
    ScheduleRetry();
  }
}

void HlsTextRefresher::ScheduleReload(absl::Duration delay) {
  if (config_.track->mode() == TextTrackMode::kDisabled) {
    WaitForTrack();
    return;
  }
  config_.runner->PostDelayedTask(
      [weak = weak_from_this()] {
        const auto self = weak.lock();
        if (self == nullptr || self->stopped_) {
          return;
        }
        if (self->config_.track->mode() == TextTrackMode::kDisabled) {
          self->WaitForTrack();
          return;
        }
        self->Reload(std::nullopt);
      },
      delay);
}

void HlsTextRefresher::ScheduleRetry() {
  if (retry_armed_ || stopped_) {
    return;
  }
  retry_armed_ = true;
  config_.runner->PostDelayedTask(
      [weak = weak_from_this()] {
        const auto self = weak.lock();
        if (self == nullptr || self->stopped_) {
          return;
        }
        self->retry_armed_ = false;
        if (self->placement_pending_) {
          self->placement_pending_ = false;
          self->next_segment_ = 0;
          self->RequestSegments();
        }
        self->DeliverWaiting();
      },
      kPlacementRetry);
}

void HlsTextRefresher::WaitForTrack() {
  dormant_ = true;
  TextTrackModeObserver::Set(
      *config_.track, [weak = weak_from_this(), runner = config_.runner] {
        runner->PostTask([weak] {
          if (const auto self = weak.lock()) {
            self->Wake();
          }
        });
      });
}

void HlsTextRefresher::Wake() {
  if (stopped_ || !dormant_ ||
      config_.track->mode() == TextTrackMode::kDisabled) {
    return;
  }
  dormant_ = false;
  TextTrackModeObserver::Set(*config_.track, {});
  Reload(std::nullopt);
}

}
