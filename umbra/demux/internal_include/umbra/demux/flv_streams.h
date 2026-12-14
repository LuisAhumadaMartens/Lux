#ifndef UMBRA_DEMUX_FLV_STREAMS_H_
#define UMBRA_DEMUX_FLV_STREAMS_H_

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include "absl/status/statusor.h"
#include "penumbra/interface/stream_info.h"

namespace umbra::demux {

enum class FlvVideoCodec : uint8_t {
  kUnsupported,
  kAvc,
  kHevc,
  kAv1,
  kVp9,
};

struct FlvAudioStream {
  penumbra::StreamInfo info;
  int32_t timing_rate = 0;
  int32_t frame_samples = 0;
};

struct FlvMp3Frame {
  int32_t sample_rate = 0;
  int32_t samples = 0;
  int32_t channels = 0;
};

[[nodiscard]] absl::StatusOr<penumbra::StreamInfo> BuildFlvVideoStream(
    FlvVideoCodec codec, uint32_t track_id, std::span<const uint8_t> record,
    int32_t fallback_width, int32_t fallback_height);

[[nodiscard]] absl::StatusOr<FlvAudioStream> BuildFlvAacStream(
    uint32_t track_id, std::span<const uint8_t> audio_specific_config);

[[nodiscard]] std::optional<FlvMp3Frame> ParseFlvMp3Header(
    std::span<const uint8_t> frame);

[[nodiscard]] FlvAudioStream BuildFlvMp3Stream(uint32_t track_id,
                                               const FlvMp3Frame& frame);

[[nodiscard]] std::optional<std::pair<int32_t, int32_t>> ReadVp9KeyframeSize(
    std::span<const uint8_t> frame);

}

#endif
