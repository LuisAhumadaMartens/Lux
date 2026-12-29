#ifndef UMBRA_PIPELINE_STREAM_CONFIGURATION_H_
#define UMBRA_PIPELINE_STREAM_CONFIGURATION_H_

#include <cstdint>
#include <string>

#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace umbra::pipeline {

[[nodiscard]] std::int32_t VideoTrackHeight(const penumbra::VideoInfo& format);
[[nodiscard]] bool SameStreamConfiguration(const penumbra::StreamInfo& a,
                                           const penumbra::StreamInfo& b);
[[nodiscard]] bool ContinuousStreamConfiguration(const penumbra::StreamInfo& a,
                                                 const penumbra::StreamInfo& b);
[[nodiscard]] std::string CapabilityMimeType(
    const penumbra::StreamInfo& stream);
[[nodiscard]] penumbra::OutputMode SampleOutputMode(
    const penumbra::CapabilityProvider* capabilities,
    const penumbra::StreamInfo& stream);

}

#endif
