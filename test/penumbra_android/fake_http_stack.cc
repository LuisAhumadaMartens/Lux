#include "fake_http_stack.h"

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/http_stack.h"

namespace penumbra::android::test {
namespace {

class FakeExchange final : public StackExchange {
 public:
  explicit FakeExchange(std::shared_ptr<FakeExchangeState> state)
      : state_(std::move(state)) {}
  FakeExchange(const FakeExchange&) = delete;
  FakeExchange& operator=(const FakeExchange&) = delete;
  ~FakeExchange() override { state_->events.reset(); }

  void Cancel() override { state_->cancelled = true; }
  void Pause() override {
    state_->paused = true;
    ++state_->pauses;
  }
  void Resume() override {
    state_->paused = false;
    ++state_->resumes;
  }

 private:
  std::shared_ptr<FakeExchangeState> state_;
};

}

bool FakeHttpStack::CleartextPermitted(std::string_view host) {
  const std::scoped_lock lock(mutex_);
  queries_.emplace_back(host);
  return !forbidden_.contains(host);
}

absl::StatusOr<std::unique_ptr<StackExchange>> FakeHttpStack::Open(
    StackRequest request, std::shared_ptr<StackExchangeEvents> events) {
  const std::scoped_lock lock(mutex_);
  if (!next_open_.ok()) {
    return std::exchange(next_open_, absl::OkStatus());
  }
  auto state = std::make_shared<FakeExchangeState>();
  state->paused = request.paused;
  state->request = std::move(request);
  state->events = std::move(events);
  exchanges_.push_back(state);
  return std::make_unique<FakeExchange>(std::move(state));
}

void FakeHttpStack::ForbidCleartext(std::string host) {
  const std::scoped_lock lock(mutex_);
  forbidden_.insert(std::move(host));
}

void FakeHttpStack::FailNextOpen(absl::Status status) {
  const std::scoped_lock lock(mutex_);
  next_open_ = std::move(status);
}

size_t FakeHttpStack::Opened() const {
  const std::scoped_lock lock(mutex_);
  return exchanges_.size();
}

std::shared_ptr<FakeExchangeState> FakeHttpStack::Exchange(size_t index) const {
  const std::scoped_lock lock(mutex_);
  return exchanges_.at(index);
}

std::vector<std::string> FakeHttpStack::CleartextQueries() const {
  const std::scoped_lock lock(mutex_);
  return queries_;
}

}
