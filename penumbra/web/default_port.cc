#include "penumbra/interface/default_port.h"

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/web/emscripten_frame_output.h"
#include "penumbra/web/emscripten_media_output.h"
#include "penumbra/web/fetch_http_transport.h"
#include "penumbra/web/port/web_port.h"

namespace penumbra {
namespace {

EM_JS(void, LogWebPortMessage, (const char* method, const char* message),
      { console[UTF8ToString(method)](UTF8ToString(message)); });

EM_JS(double, ReadDeviceMemoryGib, (), {
  const memory =
      Number(globalThis.navigator && globalThis.navigator.deviceMemory);
  return memory > 0 ? memory : 0;
});

}

absl::StatusOr<std::unique_ptr<Port>> CreateDefaultPort(
    bool headless, const std::optional<std::string>& ca_bundle_path,
    DisplayBox headless_display, PortServices services) {
  static_cast<void>(headless);
  static_cast<void>(headless_display);
  if (ca_bundle_path.has_value()) {
    return absl::InvalidArgumentError("the browser owns the certificate store");
  }
  std::shared_ptr<HttpTransport> transport = std::move(services.http_transport);
  if (transport == nullptr) {
    auto created = web::FetchHttpTransport::Create();
    if (!created.ok()) {
      return created.status();
    }
    transport = *std::move(created);
  }
  web::WebPortOptions options;
  options.output = web::ClaimEmscriptenMediaOutput();
  options.frame_output = web::ClaimEmscriptenFrameOutput();
  options.transport = std::move(transport);
  options.now = [] { return absl::Milliseconds(emscripten_get_now()); };
  options.log = [](LogLevel level, std::string_view message) {
    if (level < LogLevel::kInfo) {
      return;
    }
    const char* method = "info";
    if (level == LogLevel::kError) {
      method = "error";
    } else if (level == LogLevel::kWarning) {
      method = "warn";
    }
    LogWebPortMessage(method, std::string(message).c_str());
  };
  if (const double gib = ReadDeviceMemoryGib(); gib > 0) {
    options.device_memory.device_memory_gib = gib;
  }
  return web::CreateWebPort(std::move(options));
}

}
