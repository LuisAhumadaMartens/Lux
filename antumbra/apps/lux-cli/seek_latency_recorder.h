#ifndef LUX_CLI_SEEK_LATENCY_RECORDER_H_
#define LUX_CLI_SEEK_LATENCY_RECORDER_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <ostream>

namespace lux::cli {

class SeekLatencyRecorder {
 public:
  void Begin(std::int64_t now_us) {
    if (!pending_.has_value()) {
      pending_ = now_us;
    }
  }

  void End(std::int64_t now_us) {
    if (!pending_.has_value()) {
      return;
    }
    const std::int64_t latency_us =
        std::max<std::int64_t>(0, now_us - *pending_);
    pending_.reset();
    ++count_;
    total_us_ += latency_us;
    max_us_ = std::max(max_us_, latency_us);
  }

  [[nodiscard]] std::size_t Count() const { return count_; }
  [[nodiscard]] bool Pending() const { return pending_.has_value(); }

  [[nodiscard]] double AverageMs() const {
    if (count_ == 0) {
      return 0.0;
    }
    return static_cast<double>(total_us_) / static_cast<double>(count_) /
           1000.0;
  }

  [[nodiscard]] double MaxMs() const {
    return static_cast<double>(max_us_) / 1000.0;
  }

  void Print(std::ostream& output) const {
    if (count_ == 0) {
      return;
    }
    const auto flags = output.flags();
    const auto precision = output.precision();
    output << "seek_count=" << count_ << '\n'
           << std::fixed << std::setprecision(3)
           << "average_seek_latency_ms=" << AverageMs() << '\n'
           << "max_seek_latency_ms=" << MaxMs() << '\n';
    output.flags(flags);
    output.precision(precision);
  }

 private:
  std::optional<std::int64_t> pending_;
  std::size_t count_ = 0;
  std::int64_t total_us_ = 0;
  std::int64_t max_us_ = 0;
};

}

#endif
