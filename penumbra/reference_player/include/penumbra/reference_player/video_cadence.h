#ifndef PENUMBRA_REFERENCE_PLAYER_VIDEO_CADENCE_H_
#define PENUMBRA_REFERENCE_PLAYER_VIDEO_CADENCE_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"

namespace penumbra {

class VideoCadenceEstimator {
 public:
  explicit VideoCadenceEstimator(
      TimeDelta minimum_stable_time = TimeDelta::FromSeconds(2));

  void Observe(Rational frame_rate, Rational refresh_rate,
               int64_t monotonic_us);
  void Reset();
  [[nodiscard]] const std::vector<uint32_t>& Cadence() const;
  [[nodiscard]] bool Stable() const;
  [[nodiscard]] uint64_t CadenceBreaks() const;

 private:
  [[nodiscard]] static std::vector<uint32_t> Estimate(Rational frame_rate,
                                                      Rational refresh_rate);

  TimeDelta minimum_stable_time_;
  std::vector<uint32_t> cadence_;
  std::vector<uint32_t> candidate_;
  int64_t candidate_since_us_ = 0;
  bool has_candidate_ = false;
  bool stable_ = false;
  uint64_t cadence_breaks_ = 0;
};

struct DisplayResampleFit {
  double ratio = 1.0;
  uint32_t frames = 0;
  uint32_t refreshes = 0;
};

[[nodiscard]] std::optional<DisplayResampleFit> FitDisplayResample(
    double content_rate, double refresh_rate, double max_change_percent);

class DisplayResampleController {
 public:
  DisplayResampleController(SyncMode mode, double max_change_percent);

  const SyncStatus& Evaluate(Rational frame_rate, double playback_rate,
                             Rational refresh_rate, bool timing_stable);
  [[nodiscard]] const SyncStatus& Status() const;

 private:
  const SyncStatus& FallBack(SyncFallbackReason reason);

  SyncMode mode_;
  double max_change_percent_;
  SyncStatus status_;
};

}

#endif
