#include "penumbra/interface/default_port.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/apple_port.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/url_player.h"

namespace penumbra {

absl::StatusOr<std::unique_ptr<Port>> CreateDefaultPort(
    bool headless, const std::optional<std::string>& ca_bundle_path,
    DisplayBox headless_display, PortServices services) {
  static_cast<void>(headless);
  static_cast<void>(headless_display);
  if (ca_bundle_path.has_value()) {
    return absl::InvalidArgumentError(
        "the system owns the certificate store on Apple platforms");
  }
  apple::ApplePortOptions options;
  if (services.http_transport != nullptr) {
    options.transport = std::move(services.http_transport);
    options.url_player_provider = std::make_shared<UrlPlayerProvider>();
  }
  return apple::CreateApplePort(std::move(options));
}

}
