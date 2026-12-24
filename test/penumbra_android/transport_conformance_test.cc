#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "fake_http_stack.h"
#include "gtest/gtest.h"
#include "penumbra/android/android_http_transport.h"
#include "penumbra/android/http_stack.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra_conformance/conformance.h"
#include "penumbra_conformance/port_harness.h"
#include "transport_port.h"

namespace penumbra::android::test {
namespace {

using conformance::Capability;
using conformance::HttpFixture;
using conformance::PortCase;
using conformance::PortHarness;

class SteppedHarness final : public PortHarness {
 public:
  explicit SteppedHarness(std::shared_ptr<ControlTaskRunner> control)
      : stack_(std::make_shared<FakeHttpStack>()),
        port_(std::move(control), *AndroidHttpTransport::Create(stack_)) {}

  Port& UnderTest() override { return port_; }

  absl::StatusOr<std::string> ServeHttp(const HttpFixture& fixture) override {
    std::string url =
        absl::StrCat("http://fixture", fixtures_.size(), ".test/fixture");
    fixtures_.emplace(url, fixture);
    return url;
  }

  size_t StepTransport(size_t max_events) override {
    size_t delivered = 0;
    bool progressed = true;
    while (delivered < max_events && progressed) {
      progressed = false;
      for (size_t i = 0; i < stack_->Opened() && delivered < max_events; ++i) {
        if (Step(i)) {
          ++delivered;
          progressed = true;
        }
      }
    }
    return delivered;
  }

 private:
  bool Step(size_t index) {
    const std::shared_ptr<FakeExchangeState> state = stack_->Exchange(index);
    const std::shared_ptr<StackExchangeEvents> events = state->events;
    if (events == nullptr || state->cancelled || state->paused) {
      return false;
    }
    const HttpFixture& fixture = fixtures_.at(state->request.url);
    const size_t event = progress_[index]++;
    if (fixture.unreachable) {
      events->OnFailed(StackFailure::kOther, "connection refused");
    } else if (event == 0) {
      events->OnResponse({.status = fixture.status,
                          .headers = {},
                          .protocol = HttpProtocol::kHttp1_1,
                          .redirect_url = ""});
    } else if (event <= fixture.chunks.size()) {
      const std::string& chunk = fixture.chunks[event - 1];
      events->OnData(SharedBytes::Adopt({chunk.begin(), chunk.end()}));
    } else {
      events->OnFinished();
    }
    return true;
  }

  std::shared_ptr<FakeHttpStack> stack_;
  TransportPort port_;
  std::map<std::string, HttpFixture> fixtures_;
  std::map<size_t, size_t> progress_;
};

const std::vector<PortCase>& Cases() {
  static const std::vector<PortCase> cases = {
      {.name = "android_fake_stack",
       .factory =
           [](std::shared_ptr<ControlTaskRunner> control) {
             return std::make_unique<SteppedHarness>(std::move(control));
           },
       .capabilities = {Capability::kHttpFixture, Capability::kTransportStep},
       .capability_query_budget = absl::Milliseconds(1)}};
  return cases;
}

}

using conformance::TransportConformance;

INSTANTIATE_TEST_SUITE_P(Android, TransportConformance,
                         ::testing::ValuesIn(Cases()),
                         conformance::PortCaseName);

}
