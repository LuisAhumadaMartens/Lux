#ifndef PENUMBRA_PROTOCOL_CLOCK_RECOVERY_H_
#define PENUMBRA_PROTOCOL_CLOCK_RECOVERY_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {

enum class ClockRecoveryMode {
  kAuto,
  kPcr,
  kRtcp,
  kNone,
};

enum class ClockSource {
  kNone,
  kPcr,
  kRtcp,
};

struct ClockSourceChoice {
  ClockSource source = ClockSource::kNone;
  bool fell_back = false;
};

[[nodiscard]] ClockSourceChoice ChooseClockSource(ClockRecoveryMode mode,
                                                  bool carries_pcr,
                                                  bool carries_rtcp);

struct PcrClockConfig {
  int64_t discontinuity_threshold_us = 1000000;
  int64_t drift_window_us = 1000000;
  std::size_t filter_samples = 64;
};

enum class ClockObservation {
  kAccepted,
  kDiscontinuity,
  kRejected,
};

class PcrClockRecovery {
 public:
  explicit PcrClockRecovery(PcrClockConfig config = PcrClockConfig());

  ClockObservation Observe(uint64_t pcr_27mhz, int64_t arrival_us);
  void Reset();

  [[nodiscard]] bool Locked() const;
  [[nodiscard]] std::optional<int64_t> MediaTimeUs(int64_t arrival_us) const;
  [[nodiscard]] std::optional<double> DriftPpm() const;
  [[nodiscard]] uint64_t Discontinuities() const;

 private:
  void Rebase(uint64_t pcr_27mhz, int64_t arrival_us);

  PcrClockConfig config_;
  bool has_sample_ = false;
  bool locked_ = false;
  uint64_t last_pcr_ = 0;
  int64_t last_arrival_us_ = 0;
  int64_t unwrapped_us_ = 0;
  std::deque<int64_t> offsets_us_;
  int64_t offset_us_ = 0;
  int64_t anchor_media_us_ = 0;
  int64_t anchor_offset_us_ = 0;
  bool has_anchor_ = false;
  uint64_t discontinuities_ = 0;
};

class RtcpClockRecovery {
 public:
  explicit RtcpClockRecovery(uint32_t clock_rate_hz);

  ClockObservation ObserveSenderReport(const RtcpSenderReport& report);
  void Reset();

  [[nodiscard]] bool Locked() const;
  [[nodiscard]] std::optional<int64_t> WallClockUs(
      uint32_t rtp_timestamp) const;
  [[nodiscard]] std::optional<int64_t> MediaTimeUs(
      uint32_t rtp_timestamp) const;
  [[nodiscard]] uint64_t Discontinuities() const;

 private:
  uint32_t clock_rate_hz_;
  bool locked_ = false;
  int64_t reference_wall_us_ = 0;
  uint32_t reference_timestamp_ = 0;
  int64_t first_wall_us_ = 0;
  uint64_t discontinuities_ = 0;
};

}

#endif
