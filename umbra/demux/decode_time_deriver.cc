#include "umbra/demux/decode_time_deriver.h"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace umbra::demux {
namespace {

constexpr std::int64_t kMaxLeadTicks = std::int64_t{1} << 56;

}

std::int64_t DecodeTimeDeriver::Next(std::int64_t pts,
                                     std::optional<std::int64_t> duration) {
  if (depth_ == 0) {
    return pts;
  }
  if (count_ == 0) {
    first_pts_ = pts;
    const std::int64_t step = duration.value_or(0);
    step_ = step > 0 && step <= kMaxLeadTicks / depth_ ? step : 0;
  }
  pending_.push(pts);
  std::int64_t dts = 0;
  if (count_ < depth_) {
    dts = first_pts_ - (static_cast<std::int64_t>(depth_ - count_) * step_);
  } else {
    dts = pending_.top();
    pending_.pop();
  }
  ++count_;
  if (last_.has_value()) {
    dts = std::max(dts, *last_);
  }
  last_ = dts;
  return dts;
}

void DecodeTimeDeriver::Reset() {
  count_ = 0;
  last_.reset();
  pending_ = {};
}

}
