#include "umbra/manifest/hls_low_latency.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::manifest {
namespace {

constexpr std::int64_t kMinimumPartHoldBackParts = 2;
constexpr std::int64_t kRegularDistanceTargetDurations = 2;

std::int64_t PositiveMicroseconds(
    const std::optional<penumbra::TimeDelta>& value) {
  if (!value.has_value() || !value->is_finite() ||
      value->InMicroseconds() <= 0) {
    return 0;
  }
  return value->InMicroseconds();
}

bool IndexHasProgramDateTime(const SegmentIndex& index) {
  for (std::size_t position = 0; position < index.size(); ++position) {
    if (index.At(position).program_date_time.has_value()) {
      return true;
    }
  }
  return false;
}

bool IndexUsesSampleAes(const SegmentIndex& index) {
  return std::ranges::any_of(index.KeyReferences(),
                             [](const KeyReference& reference) {
                               return reference.method == KeyMethod::kSampleAes;
                             });
}

using IndexPredicate = bool (*)(const SegmentIndex&);

bool AnyIndexInSet(const SwitchingSet* set, IndexPredicate matches) {
  if (set == nullptr) {
    return false;
  }
  return std::ranges::any_of(
      set->tracks, [matches](const std::shared_ptr<const Track>& track) {
        const SegmentIndex* index =
            track == nullptr ? nullptr : track->segments.Index();
        return index != nullptr && matches(*index);
      });
}

bool AnyIndex(const Presentation& presentation, IndexPredicate matches) {
  return std::ranges::any_of(
      presentation.periods,
      [matches](const std::shared_ptr<const Period>& period) {
        return period != nullptr &&
               std::ranges::any_of(
                   period->switching_sets,
                   [matches](const std::shared_ptr<const SwitchingSet>& set) {
                     return AnyIndexInSet(set.get(), matches);
                   });
      });
}

HlsLowLatencyDecision Regular(std::string reason) {
  return {.low_latency = false, .reason = std::move(reason)};
}

}

HlsLowLatencyDecision DecideHlsLowLatency(const Presentation& presentation,
                                          bool enabled) {
  if (presentation.protocol != Protocol::kHls ||
      presentation.type != PresentationType::kDynamic) {
    return Regular("");
  }
  const std::optional<HlsPresentationExtension>& hls = presentation.hls;
  const std::optional<LiveInfo>& live = presentation.live;
  if (!hls.has_value() || !live.has_value() ||
      !hls->part_target_duration.has_value()) {
    return Regular("");
  }
  if (!enabled) {
    return Regular("hls.ll.enabled is false");
  }
  if (AnyIndex(presentation, IndexUsesSampleAes)) {
    return Regular(
        "SAMPLE-AES segments are decrypted whole and cannot arrive as partial "
        "segments");
  }
  const std::int64_t hold_back_us = PositiveMicroseconds(live->part_hold_back);
  if (hold_back_us == 0) {
    return Regular("the playlist has no EXT-X-SERVER-CONTROL PART-HOLD-BACK");
  }
  const std::int64_t part_target_us =
      PositiveMicroseconds(hls->part_target_duration);
  if (hold_back_us < part_target_us * kMinimumPartHoldBackParts) {
    return Regular("PART-HOLD-BACK is shorter than two PART-TARGET durations");
  }
  const std::int64_t segment_us =
      PositiveMicroseconds(live->target_segment_duration);
  if (segment_us > 0 &&
      hold_back_us >= segment_us * kRegularDistanceTargetDurations) {
    return {.low_latency = true, .reason = ""};
  }
  if (!hls->can_block_reload) {
    return Regular(
        "the server profile needs CAN-BLOCK-RELOAD=YES to play within two "
        "target durations of the live edge");
  }
  if (hls->playlist_protocol == penumbra::HttpProtocol::kHttp1_0 ||
      hls->playlist_protocol == penumbra::HttpProtocol::kHttp1_1) {
    return Regular(
        "the server profile needs HTTP/2 or HTTP/3 to play within two target "
        "durations of the live edge");
  }
  if (!AnyIndex(presentation, IndexHasProgramDateTime)) {
    return Regular(
        "the server profile needs EXT-X-PROGRAM-DATE-TIME to play within two "
        "target durations of the live edge");
  }
  return {.low_latency = true, .reason = ""};
}

}
