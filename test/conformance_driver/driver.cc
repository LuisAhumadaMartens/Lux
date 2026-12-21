#include "lux_conformance/driver.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_port.h"
#include "fake_sample_source.h"
#include "fixture_source.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/task_runner.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/player_bridge.h"
#include "umbra/c_api/testing.h"
#include "umbra/pipeline/cmcd_options.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/source_router.h"
#include "umbra/player/text_track.h"
#include "umbra/settings/store.h"

namespace lux::conformance {
namespace {

using PostTaskFunction =
    std::function<void(std::function<void()>, std::chrono::microseconds)>;

constexpr size_t kBatchSamples = 3;
constexpr int kPrerollBatches = 2;
constexpr int kFinishRounds = 3;
constexpr double kLongestDurationMs = 86'400'000.0;

class TimerRunner final : public penumbra::ControlTaskRunner {
 public:
  TimerRunner(PostTaskFunction post_task,
              std::function<bool()> runs_on_sequence)
      : post_task_(std::move(post_task)),
        runs_on_sequence_(std::move(runs_on_sequence)) {}

  absl::Status PostTask(Task task, absl::Duration delay) override {
    auto shared = std::make_shared<Task>(std::move(task));
    if (delay <= absl::ZeroDuration()) {
      Forward(std::move(shared));
      return absl::OkStatus();
    }
    const std::scoped_lock lock(mutex_);
    timers_.push_back({.due = now_ + delay,
                       .sequence = next_sequence_++,
                       .task = std::move(shared)});
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return !runs_on_sequence_ || runs_on_sequence_();
  }

  [[nodiscard]] absl::Duration Now() const {
    const std::scoped_lock lock(mutex_);
    return now_;
  }

  [[nodiscard]] bool ReleaseNextUntil(absl::Duration limit) {
    std::shared_ptr<Task> task;
    {
      const std::scoped_lock lock(mutex_);
      const auto next = std::ranges::min_element(
          timers_, [](const Timer& left, const Timer& right) {
            return left.due != right.due ? left.due < right.due
                                         : left.sequence < right.sequence;
          });
      if (next == timers_.end() || next->due > limit) {
        now_ = std::max(now_, limit);
        return false;
      }
      now_ = std::max(now_, next->due);
      task = std::move(next->task);
      timers_.erase(next);
    }
    Forward(std::move(task));
    return true;
  }

 private:
  struct Timer {
    absl::Duration due;
    uint64_t sequence = 0;
    std::shared_ptr<Task> task;
  };

  void Forward(std::shared_ptr<Task> task) {
    post_task_([task = std::move(task)] { std::move (*task)(); },
               std::chrono::microseconds::zero());
  }

  PostTaskFunction post_task_;
  std::function<bool()> runs_on_sequence_;
  mutable std::mutex mutex_;
  absl::Duration now_ = absl::ZeroDuration();
  uint64_t next_sequence_ = 0;
  std::vector<Timer> timers_;
};

struct Driver {
  std::thread::id owner = std::this_thread::get_id();
  lux_handle player = 0;
  std::shared_ptr<TimerRunner> control;
  std::shared_ptr<penumbra::test::FakePort> port;
  std::shared_ptr<umbra::pipeline::test::SourceControl> source;
};

using DriverPtr = std::shared_ptr<Driver>;

struct Registry {
  std::mutex mutex;
  uint64_t next_id = 1;
  uint64_t pending = 0;
  std::map<uint64_t, DriverPtr> drivers;
};

Registry& GetRegistry() {
  static Registry registry;
  return registry;
}

DriverPtr Find(lux_conformance_driver id) {
  Registry& registry = GetRegistry();
  const std::scoped_lock lock(registry.mutex);
  const auto found = registry.drivers.find(id);
  return found == registry.drivers.end() ? nullptr : found->second;
}

std::unique_ptr<umbra::player::Player> CreatePlayer(
    const DriverPtr& driver, umbra::player::PlayerOptions options) {
  options.preroll_ms = 200;
  driver->control = std::make_shared<TimerRunner>(options.post_task,
                                                  options.runs_on_sequence);
  driver->port = std::make_shared<penumbra::test::FakePort>(driver->control);
  umbra::player::internal::PlayerDependencies dependencies;
  dependencies.port = driver->port;
  dependencies.factory = driver->port;
  dependencies.capabilities = driver->port;
  dependencies.fetch_batch_samples = kBatchSamples;
  dependencies.resolve_source =
      [weak = std::weak_ptr<Driver>(driver)](
          std::string_view, umbra::player::TextTrackList*,
          const umbra::player::internal::TextTrackRoutingOptions&,
          const std::vector<std::string>&, bool,
          const umbra::pipeline::CmcdOptions&, std::size_t,
          const std::optional<umbra::settings::Snapshot>&)
      -> std::unique_ptr<umbra::pipeline::SampleSource> {
    const auto locked = weak.lock();
    if (locked == nullptr || locked->source == nullptr) {
      return nullptr;
    }
    if (locked->source->closed) {
      auto replacement =
          std::make_shared<umbra::pipeline::test::SourceControl>();
      replacement->description = locked->source->description;
      locked->source = std::move(replacement);
    }
    return std::make_unique<umbra::pipeline::test::FakeSampleSource>(
        locked->source);
  };
  dependencies.load_text_track =
      [](const std::string&, size_t,
         const umbra::player::internal::TextPayloadCallback& done) {
        done(std::string("WEBVTT\n"));
      };
  auto player = umbra::player::internal::PlayerAccess::Create(
      std::move(options), driver->control, std::move(dependencies));
  if (player == nullptr) {
    return nullptr;
  }
  for (const auto& [key, value] : {std::pair<std::string_view, std::int64_t>{
                                       "buffer.forward_goal_ms", 1000},
                                   {"buffer.start_threshold_ms", 200},
                                   {"buffer.rebuffer_threshold_ms", 200}}) {
    if (player->settings().Set(key, value).has_value()) {
      return nullptr;
    }
  }
  return player;
}

int32_t Run(const DriverPtr& driver, std::function<void()> task) {
  if (!driver->control->PostTask(std::move(task), absl::ZeroDuration()).ok()) {
    return LUX_STATUS_UNSUPPORTED;
  }
  return umbra::c_api::internal::PumpPlayer(driver->player);
}

int32_t RunOnFake(const DriverPtr& driver,
                  std::function<bool(penumbra::test::FakePlayer&)> task) {
  const auto succeeded = std::make_shared<bool>(false);
  const int32_t status =
      Run(driver, [driver, succeeded, task = std::move(task)] {
        penumbra::test::FakePlayer* fake = driver->port->LatestPlayer();
        *succeeded = fake != nullptr && task(*fake);
      });
  if (status != LUX_STATUS_OK) {
    return status;
  }
  return *succeeded ? LUX_STATUS_OK : LUX_STATUS_UNSUPPORTED;
}

int32_t RequestBatches(const DriverPtr& driver, int rounds) {
  for (int round = 0; round < rounds; ++round) {
    const int32_t status =
        RunOnFake(driver, [](penumbra::test::FakePlayer& fake) {
          static_cast<void>(fake.RequestData(umbra::player::test::kVideoTrack,
                                             kBatchSamples));
          static_cast<void>(fake.RequestData(umbra::player::test::kAudioTrack,
                                             kBatchSamples));
          return true;
        });
    if (status != LUX_STATUS_OK) {
      return status;
    }
  }
  return LUX_STATUS_OK;
}

int32_t EmitState(const DriverPtr& driver, penumbra::PlayerState state) {
  return RunOnFake(driver, [state](penumbra::test::FakePlayer& fake) {
    return fake.EmitState(state).ok();
  });
}

int32_t DeliverQueued(const DriverPtr& driver) {
  return RunOnFake(driver, [driver](penumbra::test::FakePlayer& fake) {
    const std::vector<umbra::pipeline::test::SourceControl::Request> pending =
        std::move(driver->source->queued);
    driver->source->queued.clear();
    for (const auto& request : pending) {
      if (request.ticket == fake.Ticket()) {
        driver->source->Deliver(request);
      }
    }
    return true;
  });
}

bool IsDuration(double milliseconds) {
  return std::isfinite(milliseconds) && milliseconds >= 0.0 &&
         milliseconds <= kLongestDurationMs;
}

int32_t Advance(const DriverPtr& driver, double milliseconds) {
  const absl::Duration limit =
      driver->control->Now() +
      absl::Milliseconds(static_cast<int64_t>(milliseconds));
  while (driver->control->ReleaseNextUntil(limit)) {
    const int32_t status = umbra::c_api::internal::PumpPlayer(driver->player);
    if (status != LUX_STATUS_OK) {
      return status;
    }
  }
  return umbra::c_api::internal::PumpPlayer(driver->player);
}

int32_t Step(const DriverPtr& driver, std::string_view action,
             double argument) {
  if (action == "set_src" || action == "advance") {
    if (!IsDuration(argument)) {
      return LUX_STATUS_INVALID_ARGUMENT;
    }
    if (action == "advance") {
      return Advance(driver, argument);
    }
    driver->source = std::make_shared<umbra::pipeline::test::SourceControl>();
    driver->source->description = umbra::player::test::FixtureSourceDescription(
        static_cast<int64_t>(argument));
    return LUX_STATUS_OK;
  }
  if (action == "preroll") {
    const int32_t status = RequestBatches(driver, kPrerollBatches);
    return status != LUX_STATUS_OK
               ? status
               : EmitState(driver, penumbra::PlayerState::kReady);
  }
  if (action == "presenting") {
    return EmitState(driver, penumbra::PlayerState::kPresenting);
  }
  if (action == "finish_playback") {
    return RequestBatches(driver, kFinishRounds);
  }
  const bool delivers_source_callback =
      action == "open" || action == "fail_open" || action == "decode_error";
  if (!delivers_source_callback && action != "seek" &&
      action != "complete_seek") {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  if (driver->source == nullptr) {
    return LUX_STATUS_UNSUPPORTED;
  }
  if (delivers_source_callback &&
      (driver->source->sink == nullptr || driver->source->closed)) {
    return LUX_STATUS_UNSUPPORTED;
  }
  if (action == "open") {
    return Run(driver, [source = driver->source] { source->CompleteOpen(); });
  }
  if (action == "fail_open") {
    return Run(driver, [source = driver->source] {
      source->FailOpen(umbra::player::test::DetailFor(
          umbra::base::ErrorCode::kNetworkAccessDenied));
    });
  }
  if (action == "decode_error") {
    return Run(driver, [source = driver->source] {
      source->sink->OnSourceError(umbra::player::test::DetailFor(
          umbra::base::ErrorCode::kMediaCorrupt));
    });
  }
  if (action == "seek") {
    driver->source->Hold();
    return LUX_STATUS_OK;
  }
  const int32_t status = DeliverQueued(driver);
  return status != LUX_STATUS_OK
             ? status
             : EmitState(driver, penumbra::PlayerState::kReady);
}

}
}

extern "C" {

int32_t lux_conformance_driver_create(lux_conformance_driver* driver) {
  if (driver == nullptr) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  *driver = 0;
  lux::conformance::Registry& registry = lux::conformance::GetRegistry();
  const std::scoped_lock lock(registry.mutex);
  if (registry.pending != 0) {
    return LUX_STATUS_UNSUPPORTED;
  }
  auto created = std::make_shared<lux::conformance::Driver>();
  umbra::c_api::testing::SetPlayerCreator(
      [weak = std::weak_ptr<lux::conformance::Driver>(created)](
          umbra::player::PlayerOptions options)
          -> std::unique_ptr<umbra::player::Player> {
        const auto locked = weak.lock();
        if (locked == nullptr || locked->owner != std::this_thread::get_id()) {
          return umbra::player::Player::Create(std::move(options));
        }
        {
          lux::conformance::Registry& state = lux::conformance::GetRegistry();
          const std::scoped_lock state_lock(state.mutex);
          umbra::c_api::testing::SetPlayerCreator({});
          state.pending = 0;
        }
        return lux::conformance::CreatePlayer(locked, std::move(options));
      });
  *driver = registry.next_id++;
  registry.pending = *driver;
  registry.drivers.emplace(*driver, std::move(created));
  return LUX_STATUS_OK;
}

int32_t lux_conformance_driver_attach(lux_conformance_driver driver,
                                      uint64_t player) {
  const auto found = lux::conformance::Find(driver);
  if (found == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  if (found->owner != std::this_thread::get_id()) {
    return LUX_STATUS_WRONG_THREAD;
  }
  umbra::c_api::internal::PlayerBridge bridge;
  const int32_t status = umbra::c_api::internal::AcquirePlayer(player, &bridge);
  if (status != LUX_STATUS_OK) {
    return status;
  }
  if (found->port == nullptr || found->player != 0 ||
      umbra::player::internal::PlayerAccess::GetPort(*bridge.player) !=
          found->port) {
    return LUX_STATUS_UNSUPPORTED;
  }
  found->player = player;
  return LUX_STATUS_OK;
}

int32_t lux_conformance_driver_step(lux_conformance_driver driver,
                                    const char* action, size_t action_size,
                                    double argument) {
  const auto found = lux::conformance::Find(driver);
  if (found == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  if (action == nullptr) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  if (found->owner != std::this_thread::get_id()) {
    return LUX_STATUS_WRONG_THREAD;
  }
  if (found->player == 0) {
    return LUX_STATUS_UNSUPPORTED;
  }
  return lux::conformance::Step(found, std::string_view(action, action_size),
                                argument);
}

int32_t lux_conformance_driver_destroy(lux_conformance_driver driver) {
  lux::conformance::Registry& registry = lux::conformance::GetRegistry();
  const std::scoped_lock lock(registry.mutex);
  const auto found = registry.drivers.find(driver);
  if (found == registry.drivers.end()) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  if (found->second->owner != std::this_thread::get_id()) {
    return LUX_STATUS_WRONG_THREAD;
  }
  registry.drivers.erase(found);
  if (registry.pending == driver) {
    registry.pending = 0;
    umbra::c_api::testing::SetPlayerCreator({});
  }
  return LUX_STATUS_OK;
}
}
