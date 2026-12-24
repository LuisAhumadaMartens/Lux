#ifndef UMBRA_C_API_HOST_HTTP_TRANSPORT_H_
#define UMBRA_C_API_HOST_HTTP_TRANSPORT_H_

#include <chrono>
#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/c_api/c_api.h"

namespace umbra::c_api::internal {

using HostPostTask = std::function<void(std::function<void()> task,
                                        std::chrono::microseconds delay)>;

[[nodiscard]] bool IsValidHostHttpTransport(const lux_http_transport& table);

class HostHttpTransport final : public penumbra::HttpTransport {
 public:
  class Core;

  HostHttpTransport(const lux_http_transport& table, HostPostTask post);
  HostHttpTransport(const HostHttpTransport&) = delete;
  HostHttpTransport& operator=(const HostHttpTransport&) = delete;
  ~HostHttpTransport() override;

  void AdoptUserData();

  void SetTlsPostQuantumMode(penumbra::TlsPostQuantumMode mode) override;
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override;
  absl::Status Stop() override;

 private:
  std::shared_ptr<Core> core_;
};

}

#endif
