#ifndef UMBRA_SOURCE_IDLE_READ_GUARD_H_
#define UMBRA_SOURCE_IDLE_READ_GUARD_H_

#include <atomic>
#include <cstdint>
#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/settings/store.h"

namespace umbra::source {

struct IdleReadTimeouts {
  absl::Duration connect = absl::Milliseconds(10000);
  absl::Duration read = absl::Milliseconds(20000);
};

[[nodiscard]] IdleReadTimeouts IdleReadTimeoutsFromSettings(
    const settings::Snapshot& snapshot);

class IdleReadGuard final : public std::enable_shared_from_this<IdleReadGuard> {
 public:
  static absl::StatusOr<std::shared_ptr<IdleReadGuard>> Create(
      std::shared_ptr<base::SequencedTaskRunner> runner,
      IdleReadTimeouts timeouts = {}, const base::TickClock* clock = nullptr);

  IdleReadGuard(const IdleReadGuard&) = delete;
  IdleReadGuard& operator=(const IdleReadGuard&) = delete;
  ~IdleReadGuard() = default;

  absl::Status SetTimeouts(IdleReadTimeouts timeouts);
  [[nodiscard]] IdleReadTimeouts Timeouts() const;

  [[nodiscard]] std::shared_ptr<penumbra::HttpTransport> Wrap(
      std::shared_ptr<penumbra::HttpTransport> transport);
  [[nodiscard]] std::shared_ptr<penumbra::ByteStreamProvider> Wrap(
      std::shared_ptr<penumbra::ByteStreamProvider> provider);

  [[nodiscard]] const std::shared_ptr<base::SequencedTaskRunner>& Runner()
      const {
    return runner_;
  }
  [[nodiscard]] const base::TickClock& Clock() const { return *clock_; }

 private:
  IdleReadGuard(std::shared_ptr<base::SequencedTaskRunner> runner,
                IdleReadTimeouts timeouts, const base::TickClock* clock);

  std::shared_ptr<base::SequencedTaskRunner> runner_;
  const base::TickClock* clock_;
  std::atomic<int64_t> connect_nanoseconds_;
  std::atomic<int64_t> read_nanoseconds_;
};

}

#endif
