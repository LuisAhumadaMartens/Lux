#ifndef UMBRA_PLAYER_STANDING_WARNING_H_
#define UMBRA_PLAYER_STANDING_WARNING_H_

#include <cstdint>
#include <optional>

#include "umbra/base/error_detail.h"
#include "umbra/pipeline/media_events.h"

namespace umbra::player::internal {

struct StandingWarning {
  base::ErrorDetail detail;
  std::uint64_t sequence = 0;
};

class StandingWarningTracker {
 public:
  void Observe(const pipeline::MediaEvent& event);
  [[nodiscard]] const std::optional<StandingWarning>& Standing() const {
    return standing_;
  }

 private:
  std::optional<StandingWarning> standing_;
  std::uint64_t taken_ = 0;
  bool loaded_ = false;
};

}

#endif
