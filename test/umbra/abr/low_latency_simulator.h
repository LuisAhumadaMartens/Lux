#ifndef TEST_UMBRA_ABR_LOW_LATENCY_SIMULATOR_H_
#define TEST_UMBRA_ABR_LOW_LATENCY_SIMULATOR_H_

#include <cstdint>
#include <vector>

#include "simulator.h"

namespace umbra::abr::simulation {

enum class LowLatencyProtocol { kDash, kHls };

enum class LowLatencyEstimation { kRequest, kBurst };

struct LowLatencySegment {
  std::int64_t start_ms = 0;
  std::uint64_t rendition_id = 0;
  std::int64_t bitrate_bps = 0;
  std::uint64_t bytes = 0;
  std::int64_t completion_lag_ms = 0;
  std::int64_t request_wall_ms = 0;
  std::int64_t estimate_bps = 0;
  std::int64_t latency_ms = 0;
};

struct LowLatencyRun {
  std::vector<LowLatencySegment> segments;
  std::int64_t target_latency_ms = 0;
  std::int64_t stall_count = 0;
  std::int64_t stall_ms = 0;
  std::int64_t max_latency_ms = 0;
};

LowLatencyRun RunLowLatency(const Trace& trace, LowLatencyProtocol protocol,
                            LowLatencyEstimation estimation);

Result RunLowLatencyHlsBaseline(const Trace& trace,
                                LowLatencyEstimation estimation);

struct CatchUpSample {
  std::int64_t source_ms = 0;
  std::int64_t latency_error_ms = 0;
  std::int64_t stall_ms = 0;
};

struct CatchUpRun {
  std::vector<CatchUpSample> samples;
  std::int64_t outage_stall_ms = 0;
  std::int64_t other_stall_ms = 0;
  std::int64_t last_stall_source_ms = 0;
  std::int64_t seeks = 0;
  bool used_catch_up_rate = false;
};

CatchUpRun ReplayCatchUp(const Trace& trace, LowLatencyProtocol protocol);

}

#endif
