#ifndef UMBRA_PIPELINE_PRODUCER_CLOCK_H_
#define UMBRA_PIPELINE_PRODUCER_CLOCK_H_

#include <cstdint>
#include <optional>

#include "penumbra/interface/media_time.h"

namespace umbra::pipeline {

struct ProducerReference {
  penumbra::MediaTime presentation_time;
  std::int64_t wall_clock_unix_us = 0;

  friend bool operator==(const ProducerReference&,
                         const ProducerReference&) = default;
};

[[nodiscard]] std::optional<std::int64_t> NtpToUnixMicroseconds(
    std::uint64_t ntp_timestamp);

class ProducerClock {
 public:
  void Observe(const ProducerReference& reference);
  void Reset();

  [[nodiscard]] bool HasReference() const { return reference_.has_value(); }
  [[nodiscard]] const std::optional<ProducerReference>& Reference() const {
    return reference_;
  }

  [[nodiscard]] std::optional<std::int64_t> WallClockAtMicroseconds(
      penumbra::MediaTime position) const;

  [[nodiscard]] std::optional<penumbra::TimeDelta> LatencyAt(
      penumbra::MediaTime position, std::int64_t now_unix_us) const;

 private:
  std::optional<ProducerReference> reference_;
};

}

#endif
