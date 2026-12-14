#include "umbra/source/idle_read_guard.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::source {

namespace {

bool IsHttpUrl(std::string_view url) {
  return absl::StartsWithIgnoreCase(url, "http://") ||
         absl::StartsWithIgnoreCase(url, "https://");
}

bool ServesHttp(const penumbra::ByteStreamProvider& provider) {
  const std::vector<std::string> schemes = provider.Schemes();
  return std::ranges::any_of(schemes, [](const std::string& scheme) {
    return absl::EqualsIgnoreCase(scheme, "http") ||
           absl::EqualsIgnoreCase(scheme, "https");
  });
}

class IdleReadWatch final : public std::enable_shared_from_this<IdleReadWatch> {
 public:
  using Expire = std::function<void(absl::Status)>;

  IdleReadWatch(std::shared_ptr<IdleReadGuard> guard,
                absl::Duration first_allowance, absl::Duration read_allowance)
      : guard_(std::move(guard)),
        first_allowance_(first_allowance),
        read_allowance_(read_allowance),
        last_activity_nanoseconds_(NowNanoseconds()) {}

  IdleReadWatch(const IdleReadWatch&) = delete;
  IdleReadWatch& operator=(const IdleReadWatch&) = delete;
  ~IdleReadWatch() = default;

  void Start(Expire expire) {
    if (finished_.load()) {
      return;
    }
    expire_ = std::move(expire);
    Arm(Allowance());
  }

  void Touch() {
    last_activity_nanoseconds_.store(NowNanoseconds());
    if (responded_.exchange(true)) {
      return;
    }
    const std::weak_ptr<IdleReadWatch> weak = weak_from_this();
    static_cast<void>(guard_->Runner()->PostTask([weak] {
      if (const std::shared_ptr<IdleReadWatch> self = weak.lock()) {
        self->Shorten();
      }
    }));
  }

  void Finish() { finished_.store(true); }

  void Dismiss() {
    finished_.store(true);
    expire_ = nullptr;
  }

  void Pause() { paused_ = true; }

  void Resume() {
    if (!paused_) {
      return;
    }
    paused_ = false;
    last_activity_nanoseconds_.store(NowNanoseconds());
    if (!armed_ && !finished_.load()) {
      Arm(Allowance());
    }
  }

 private:
  [[nodiscard]] int64_t NowNanoseconds() const {
    return absl::ToInt64Nanoseconds(guard_->Clock().NowTicks().SinceOrigin());
  }

  [[nodiscard]] absl::Duration Allowance() const {
    return responded_.load() ? read_allowance_ : first_allowance_;
  }

  void Shorten() {
    if (armed_ && !finished_.load() && !paused_) {
      Arm(Allowance());
    }
  }

  void Arm(absl::Duration delay) {
    armed_ = true;
    const uint64_t generation = ++generation_;
    const std::weak_ptr<IdleReadWatch> weak = weak_from_this();
    static_cast<void>(guard_->Runner()->PostDelayedTask(
        [weak, generation] {
          if (const std::shared_ptr<IdleReadWatch> self = weak.lock()) {
            self->HandleTimer(generation);
          }
        },
        delay));
  }

  void HandleTimer(uint64_t generation) {
    if (generation != generation_) {
      return;
    }
    armed_ = false;
    if (finished_.load() || paused_) {
      return;
    }
    const absl::Duration allowance = Allowance();
    const absl::Duration idle =
        absl::Nanoseconds(NowNanoseconds() - last_activity_nanoseconds_.load());
    if (idle < allowance) {
      Arm(allowance - idle);
      return;
    }
    finished_.store(true);
    const Expire expire = std::exchange(expire_, nullptr);
    if (expire) {
      expire(absl::DeadlineExceededError(
          absl::StrCat("no data arrived for ",
                       absl::ToInt64Milliseconds(allowance), " ms")));
    }
  }

  std::shared_ptr<IdleReadGuard> guard_;
  absl::Duration first_allowance_;
  absl::Duration read_allowance_;
  Expire expire_;
  std::atomic<int64_t> last_activity_nanoseconds_;
  std::atomic<bool> responded_ = false;
  std::atomic<bool> finished_ = false;
  uint64_t generation_ = 0;
  bool paused_ = false;
  bool armed_ = false;
};

class TerminalGate final {
 public:
  explicit TerminalGate(std::shared_ptr<IdleReadWatch> watch)
      : watch_(std::move(watch)) {}

  template <typename Forward>
  absl::Status Progress(Forward forward) {
    const std::scoped_lock lock(mutex_);
    if (terminal_) {
      return absl::OkStatus();
    }
    watch_->Touch();
    return forward();
  }

  template <typename Forward>
  absl::Status End(Forward forward) {
    const std::scoped_lock lock(mutex_);
    if (terminal_) {
      return absl::OkStatus();
    }
    terminal_ = true;
    watch_->Finish();
    return forward();
  }

 private:
  std::shared_ptr<IdleReadWatch> watch_;
  std::mutex mutex_;
  bool terminal_ = false;
};

template <typename Control>
class GuardedControl final : public Control {
 public:
  GuardedControl(std::unique_ptr<Control> inner,
                 std::shared_ptr<IdleReadWatch> watch)
      : inner_(std::move(inner)), watch_(std::move(watch)) {}

  GuardedControl(const GuardedControl&) = delete;
  GuardedControl& operator=(const GuardedControl&) = delete;
  ~GuardedControl() override { watch_->Dismiss(); }

  void Cancel() override {
    watch_->Dismiss();
    inner_->Cancel();
  }

  absl::Status Pause() override {
    const absl::Status status = inner_->Pause();
    if (status.ok()) {
      watch_->Pause();
    }
    return status;
  }

  absl::Status Resume() override {
    const absl::Status status = inner_->Resume();
    if (status.ok()) {
      watch_->Resume();
    }
    return status;
  }

  template <typename Callbacks>
  void Watch(std::shared_ptr<Callbacks> callbacks) {
    watch_->Start([inner = inner_.get(),
                   callbacks = std::move(callbacks)](absl::Status error) {
      inner->Cancel();
      static_cast<void>(callbacks->OnError(std::move(error)));
    });
  }

 private:
  std::unique_ptr<Control> inner_;
  std::shared_ptr<IdleReadWatch> watch_;
};

class GuardedTransportCallbacks final
    : public penumbra::HttpTransportCallbacks {
 public:
  GuardedTransportCallbacks(
      std::shared_ptr<penumbra::HttpTransportCallbacks> inner,
      std::shared_ptr<IdleReadWatch> watch)
      : inner_(std::move(inner)), gate_(std::move(watch)) {}

  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    return gate_.Progress([&] { return inner_->OnResponse(std::move(head)); });
  }

  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    return gate_.Progress([&] { return inner_->OnChunk(std::move(chunk)); });
  }

  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    return gate_.End([&] { return inner_->OnComplete(std::move(metrics)); });
  }

  absl::Status OnError(absl::Status error) override {
    return gate_.End([&] { return inner_->OnError(std::move(error)); });
  }

 private:
  std::shared_ptr<penumbra::HttpTransportCallbacks> inner_;
  TerminalGate gate_;
};

class GuardedStreamCallbacks final : public penumbra::ByteStreamCallbacks {
 public:
  GuardedStreamCallbacks(std::shared_ptr<penumbra::ByteStreamCallbacks> inner,
                         std::shared_ptr<IdleReadWatch> watch)
      : inner_(std::move(inner)), gate_(std::move(watch)) {}

  absl::Status OnOpen(penumbra::ByteStreamInfo info) override {
    return gate_.Progress([&] { return inner_->OnOpen(std::move(info)); });
  }

  absl::Status OnData(penumbra::ByteStreamChunk chunk) override {
    return gate_.Progress([&] { return inner_->OnData(std::move(chunk)); });
  }

  absl::Status OnEnd() override {
    return gate_.End([&] { return inner_->OnEnd(); });
  }

  absl::Status OnError(absl::Status error) override {
    return gate_.End([&] { return inner_->OnError(std::move(error)); });
  }

 private:
  std::shared_ptr<penumbra::ByteStreamCallbacks> inner_;
  TerminalGate gate_;
};

class GuardedHttpTransport final : public penumbra::HttpTransport {
 public:
  GuardedHttpTransport(std::shared_ptr<IdleReadGuard> guard,
                       std::shared_ptr<penumbra::HttpTransport> inner)
      : guard_(std::move(guard)), inner_(std::move(inner)) {}

  void SetTlsPostQuantumMode(penumbra::TlsPostQuantumMode mode) override {
    inner_->SetTlsPostQuantumMode(mode);
  }

  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    if (callbacks == nullptr) {
      return inner_->Start(std::move(request), nullptr);
    }
    const IdleReadTimeouts timeouts = guard_->Timeouts();
    if (request.connect_timeout <= absl::ZeroDuration()) {
      request.connect_timeout = timeouts.connect;
    }
    auto watch = std::make_shared<IdleReadWatch>(
        guard_, request.connect_timeout + timeouts.read, timeouts.read);
    auto guarded = std::make_shared<GuardedTransportCallbacks>(
        std::move(callbacks), watch);
    absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> handle =
        inner_->Start(std::move(request), guarded);
    if (!handle.ok()) {
      return handle.status();
    }
    auto control =
        std::make_unique<GuardedControl<penumbra::HttpRequestHandle>>(
            *std::move(handle), std::move(watch));
    control->Watch(std::move(guarded));
    return std::unique_ptr<penumbra::HttpRequestHandle>(std::move(control));
  }

  absl::Status Stop() override { return inner_->Stop(); }

 private:
  std::shared_ptr<IdleReadGuard> guard_;
  std::shared_ptr<penumbra::HttpTransport> inner_;
};

class GuardedByteStreamProvider final : public penumbra::ByteStreamProvider {
 public:
  GuardedByteStreamProvider(std::shared_ptr<IdleReadGuard> guard,
                            std::shared_ptr<penumbra::ByteStreamProvider> inner)
      : guard_(std::move(guard)), inner_(std::move(inner)) {}

  [[nodiscard]] std::vector<std::string> Schemes() const override {
    return inner_->Schemes();
  }

  absl::StatusOr<std::unique_ptr<penumbra::ByteStream>> Open(
      penumbra::ByteStreamRequest request,
      std::shared_ptr<penumbra::ByteStreamCallbacks> callbacks) override {
    if (callbacks == nullptr || !IsHttpUrl(request.url)) {
      return inner_->Open(std::move(request), std::move(callbacks));
    }
    const IdleReadTimeouts timeouts = guard_->Timeouts();
    if (request.connect_timeout <= absl::ZeroDuration()) {
      request.connect_timeout = timeouts.connect;
    }
    auto watch = std::make_shared<IdleReadWatch>(
        guard_, request.connect_timeout + timeouts.read, timeouts.read);
    auto guarded =
        std::make_shared<GuardedStreamCallbacks>(std::move(callbacks), watch);
    absl::StatusOr<std::unique_ptr<penumbra::ByteStream>> stream =
        inner_->Open(std::move(request), guarded);
    if (!stream.ok()) {
      return stream.status();
    }
    auto control = std::make_unique<GuardedControl<penumbra::ByteStream>>(
        *std::move(stream), std::move(watch));
    control->Watch(std::move(guarded));
    return std::unique_ptr<penumbra::ByteStream>(std::move(control));
  }

  void ListSiblingFileUrls(
      const std::string& url,
      const SiblingFileListCallback& callback) const override {
    inner_->ListSiblingFileUrls(url, callback);
  }

 private:
  std::shared_ptr<IdleReadGuard> guard_;
  std::shared_ptr<penumbra::ByteStreamProvider> inner_;
};

}

IdleReadTimeouts IdleReadTimeoutsFromSettings(
    const settings::Snapshot& snapshot) {
  return {.connect = snapshot.Get(settings::kNetworkHttpConnectTimeoutMs),
          .read = snapshot.Get(settings::kNetworkHttpReadTimeoutMs)};
}

absl::StatusOr<std::shared_ptr<IdleReadGuard>> IdleReadGuard::Create(
    std::shared_ptr<base::SequencedTaskRunner> runner,
    IdleReadTimeouts timeouts, const base::TickClock* clock) {
  if (runner == nullptr) {
    return absl::InvalidArgumentError("a task runner is required");
  }
  if (timeouts.connect <= absl::ZeroDuration() ||
      timeouts.read <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError("timeouts must be positive");
  }
  return std::shared_ptr<IdleReadGuard>(new IdleReadGuard(
      std::move(runner), timeouts,
      clock == nullptr ? &base::GetDefaultTickClock() : clock));
}

IdleReadGuard::IdleReadGuard(std::shared_ptr<base::SequencedTaskRunner> runner,
                             IdleReadTimeouts timeouts,
                             const base::TickClock* clock)
    : runner_(std::move(runner)),
      clock_(clock),
      connect_nanoseconds_(absl::ToInt64Nanoseconds(timeouts.connect)),
      read_nanoseconds_(absl::ToInt64Nanoseconds(timeouts.read)) {}

absl::Status IdleReadGuard::SetTimeouts(IdleReadTimeouts timeouts) {
  if (timeouts.connect <= absl::ZeroDuration() ||
      timeouts.read <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError("timeouts must be positive");
  }
  connect_nanoseconds_.store(absl::ToInt64Nanoseconds(timeouts.connect));
  read_nanoseconds_.store(absl::ToInt64Nanoseconds(timeouts.read));
  return absl::OkStatus();
}

IdleReadTimeouts IdleReadGuard::Timeouts() const {
  return {.connect = absl::Nanoseconds(connect_nanoseconds_.load()),
          .read = absl::Nanoseconds(read_nanoseconds_.load())};
}

std::shared_ptr<penumbra::HttpTransport> IdleReadGuard::Wrap(
    std::shared_ptr<penumbra::HttpTransport> transport) {
  if (transport == nullptr) {
    return nullptr;
  }
  return std::make_shared<GuardedHttpTransport>(shared_from_this(),
                                                std::move(transport));
}

std::shared_ptr<penumbra::ByteStreamProvider> IdleReadGuard::Wrap(
    std::shared_ptr<penumbra::ByteStreamProvider> provider) {
  if (provider == nullptr || !ServesHttp(*provider)) {
    return provider;
  }
  return std::make_shared<GuardedByteStreamProvider>(shared_from_this(),
                                                     std::move(provider));
}

}
