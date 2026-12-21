#ifndef PENUMBRA_DESKTOP_DECODER_CONFIG_H_
#define PENUMBRA_DESKTOP_DECODER_CONFIG_H_

#include <cstdint>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {

[[nodiscard]] absl::StatusOr<std::vector<uint8_t>> FfmpegExtradata(
    const StreamInfo& info);

[[nodiscard]] absl::StatusOr<std::vector<uint8_t>> Av1ConfigObus(
    const StreamInfo& info);

[[nodiscard]] int64_t MaxVideoDimension(int64_t max_pixels);

[[nodiscard]] bool WithinVideoPictureLimit(int64_t width, int64_t height,
                                           int64_t max_pixels);

[[nodiscard]] absl::Status CheckVideoPixelLimit(const StreamInfo& info,
                                                int64_t max_pixels);

}

#endif
