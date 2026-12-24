#ifndef TEST_PENUMBRA_ANDROID_TRANSPORT_PORT_H_
#define TEST_PENUMBRA_ANDROID_TRANSPORT_PORT_H_

#include <memory>
#include <utility>

#include "absl/status/statusor.h"
#include "fake_port.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::android::test {

class TransportPort final : public penumbra::test::FakePort {
 public:
  TransportPort(std::shared_ptr<ControlTaskRunner> control,
                std::shared_ptr<HttpTransport> transport)
      : FakePort(std::move(control)), transport_(std::move(transport)) {}

  absl::StatusOr<std::shared_ptr<HttpTransport>> GetHttpTransport() override {
    return transport_;
  }

 private:
  std::shared_ptr<HttpTransport> transport_;
};

}

#endif
