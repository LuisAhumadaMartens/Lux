#ifndef UMBRA_PLAYER_TIMED_METADATA_H_
#define UMBRA_PLAYER_TIMED_METADATA_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace umbra::player {

enum class TimedMetadataKind : uint8_t { kEmsg, kId3 };

struct TimedMetadata {
  TimedMetadataKind kind = TimedMetadataKind::kEmsg;
  std::string scheme;
  std::string value;
  uint32_t id = 0;
  double start_time = 0.0;
  double duration = std::numeric_limits<double>::quiet_NaN();
  std::vector<uint8_t> payload;
};

inline constexpr std::size_t kMaxPendingTimedMetadata = 256;

}

#endif
