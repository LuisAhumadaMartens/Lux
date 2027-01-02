#include "low_latency_simulator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "absl/time/time.h"
#include "simulator.h"
#include "umbra/abr/bandwidth_estimator.h"
#include "umbra/abr/policy.h"
#include "umbra/pipeline/live_latency_controller.h"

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
constexpr std::int64_t kInitialErrorMs = 1000;
constexpr std::int64_t kPlaybackTickMs = 50;
constexpr std::int64_t kControllerTickMs = 250;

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

struct DeliveryReplay {
  std::int64_t ReceiveThrough(std::int64_t now_ms, std::int64_t origin_ms) {
    while (next < units.size() && units[next].arrival_ms <= now_ms) {
      const UnitArrival& unit = units[next++];
      received_end_ms = unit.media_start_ms - origin_ms + unit.unit_ms;
    }
    return received_end_ms;
  }

  LowLatencyRun run;
  std::vector<UnitArrival> units;
  std::size_t next = 0;
  std::int64_t received_end_ms = 0;
};

DeliveryReplay SimulateDelivery(const Trace& trace, LowLatencyProtocol protocol,
                                LowLatencyEstimation estimation,
                                std::int64_t first_segment_ms,
                                std::int64_t end_ms,
                                std::int64_t link_free_ms) {
  const std::vector<Rendition> ladder = Ladder();
  BandwidthEstimatorConfig estimator_config;
  estimator_config.default_bandwidth_bps = 1000000;
  estimator_config.min_sample_bytes = 16384;
  const std::unique_ptr<BandwidthEstimator> estimator =
      CreateBandwidthEstimator(estimator_config);
  const std::unique_ptr<AbrPolicy> policy = CreateAbrPolicy(AbrPolicyConfig{});
  const std::int64_t origin_ms = trace.points.front().time_ms;
  const std::int64_t request_ms =
      protocol == LowLatencyProtocol::kDash ? kSegmentMs : kHlsPartMs;
  const std::int64_t unit_ms =
      protocol == LowLatencyProtocol::kDash ? kDashChunkMs : kHlsEmissionMs;
  DeliveryReplay replay;
  replay.run.target_latency_ms = kTargetLatencyMs;
  std::uint64_t current = 0;
  std::int64_t last_switch_ms = -1;
  for (std::int64_t start_ms = first_segment_ms; start_ms < end_ms;
       start_ms += kSegmentMs) {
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
                    .force_frame_rate_change = false,
                    .live_target_latency_ms = kTargetLatencyMs});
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
                              .bitrate_bps = selected.bitrate_bps,
                              .bytes = 0,
                              .completion_lag_ms = 0,
                              .request_wall_ms = 0,
                              .estimate_bps = estimate.bandwidth_bps,
                              .latency_ms = 0};
    std::int64_t last_byte_ms = start_ms;
    for (std::int64_t part = 0; part < kSegmentMs; part += request_ms) {
      const Delivery delivery = Deliver(trace, start_ms + part, request_ms,
                                        unit_ms, unit_bytes, link_free_ms);
      replay.units.insert(replay.units.end(), delivery.units.begin(),
                          delivery.units.end());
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
    replay.run.segments.push_back(segment);
  }
  return replay;
}

LowLatencyRun SimulatePlayout(const Trace& trace, LowLatencyProtocol protocol,
                              LowLatencyEstimation estimation,
                              std::int64_t duration_ms) {
  const std::int64_t origin_ms = trace.points.front().time_ms;
  DeliveryReplay replay =
      SimulateDelivery(trace, protocol, estimation, origin_ms,
                       origin_ms + duration_ms, origin_ms);
  Playout playout;
  auto unit = replay.units.begin();
  for (LowLatencySegment& segment : replay.run.segments) {
    const std::int64_t end_ms = origin_ms + segment.start_ms + kSegmentMs;
    while (unit != replay.units.end() && unit->media_start_ms < end_ms) {
      playout.OnUnit(*unit++);
    }
    segment.latency_ms = playout.LatencyMs();
  }
  replay.run.stall_count = playout.StallCount();
  replay.run.stall_ms = playout.StallMs();
  replay.run.max_latency_ms = playout.MaxLatencyMs();
  return std::move(replay.run);
}

}

LowLatencyRun RunLowLatency(const Trace& trace, LowLatencyProtocol protocol,
                            LowLatencyEstimation estimation) {
  return SimulatePlayout(trace, protocol, estimation, kSegments * kSegmentMs);
}

Result RunLowLatencyHlsBaseline(const Trace& trace,
                                LowLatencyEstimation estimation) {
  if (trace.points.size() < 2) {
    throw std::runtime_error("LL-HLS baseline trace needs a start and end");
  }
  const std::int64_t duration_ms =
      trace.points.back().time_ms - trace.points.front().time_ms;
  if (duration_ms <= 0 || duration_ms % kSegmentMs != 0) {
    throw std::runtime_error("LL-HLS baseline duration must align to segments");
  }
  const LowLatencyRun run =
      SimulatePlayout(trace, LowLatencyProtocol::kHls, estimation, duration_ms);
  std::int64_t bitrate_sum = 0;
  std::uint64_t switch_count = 0;
  std::uint64_t previous_rendition = run.segments.front().rendition_id;
  double quality_score = 0;
  for (const LowLatencySegment& segment : run.segments) {
    bitrate_sum += segment.bitrate_bps;
    switch_count += segment.rendition_id != previous_rendition ? 1U : 0U;
    previous_rendition = segment.rendition_id;
    quality_score +=
        std::log2(static_cast<double>(segment.bitrate_bps) / 300000.0) *
        (static_cast<double>(kSegmentMs) / 1000.0);
  }
  const auto played_ms = static_cast<double>(duration_ms);
  const auto stall_ms = static_cast<double>(run.stall_ms);
  const double average_bitrate = static_cast<double>(bitrate_sum) /
                                 static_cast<double>(run.segments.size());
  const double sustainable_bitrate = SustainableBitrate(trace);
  return Result{
      .trace_name = trace.name,
      .configuration_name = estimation == LowLatencyEstimation::kBurst
                                ? "ll_hls_burst"
                                : "ll_hls_request",
      .metrics = Metrics{
          .rebuffer_count = static_cast<std::uint64_t>(run.stall_count),
          .rebuffer_ms = run.stall_ms,
          .startup_delay_ms = 0,
          .switch_count = switch_count,
          .time_weighted_bitrate_bps = average_bitrate,
          .qoe_score = quality_score - (4.3 * stall_ms / 1000.0) -
                       static_cast<double>(switch_count),
          .rebuffer_ratio = stall_ms / (played_ms + stall_ms),
          .bitrate_efficiency = sustainable_bitrate > 0
                                    ? average_bitrate / sustainable_bitrate
                                    : 0,
          .switches_per_minute =
              static_cast<double>(switch_count) / (played_ms / 60000.0),
          .sustainable_bitrate_bps = sustainable_bitrate}};
}

CatchUpRun ReplayCatchUp(const Trace& trace, LowLatencyProtocol protocol) {
  const std::int64_t origin_ms = trace.points.front().time_ms;
  const std::int64_t end_ms = trace.points.back().time_ms;
  DeliveryReplay replay =
      SimulateDelivery(trace, protocol, LowLatencyEstimation::kBurst, origin_ms,
                       end_ms, origin_ms);
  pipeline::LiveLatencyConfig config;
  config.target_latency_ms = kTargetLatencyMs;
  pipeline::LiveLatencyController controller(config);
  CatchUpRun run;
  double position_ms = 0.0;
  double rate = 1.0;
  double outage_stall_ms = 0.0;
  double other_stall_ms = 0.0;
  bool rebuffering = false;
  bool seeking = false;
  const std::int64_t start_ms = origin_ms + kTargetLatencyMs + kInitialErrorMs;
  for (std::int64_t now_ms = start_ms; now_ms <= end_ms;
       now_ms += kPlaybackTickMs) {
    auto buffered_end_ms =
        static_cast<double>(replay.ReceiveThrough(now_ms, origin_ms));
    const std::int64_t source_ms = now_ms - origin_ms;
    const auto latency_ms =
        std::llround(static_cast<double>(source_ms) - position_ms);
    if ((now_ms - start_ms) % kControllerTickMs == 0) {
      run.samples.push_back(
          {.source_ms = source_ms,
           .latency_error_ms = latency_ms - controller.TargetLatencyMs(),
           .stall_ms = std::llround(outage_stall_ms + other_stall_ms)});
      if (buffered_end_ms > position_ms) {
        const pipeline::LiveLatencyDecision decision = controller.Update(
            {.now_ms = now_ms,
             .latency_ms = latency_ms,
             .buffer_ms = std::llround(buffered_end_ms - position_ms)});
        rate = decision.rate;
        if (decision.action == pipeline::LiveLatencyAction::kSeekToLive) {
          const std::int64_t target_ms = source_ms - decision.seek_latency_ms;
          const std::int64_t segment_ms = (target_ms / kSegmentMs) * kSegmentMs;
          replay =
              SimulateDelivery(trace, protocol, LowLatencyEstimation::kBurst,
                               origin_ms + segment_ms, end_ms, now_ms);
          position_ms = static_cast<double>(target_ms);
          buffered_end_ms = position_ms;
          controller.OnSeek();
          seeking = true;
          ++run.seeks;
        }
        run.used_catch_up_rate |= rate > 1.0;
      }
    }
    if (now_ms == end_ms) {
      break;
    }
    const double step_ms =
        static_cast<double>(std::min(kPlaybackTickMs, end_ms - now_ms));
    const double available_ms = std::max(0.0, buffered_end_ms - position_ms);
    const double played_ms = std::min(available_ms, rate * step_ms);
    const bool stalled = played_ms < rate * step_ms;
    position_ms += played_ms;
    if (played_ms > 0.0) {
      seeking = false;
    }
    if (stalled) {
      const double stalled_ms = step_ms - (played_ms / rate);
      run.last_stall_source_ms = source_ms + static_cast<std::int64_t>(step_ms);
      if (ThroughputBps(trace, now_ms) == 0) {
        outage_stall_ms += stalled_ms;
      } else {
        other_stall_ms += stalled_ms;
      }
      if (!rebuffering && !seeking) {
        controller.OnRebuffer();
      }
      rate = 1.0;
    }
    rebuffering = stalled;
  }
  run.outage_stall_ms = std::llround(outage_stall_ms);
  run.other_stall_ms = std::llround(other_stall_ms);
  return run;
}

}
