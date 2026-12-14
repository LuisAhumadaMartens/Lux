#include "umbra/pipeline/producer_clock.h"

#include <cstdint>
#include <limits>
#include <optional>

#include "penumbra/interface/media_time.h"

namespace umbra::pipeline {
namespace {

constexpr std::uint64_t kNtpToUnixSeconds = 2208988800U;
constexpr std::uint64_t kNtpEraSeconds = std::uint64_t{1} << 32;
constexpr std::uint64_t kNtpEra1Boundary = std::uint64_t{1} << 31;
constexpr std::uint64_t kMicrosecondsPerSecond = 1000000U;

bool Add(std::int64_t a, std::int64_t b, std::int64_t& out) {
  if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
      (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)) {
    return false;
  }
  out = a + b;
  return true;
}

}

std::optional<std::int64_t> NtpToUnixMicroseconds(std::uint64_t ntp_timestamp) {
  if (ntp_timestamp == 0) {
    return std::nullopt;
  }
  std::uint64_t seconds = ntp_timestamp >> 32;
  const std::uint64_t fraction = ntp_timestamp & 0xFFFFFFFFU;
  if (seconds < kNtpEra1Boundary) {
    seconds += kNtpEraSeconds;
  }
  if (seconds < kNtpToUnixSeconds) {
    return std::nullopt;
  }
  const std::uint64_t unix_seconds = seconds - kNtpToUnixSeconds;
  const std::uint64_t micros =
      ((fraction * kMicrosecondsPerSecond) + (std::uint64_t{1} << 31)) >> 32;
  const auto limit =
      static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  if (unix_seconds > (limit - micros) / kMicrosecondsPerSecond) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>((unix_seconds * kMicrosecondsPerSecond) +
                                   micros);
}

void ProducerClock::Observe(const ProducerReference& reference) {
  if (!reference.presentation_time.is_finite()) {
    return;
  }
  reference_ = reference;
}

void ProducerClock::Reset() { reference_.reset(); }

std::optional<std::int64_t> ProducerClock::WallClockAtMicroseconds(
    penumbra::MediaTime position) const {
  if (!reference_.has_value() || !position.is_finite()) {
    return std::nullopt;
  }
  const penumbra::TimeDelta offset = position - reference_->presentation_time;
  if (!offset.is_finite()) {
    return std::nullopt;
  }
  std::int64_t wall = 0;
  if (!Add(reference_->wall_clock_unix_us, offset.InMicroseconds(), wall)) {
    return std::nullopt;
  }
  return wall;
}

std::optional<penumbra::TimeDelta> ProducerClock::LatencyAt(
    penumbra::MediaTime position, std::int64_t now_unix_us) const {
  const std::optional<std::int64_t> wall = WallClockAtMicroseconds(position);
  if (!wall.has_value()) {
    return std::nullopt;
  }
  std::int64_t latency = 0;
  if (*wall == std::numeric_limits<std::int64_t>::min() ||
      !Add(now_unix_us, -*wall, latency)) {
    return std::nullopt;
  }
  return penumbra::TimeDelta::FromMicroseconds(latency);
}

}
