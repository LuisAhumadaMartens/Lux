#include "penumbra_conformance/conformance.h"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "device.h"
#include "http_test_server.h"
#include "penumbra_conformance/port_harness.h"
#include "transport_port.h"

namespace penumbra::android::test {
namespace {

using conformance::Capability;
using conformance::HttpFixture;
using conformance::PortCase;
using conformance::PortHarness;
using desktop::test::HttpTestServer;
using desktop::test::SendHead;
using desktop::test::ServerConnection;
using desktop::test::ServerRequest;

class DeviceHarness final : public PortHarness {
 public:
  DeviceHarness(std::shared_ptr<ControlTaskRunner> control, HttpStackKind kind)
      : port_(std::move(control), MakeDeviceTransport(kind)) {}

  Port& UnderTest() override { return port_; }

  absl::StatusOr<std::string> ServeHttp(const HttpFixture& fixture) override {
    auto server = HttpTestServer::Start(false, [fixture = HttpFixture(fixture)](
                                                   ServerConnection& connection,
                                                   const ServerRequest&) {
      size_t length = 0;
      for (const std::string& chunk : fixture.chunks) {
        length += chunk.size();
      }
      if (!SendHead(
              connection, fixture.status,
              {{.name = "Content-Type", .value = "application/octet-stream"},
               {.name = "Content-Length", .value = absl::StrCat(length)}})) {
        return;
      }
      for (const std::string& chunk : fixture.chunks) {
        if (!connection.Open() || !connection.Write(chunk)) {
          return;
        }
      }
    });
    if (!server.ok()) {
      return server.status();
    }
    std::string url = absl::StrCat((*server)->BaseUrl(), "/fixture");
    if (fixture.unreachable) {
      (*server)->Stop();
    }
    servers_.push_back(std::move(*server));
    return url;
  }

 private:
  TransportPort port_;
  std::vector<std::unique_ptr<HttpTestServer>> servers_;
};

PortCase Case(std::string name, HttpStackKind kind) {
  return {.name = std::move(name),
          .factory =
              [kind](std::shared_ptr<ControlTaskRunner> control) {
                return std::make_unique<DeviceHarness>(std::move(control),
                                                       kind);
              },
          .capabilities = {Capability::kHttpFixture},
          .capability_query_budget = absl::Milliseconds(1)};
}

const std::vector<PortCase>& Cases() {
  static const std::vector<PortCase> cases = [] {
    std::vector<PortCase> built;
    for (const HttpStackKind kind : DeviceStacks()) {
      built.push_back(Case(kind == HttpStackKind::kHttpEngine
                               ? "android_http_engine"
                               : "android_url_connection",
                           kind));
    }
    return built;
  }();
  return cases;
}

}

using conformance::TransportConformance;

INSTANTIATE_TEST_SUITE_P(Android, TransportConformance,
                         ::testing::ValuesIn(Cases()),
                         conformance::PortCaseName);

}
