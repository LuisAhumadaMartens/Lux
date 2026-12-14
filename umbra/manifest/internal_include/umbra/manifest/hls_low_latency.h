#ifndef UMBRA_MANIFEST_HLS_LOW_LATENCY_H_
#define UMBRA_MANIFEST_HLS_LOW_LATENCY_H_

#include <string>

#include "umbra/manifest/presentation.h"

namespace umbra::manifest {

struct HlsLowLatencyDecision {
  bool low_latency = false;
  std::string reason;

  friend bool operator==(const HlsLowLatencyDecision&,
                         const HlsLowLatencyDecision&) = default;
};

[[nodiscard]] HlsLowLatencyDecision DecideHlsLowLatency(
    const Presentation& presentation, bool enabled);

}

#endif
