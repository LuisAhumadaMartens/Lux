#include "penumbra/protocol/clock_recovery.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {
namespace {

constexpr uint64_t kPcrRange = (uint64_t{1} << 33) * 300;
constexpr int64_t kPcrTicksPerMicrosecond = 27;
constexpr int64_t kMicrosPerSecond = 1000000;
constexpr int64_t kMaxSenderWallJumpUs = 3600 * kMicrosPerSecond;

int64_t SignedPcrDelta(uint64_t current, uint64_t previous) {
  const uint64_t forward = (current + kPcrRange - previous) % kPcrRange;
  if (forward > kPcrRange / 2) {
    return static_cast<int64_t>(forward) - static_cast<int64_t>(kPcrRange);
  }
  return static_cast<int64_t>(forward);
}

int64_t NtpToMicros(uint32_t seconds, uint32_t fraction) {
  const uint64_t micros =
      (static_cast<uint64_t>(fraction) * kMicrosPerSecond) >> 32;
  return (static_cast<int64_t>(seconds) * kMicrosPerSecond) +
         static_cast<int64_t>(micros);
}

int64_t ProjectWallClock(int64_t reference_wall_us,
                         uint32_t reference_timestamp, uint32_t clock_rate_hz,
                         uint32_t rtp_timestamp) {
  const int64_t ticks =
      static_cast<int32_t>(rtp_timestamp - reference_timestamp);
  return reference_wall_us +
         ((ticks * kMicrosPerSecond) / static_cast<int64_t>(clock_rate_hz));
}

}

ClockSourceChoice ChooseClockSource(ClockRecoveryMode mode, bool carries_pcr,
                                    bool carries_rtcp) {
  ClockSourceChoice choice;
  switch (mode) {
    case ClockRecoveryMode::kNone:
      return choice;
    case ClockRecoveryMode::kPcr:
      if (carries_pcr) {
        choice.source = ClockSource::kPcr;
      } else {
        choice.fell_back = true;
      }
      return choice;
    case ClockRecoveryMode::kRtcp:
      if (carries_rtcp) {
        choice.source = ClockSource::kRtcp;
      } else {
        choice.fell_back = true;
      }
      return choice;
    case ClockRecoveryMode::kAuto:
      if (carries_rtcp) {
        choice.source = ClockSource::kRtcp;
      } else if (carries_pcr) {
        choice.source = ClockSource::kPcr;
      }
      return choice;
  }
  return choice;
}

PcrClockRecovery::PcrClockRecovery(PcrClockConfig config) : config_(config) {
  config_.filter_samples = std::max<std::size_t>(config_.filter_samples, 2);
}

void PcrClockRecovery::Rebase(uint64_t pcr_27mhz, int64_t arrival_us) {
  has_sample_ = true;
  last_pcr_ = pcr_27mhz;
  last_arrival_us_ = arrival_us;
  unwrapped_us_ = static_cast<int64_t>(pcr_27mhz) / kPcrTicksPerMicrosecond;
  offsets_us_.clear();
  offsets_us_.push_back(arrival_us - unwrapped_us_);
  offset_us_ = offsets_us_.front();
}

ClockObservation PcrClockRecovery::Observe(uint64_t pcr_27mhz,
                                           int64_t arrival_us) {
  if (pcr_27mhz >= kPcrRange) {
    return ClockObservation::kRejected;
  }
  if (!has_sample_) {
    Rebase(pcr_27mhz, arrival_us);
    return ClockObservation::kAccepted;
  }
  const int64_t delta_us =
      SignedPcrDelta(pcr_27mhz, last_pcr_) / kPcrTicksPerMicrosecond;
  const int64_t error_us = delta_us - (arrival_us - last_arrival_us_);
  if (delta_us < 0 || error_us > config_.discontinuity_threshold_us ||
      error_us < -config_.discontinuity_threshold_us) {
    const uint64_t discontinuities = discontinuities_ + 1;
    Reset();
    discontinuities_ = discontinuities;
    Rebase(pcr_27mhz, arrival_us);
    return ClockObservation::kDiscontinuity;
  }
  last_pcr_ = pcr_27mhz;
  last_arrival_us_ = arrival_us;
  unwrapped_us_ += delta_us;
  offsets_us_.push_back(arrival_us - unwrapped_us_);
  if (offsets_us_.size() > config_.filter_samples) {
    offsets_us_.pop_front();
  }
  offset_us_ = *std::ranges::min_element(offsets_us_);
  if (!locked_) {
    locked_ = true;
  }
  if (!has_anchor_ && offsets_us_.size() == config_.filter_samples) {
    has_anchor_ = true;
    anchor_media_us_ = unwrapped_us_;
    anchor_offset_us_ = offset_us_;
  }
  return ClockObservation::kAccepted;
}

void PcrClockRecovery::Reset() {
  has_sample_ = false;
  locked_ = false;
  last_pcr_ = 0;
  last_arrival_us_ = 0;
  unwrapped_us_ = 0;
  offsets_us_.clear();
  offset_us_ = 0;
  anchor_media_us_ = 0;
  anchor_offset_us_ = 0;
  has_anchor_ = false;
  discontinuities_ = 0;
}

bool PcrClockRecovery::Locked() const { return locked_; }

std::optional<int64_t> PcrClockRecovery::MediaTimeUs(int64_t arrival_us) const {
  if (!locked_) {
    return std::nullopt;
  }
  return arrival_us - offset_us_;
}

std::optional<double> PcrClockRecovery::DriftPpm() const {
  if (!locked_ || !has_anchor_) {
    return std::nullopt;
  }
  const int64_t span_us = unwrapped_us_ - anchor_media_us_;
  if (span_us < config_.drift_window_us) {
    return std::nullopt;
  }
  return static_cast<double>(offset_us_ - anchor_offset_us_) * 1e6 /
         static_cast<double>(span_us);
}

uint64_t PcrClockRecovery::Discontinuities() const { return discontinuities_; }

RtcpClockRecovery::RtcpClockRecovery(uint32_t clock_rate_hz)
    : clock_rate_hz_(clock_rate_hz == 0 ? 1 : clock_rate_hz) {}

ClockObservation RtcpClockRecovery::ObserveSenderReport(
    const RtcpSenderReport& report) {
  if (report.ntp_seconds == 0 && report.ntp_fraction == 0) {
    return ClockObservation::kRejected;
  }
  const int64_t wall_us = NtpToMicros(report.ntp_seconds, report.ntp_fraction);
  if (!locked_) {
    locked_ = true;
    reference_wall_us_ = wall_us;
    reference_timestamp_ = report.rtp_timestamp;
    first_wall_us_ = wall_us;
    return ClockObservation::kAccepted;
  }
  const int64_t predicted =
      ProjectWallClock(reference_wall_us_, reference_timestamp_, clock_rate_hz_,
                       report.rtp_timestamp);
  const int64_t error_us = wall_us - predicted;
  reference_wall_us_ = wall_us;
  reference_timestamp_ = report.rtp_timestamp;
  if (error_us > kMaxSenderWallJumpUs || error_us < -kMaxSenderWallJumpUs) {
    ++discontinuities_;
    first_wall_us_ = wall_us - (predicted - first_wall_us_);
    return ClockObservation::kDiscontinuity;
  }
  return ClockObservation::kAccepted;
}

void RtcpClockRecovery::Reset() {
  locked_ = false;
  reference_wall_us_ = 0;
  reference_timestamp_ = 0;
  first_wall_us_ = 0;
  discontinuities_ = 0;
}

bool RtcpClockRecovery::Locked() const { return locked_; }

std::optional<int64_t> RtcpClockRecovery::WallClockUs(
    uint32_t rtp_timestamp) const {
  if (!locked_) {
    return std::nullopt;
  }
  return ProjectWallClock(reference_wall_us_, reference_timestamp_,
                          clock_rate_hz_, rtp_timestamp);
}

std::optional<int64_t> RtcpClockRecovery::MediaTimeUs(
    uint32_t rtp_timestamp) const {
  const std::optional<int64_t> wall = WallClockUs(rtp_timestamp);
  if (!wall.has_value()) {
    return std::nullopt;
  }
  return *wall - first_wall_us_;
}

uint64_t RtcpClockRecovery::Discontinuities() const { return discontinuities_; }

}
