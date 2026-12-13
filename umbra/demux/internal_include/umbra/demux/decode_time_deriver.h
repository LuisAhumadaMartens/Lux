#ifndef UMBRA_DEMUX_DECODE_TIME_DERIVER_H_
#define UMBRA_DEMUX_DECODE_TIME_DERIVER_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <vector>

namespace umbra::demux {

class DecodeTimeDeriver {
 public:
  explicit DecodeTimeDeriver(std::uint32_t reorder_depth)
      : depth_(reorder_depth) {}

  [[nodiscard]] std::int64_t Next(std::int64_t pts,
                                  std::optional<std::int64_t> duration);
  void Reset();

 private:
  std::uint32_t depth_;
  std::uint64_t count_ = 0;
  std::int64_t first_pts_ = 0;
  std::int64_t step_ = 0;
  std::optional<std::int64_t> last_;
  std::priority_queue<std::int64_t, std::vector<std::int64_t>, std::greater<>>
      pending_;
};

}

#endif
