#ifndef TEST_PENUMBRA_ANDROID_FAKE_HTTP_STACK_H_
#define TEST_PENUMBRA_ANDROID_FAKE_HTTP_STACK_H_

#include <cstddef>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/http_stack.h"

namespace penumbra::android::test {

struct FakeExchangeState {
  StackRequest request;
  std::shared_ptr<StackExchangeEvents> events;
  bool cancelled = false;
  bool paused = false;
  int pauses = 0;
  int resumes = 0;
};

class FakeHttpStack final : public HttpStack {
 public:
  bool CleartextPermitted(std::string_view host) override;
  absl::StatusOr<std::unique_ptr<StackExchange>> Open(
      StackRequest request,
      std::shared_ptr<StackExchangeEvents> events) override;

  void ForbidCleartext(std::string host);
  void FailNextOpen(absl::Status status);
  [[nodiscard]] size_t Opened() const;
  [[nodiscard]] std::shared_ptr<FakeExchangeState> Exchange(size_t index) const;
  [[nodiscard]] std::vector<std::string> CleartextQueries() const;

 private:
  mutable std::mutex mutex_;
  std::set<std::string, std::less<>> forbidden_;
  std::vector<std::string> queries_;
  std::vector<std::shared_ptr<FakeExchangeState>> exchanges_;
  absl::Status next_open_;
};

}

#endif
