#include "penumbra/interface/default_port.h"

#include <memory>
#include <optional>
#include <string>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/apple_port.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port.h"

namespace penumbra {

absl::StatusOr<std::unique_ptr<Port>> CreateDefaultPort(
    bool headless, const std::optional<std::string>& ca_bundle_path,
    DisplayBox headless_display) {
  static_cast<void>(headless);
  static_cast<void>(headless_display);
  if (ca_bundle_path.has_value()) {
    return absl::InvalidArgumentError(
        "the system owns the certificate store on Apple platforms");
  }
  return apple::CreateApplePort();
}

}
