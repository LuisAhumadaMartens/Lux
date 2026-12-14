#include "umbra/ads/timed_metadata_router.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;

MediaTime DueTime(const TimedMetadata& metadata) {
  return metadata.stream_time.is_finite() ? metadata.stream_time
                                          : MediaTime::NegativeInfinite();
}

bool SameEvent(const TimedMetadata& a, const TimedMetadata& b) {
  return a.kind == TimedMetadataKind::kEmsg &&
         b.kind == TimedMetadataKind::kEmsg && a.scheme == b.scheme &&
         a.value == b.value && a.id == b.id;
}

}

TimedMetadataRouter::TimedMetadataRouter(Sink sink) : sink_(std::move(sink)) {}

bool TimedMetadataRouter::AlreadyDispatched(
    const TimedMetadata& metadata) const {
  if (metadata.kind != TimedMetadataKind::kEmsg) {
    return false;
  }
  const EmsgKey key{metadata.scheme, metadata.value, metadata.id};
  return std::ranges::find(dispatched_emsg_, key) != dispatched_emsg_.end();
}

void TimedMetadataRouter::Remember(const TimedMetadata& metadata) {
  if (metadata.kind != TimedMetadataKind::kEmsg) {
    return;
  }
  dispatched_emsg_.emplace_back(metadata.scheme, metadata.value, metadata.id);
  if (dispatched_emsg_.size() > kMaxRememberedEmsg) {
    dispatched_emsg_.pop_front();
  }
}

void TimedMetadataRouter::Push(TimedMetadata metadata) {
  if (AlreadyDispatched(metadata)) {
    return;
  }
  const bool pending_duplicate =
      std::ranges::any_of(pending_, [&metadata](const TimedMetadata& entry) {
        return SameEvent(entry, metadata);
      });
  if (pending_duplicate) {
    return;
  }
  const MediaTime due = DueTime(metadata);
  auto at = std::ranges::upper_bound(pending_, due, {}, DueTime);
  pending_.insert(at, std::move(metadata));
  if (pending_.size() > kMaxPendingTimedMetadata) {
    pending_.pop_back();
    ++dropped_;
  }
}

void TimedMetadataRouter::Advance(MediaTime stream_time) {
  if (!stream_time.is_finite()) {
    return;
  }
  auto end = std::ranges::upper_bound(pending_, stream_time, {}, DueTime);
  const std::vector<TimedMetadata> due(
      std::make_move_iterator(pending_.begin()), std::make_move_iterator(end));
  pending_.erase(pending_.begin(), end);
  for (const TimedMetadata& metadata : due) {
    if (AlreadyDispatched(metadata)) {
      continue;
    }
    Remember(metadata);
    if (sink_) {
      sink_(metadata);
    }
  }
}

void TimedMetadataRouter::Seek(MediaTime stream_time) {
  dispatched_emsg_.clear();
  if (!stream_time.is_finite()) {
    pending_.clear();
    return;
  }
  auto keep = std::ranges::lower_bound(pending_, stream_time, {}, DueTime);
  pending_.erase(pending_.begin(), keep);
}

}
