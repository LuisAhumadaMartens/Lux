#ifndef PENUMBRA_INTERFACE_DEFAULT_PORT_H_
#define PENUMBRA_INTERFACE_DEFAULT_PORT_H_

#include <memory>
#include <optional>
#include <string>

#include "absl/status/statusor.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/port.h"

namespace penumbra {

struct PortServices {
  std::shared_ptr<HttpTransport> http_transport;
};

[[nodiscard]] absl::StatusOr<std::unique_ptr<Port>> CreateDefaultPort(
    bool headless, const std::optional<std::string>& ca_bundle_path,
    DisplayBox headless_display = DisplayBox{},
    PortServices services = PortServices{});

}

#endif
