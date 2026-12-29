#ifndef UMBRA_PIPELINE_LIVE_TIMELINE_BUILDER_H_
#define UMBRA_PIPELINE_LIVE_TIMELINE_BUILDER_H_

#include <optional>

#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/hls_low_latency.h"
#include "umbra/manifest/presentation.h"
#include "umbra/pipeline/live_timeline.h"
#include "umbra/settings/store.h"

namespace umbra::pipeline {

[[nodiscard]] LivePolicy ReadLivePolicy(
    const settings::Snapshot& load_settings);

[[nodiscard]] manifest::HlsLowLatencySwitches ReadHlsLowLatencySwitches(
    const std::optional<settings::Snapshot>& load_settings);

[[nodiscard]] bool DashLowLatencyEnabled(
    const std::optional<settings::Snapshot>& load_settings);

[[nodiscard]] penumbra::MediaTime HlsLiveWindowEnd(
    const manifest::LiveInfo& live, bool low_latency);

[[nodiscard]] penumbra::TimeDelta ResolveLiveTargetLatency(
    const manifest::LiveInfo& live,
    const std::optional<settings::Snapshot>& load_settings,
    bool low_latency = false);

[[nodiscard]] std::optional<LiveTimeline> HlsLiveTimeline(
    const manifest::Presentation& presentation,
    const std::optional<settings::Snapshot>& load_settings);

[[nodiscard]] std::optional<LiveTimeline> DashLiveTimeline(
    const manifest::Presentation& presentation, absl::Time utc_now,
    absl::Duration utc_offset,
    const std::optional<settings::Snapshot>& load_settings);

}

#endif
