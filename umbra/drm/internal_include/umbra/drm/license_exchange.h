#ifndef UMBRA_DRM_LICENSE_EXCHANGE_H_
#define UMBRA_DRM_LICENSE_EXCHANGE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/drm/drm.h"
#include "umbra/fetch/backoff.h"
#include "umbra/settings/store.h"

namespace umbra::drm {

struct LicenseRequest {
  MessageType type = MessageType::kLicenseRequest;
  std::string url;
  std::vector<penumbra::HttpHeader> headers;
  std::string body;
};

using LicenseRequestFilter = std::function<void(
    LicenseRequest, std::function<void(absl::StatusOr<LicenseRequest>)>)>;
using LicenseResponseFilter = std::function<void(
    std::vector<uint8_t>,
    std::function<void(absl::StatusOr<std::vector<uint8_t>>)>)>;

struct LicenseExchangeConfig {
  std::string server_url;
  std::vector<penumbra::HttpHeader> headers;
  std::string body_template;
  std::string response_json_path;
  absl::Duration timeout = absl::Seconds(10);
  fetch::BackoffPolicy backoff;
  LicenseRequestFilter request_filter;
  LicenseResponseFilter response_filter;
};

struct LicenseResult {
  std::vector<uint8_t> license;
  std::optional<base::ErrorDetail> error;

  [[nodiscard]] bool Succeeded() const { return !error.has_value(); }
};

using LicenseCallback = std::function<void(LicenseResult)>;

[[nodiscard]] LicenseExchangeConfig ResolveLicenseExchangeConfig(
    const settings::Snapshot& snapshot, std::string_view key_system);

namespace internal {
struct LicenseExchangeState;
}

class LicenseExchange {
 public:
  LicenseExchange(std::shared_ptr<penumbra::HttpTransport> transport,
                  std::shared_ptr<base::SequencedTaskRunner> runner,
                  LicenseExchangeConfig config,
                  std::shared_ptr<fetch::JitterSource> jitter);
  ~LicenseExchange();
  LicenseExchange(const LicenseExchange&) = delete;
  LicenseExchange& operator=(const LicenseExchange&) = delete;

  void Exchange(MessageEvent message, LicenseCallback done);
  void Attach(MediaKeySession session, CompletionCallback updated);

 private:
  std::shared_ptr<internal::LicenseExchangeState> state_;
};

}

#endif
