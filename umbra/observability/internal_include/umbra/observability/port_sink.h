#ifndef UMBRA_OBSERVABILITY_PORT_SINK_H_
#define UMBRA_OBSERVABILITY_PORT_SINK_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include "penumbra/interface/log_sink.h"
#include "penumbra/interface/task_runner.h"
#include "umbra/observability/log.h"

namespace umbra::observability {

[[nodiscard]] std::string FormatRecord(const LogRecord& record);

class PortSink final : public Sink {
 public:
  explicit PortSink(
      std::weak_ptr<penumbra::LogSink> port,
      std::shared_ptr<penumbra::ControlTaskRunner> control = nullptr)
      : port_(std::move(port)), control_(std::move(control)) {}

  void Write(const LogRecord& record) override;

  [[nodiscard]] std::uint64_t Rejected() const {
    return rejected_->load(std::memory_order_relaxed);
  }

 private:
  std::weak_ptr<penumbra::LogSink> port_;
  std::shared_ptr<penumbra::ControlTaskRunner> control_;
  std::shared_ptr<std::atomic<std::uint64_t>> rejected_ =
      std::make_shared<std::atomic<std::uint64_t>>(0);
  std::shared_ptr<const bool> alive_ = std::make_shared<const bool>(true);
};

}

#endif
