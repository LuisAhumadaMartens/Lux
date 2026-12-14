#ifndef UMBRA_DEMUX_FLV_SCRIPT_H_
#define UMBRA_DEMUX_FLV_SCRIPT_H_

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace umbra::demux {

struct FlvKeyframeEntry {
  int64_t time_ms = 0;
  uint64_t file_position = 0;

  friend bool operator==(const FlvKeyframeEntry&,
                         const FlvKeyframeEntry&) = default;
};

struct FlvMetadata {
  std::optional<int64_t> duration_ms;
  std::optional<int32_t> width;
  std::optional<int32_t> height;
  std::vector<FlvKeyframeEntry> keyframes;
};

[[nodiscard]] std::optional<FlvMetadata> ParseFlvMetadata(
    std::span<const uint8_t> script_data);

}

#endif
