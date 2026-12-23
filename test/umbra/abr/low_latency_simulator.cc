#include "low_latency_simulator.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>

#include "absl/time/time.h"
#include "simulator.h"
#include "umbra/abr/bandwidth_estimator.h"
#include "umbra/abr/policy.h"

namespace umbra::abr::simulation {
namespace {

constexpr std::int64_t kSegmentMs = 2000;
constexpr std::int64_t kDashChunkMs = 200;
constexpr std::int64_t kHlsPartMs = 500;
constexpr std::int64_t kHlsEmissionMs = 250;
constexpr std::uint64_t kReadBytes = 4096;
constexpr std::int64_t kSegments = 40;
constexpr std::int64_t kBufferMs = 3000;
constexpr std::int64_t kBurstGapMs = 100;
constexpr std::uint64_t kMinBurstBytes = 4096;
constexpr std::int64_t kTargetLatencyMs = 3000;
constexpr std::int64_t kCatchUpPercent = 3;

std::int64_t ThroughputBps(const Trace& trace, std::int64_t time_ms) {
  const auto found =
      std::ranges::upper_bound(trace.points, time_ms, {}, &TracePoint::time_ms);
  return found == trace.points.begin() ? trace.points.front().throughput_bps
                                       : std::prev(found)->throughput_bps;
}

std::int64_t LinkAvailableMs(const Trace& trace, std::int64_t time_ms) {
  if (ThroughputBps(trace, time_ms) > 0) {
    return time_ms;
  }
  const auto resumed =
      std::ranges::find_if(trace.points, [time_ms](const TracePoint& point) {
        return point.time_ms > time_ms && point.throughput_bps > 0;
      });
  return resumed == trace.points.end() ? time_ms : resumed->time_ms;
}

std::vector<Rendition> Ladder() {
  std::vector<Rendition> ladder;
  std::uint64_t id = 1;
  for (const std::int64_t bitrate : {300000, 700000, 1500000, 3000000}) {
    ladder.push_back({.id = id++,
                      .bitrate_bps = bitrate,
                      .height = 360,
                      .frame_rate_numerator = 30,
                      .frame_rate_denominator = 1,
                      .score = 0.0,
                      .filter_id = ""});
  }
  return ladder;
}

struct UnitArrival {
  std::int64_t media_start_ms = 0;
  std::int64_t unit_ms = 0;
  std::int64_t arrival_ms = 0;
};

class Playout {
 public:
  void OnUnit(const UnitArrival& unit) {
    const std::int64_t due_us =
        ((unit.media_start_ms + kTargetLatencyMs) * 1000) + extra_us_;
    const std::int64_t late_us = (unit.arrival_ms * 1000) - due_us;
    if (late_us > 0) {
      extra_us_ += late_us;
      stall_us_ += late_us;
      ++stall_count_;
    } else {
      const std::int64_t recovered_us = unit.unit_ms * 10 * kCatchUpPercent;
      extra_us_ = std::max<std::int64_t>(0, extra_us_ - recovered_us);
    }
    max_latency_us_ = std::max(max_latency_us_, extra_us_);
  }

  [[nodiscard]] std::int64_t LatencyMs() const {
    return kTargetLatencyMs + (extra_us_ / 1000);
  }
  [[nodiscard]] std::int64_t StallCount() const { return stall_count_; }
  [[nodiscard]] std::int64_t StallMs() const { return stall_us_ / 1000; }
  [[nodiscard]] std::int64_t MaxLatencyMs() const {
    return kTargetLatencyMs + (max_latency_us_ / 1000);
  }

 private:
  std::int64_t extra_us_ = 0;
  std::int64_t stall_count_ = 0;
  std::int64_t stall_us_ = 0;
  std::int64_t max_latency_us_ = 0;
};

struct Delivery {
  std::vector<internal::ChunkArrival> chunks;
  std::vector<UnitArrival> units;
  std::int64_t first_byte_ms = 0;
  std::int64_t last_byte_ms = 0;
  std::uint64_t bytes = 0;
};

Delivery Deliver(const Trace& trace, std::int64_t emission_start_ms,
                 std::int64_t emission_ms, std::int64_t unit_ms,
                 std::uint64_t unit_bytes, std::int64_t& link_free_ms) {
  Delivery delivery;
  for (std::int64_t offset = 0; offset < emission_ms; offset += unit_ms) {
    const std::int64_t available_ms = emission_start_ms + offset + unit_ms;
    std::int64_t clock_ms = std::max(available_ms, link_free_ms);
    std::uint64_t remaining = unit_bytes;
    while (remaining > 0) {
      const std::uint64_t read = std::min(remaining, kReadBytes);
      clock_ms = LinkAvailableMs(trace, clock_ms);
      const std::int64_t bps =
          std::max<std::int64_t>(ThroughputBps(trace, clock_ms), 1);
      clock_ms += static_cast<std::int64_t>(std::ceil(
          static_cast<double>(read) * 8000.0 / static_cast<double>(bps)));
      delivery.chunks.push_back(
          {.bytes = read, .arrival_time = absl::Milliseconds(clock_ms)});
      if (delivery.first_byte_ms == 0) {
        delivery.first_byte_ms = clock_ms;
      }
      remaining -= read;
    }
    link_free_ms = clock_ms;
    delivery.units.push_back({.media_start_ms = emission_start_ms + offset,
                              .unit_ms = unit_ms,
                              .arrival_ms = clock_ms});
    delivery.last_byte_ms = clock_ms;
    delivery.bytes += unit_bytes;
  }
  return delivery;
}

}

LowLatencyRun RunLowLatency(const Trace& trace, LowLatencyProtocol protocol,
                            LowLatencyEstimation estimation) {
  const std::vector<Rendition> ladder = Ladder();
  BandwidthEstimatorConfig estimator_config;
  estimator_config.default_bandwidth_bps = 1000000;
  estimator_config.min_sample_bytes = 16384;
  const std::unique_ptr<BandwidthEstimator> estimator =
      CreateBandwidthEstimator(estimator_config);
  AbrPolicyConfig policy_config;
  policy_config.switch_buffer_ms = 1000;
  policy_config.low_buffer_ms = 500;
  policy_config.minimum_switch_interval_ms = 2000;
  const std::unique_ptr<AbrPolicy> policy = CreateAbrPolicy(policy_config);
  const std::int64_t origin_ms = trace.points.front().time_ms;
  const std::int64_t request_ms =
      protocol == LowLatencyProtocol::kDash ? kSegmentMs : kHlsPartMs;
  const std::int64_t unit_ms =
      protocol == LowLatencyProtocol::kDash ? kDashChunkMs : kHlsEmissionMs;
  LowLatencyRun run;
  run.target_latency_ms = kTargetLatencyMs;
  Playout playout;
  std::uint64_t current = 0;
  std::int64_t last_switch_ms = -1;
  std::int64_t link_free_ms = origin_ms;
  for (std::int64_t index = 0; index < kSegments; ++index) {
    const std::int64_t start_ms = origin_ms + (index * kSegmentMs);
    const BandwidthEstimate estimate = estimator->GetEstimate();
    const AbrDecision decision = policy->Decide(
        AbrSnapshot{.bandwidth_estimate_bps = estimate.bandwidth_bps,
                    .buffer_ms = kBufferMs,
                    .now_ms = start_ms,
                    .last_switch_ms = last_switch_ms,
                    .segment_duration_ms = kSegmentMs,
                    .current_rendition_id = current,
                    .candidates = ladder,
                    .filter_policy = {},
                    .rendition_capabilities = {},
                    .force_frame_rate_change = false});
    if (current != 0 && decision.rendition_id != current) {
      last_switch_ms = start_ms;
    }
    current = decision.rendition_id;
    const Rendition& selected =
        *std::ranges::find(ladder, current, &Rendition::id);
    const auto unit_bytes =
        static_cast<std::uint64_t>(selected.bitrate_bps * unit_ms / 8000);
    LowLatencySegment segment{.start_ms = start_ms - origin_ms,
                              .rendition_id = current,
                              .bytes = 0,
                              .completion_lag_ms = 0,
                              .request_wall_ms = 0,
                              .estimate_bps = estimate.bandwidth_bps,
                              .latency_ms = 0};
    std::int64_t last_byte_ms = start_ms;
    for (std::int64_t part = 0; part < kSegmentMs; part += request_ms) {
      const Delivery delivery = Deliver(trace, start_ms + part, request_ms,
                                        unit_ms, unit_bytes, link_free_ms);
      for (const UnitArrival& unit : delivery.units) {
        playout.OnUnit(unit);
      }
      segment.bytes += delivery.bytes;
      segment.request_wall_ms += delivery.last_byte_ms - (start_ms + part);
      last_byte_ms = delivery.last_byte_ms;
      if (estimation == LowLatencyEstimation::kRequest) {
        estimator->AddSample(
            delivery.bytes, absl::Milliseconds(100),
            absl::Milliseconds(delivery.last_byte_ms - (start_ms + part)));
        continue;
      }
      const auto active = internal::MeasureActiveTransfer(
          delivery.chunks, absl::Milliseconds(kBurstGapMs), kMinBurstBytes);
      if (active.has_value()) {
        estimator->AddChunkSample(active->bytes, absl::Milliseconds(100),
                                  active->active_transfer_time);
      }
    }
    segment.completion_lag_ms = last_byte_ms - (start_ms + kSegmentMs);
    segment.latency_ms = playout.LatencyMs();
    run.segments.push_back(segment);
  }
  run.stall_count = playout.StallCount();
  run.stall_ms = playout.StallMs();
  run.max_latency_ms = playout.MaxLatencyMs();
  return run;
}

}
