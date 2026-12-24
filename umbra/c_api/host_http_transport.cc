#include "umbra/c_api/host_http_transport.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

namespace umbra::c_api::internal {

static_assert(static_cast<uint32_t>(penumbra::HttpMethod::kPost) ==
              LUX_HTTP_METHOD_POST);
static_assert(static_cast<uint32_t>(penumbra::RequestClass::kPrefetch) ==
              LUX_HTTP_REQUEST_PREFETCH);
static_assert(static_cast<uint32_t>(penumbra::RequestPriority::kHigh) ==
              LUX_HTTP_PRIORITY_HIGH);
static_assert(static_cast<uint32_t>(penumbra::HttpProtocol::kHttp3) ==
              LUX_HTTP_PROTOCOL_3);

class HostHttpTransport::Core {
 public:
  Core(const lux_http_transport& table, HostPostTask post_task)
      : post(std::move(post_task)) {
    host.struct_size = sizeof(host);
    host.user_data = table.user_data;
    host.start = table.start;
    host.cancel = table.cancel;
    host.pause = table.pause;
    host.resume = table.resume;
    if (table.struct_size >=
        offsetof(lux_http_transport, release) + sizeof(table.release)) {
      host.release = table.release;
    }
  }
  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;
  ~Core() {
    if (adopted && host.release != nullptr) {
      host.release(host.user_data);
    }
  }

  lux_http_transport host{};
  HostPostTask post;
  std::atomic<bool> adopted{false};
  std::atomic<int> delivering{0};
  std::atomic<penumbra::TlsPostQuantumMode> tls_mode{
      penumbra::TlsPostQuantumMode::kPrefer};
  std::mutex mutex;
  std::set<lux_http_handle> live;
  bool stopped = false;
};

namespace {

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()));
}

class Exchange;

struct Registry {
  std::mutex mutex;
  std::unordered_map<lux_http_handle, std::shared_ptr<Exchange>> exchanges;
  lux_http_handle next = 1;
};

Registry& GetRegistry() {
  static absl::NoDestructor<Registry> registry;
  return *registry;
}

std::shared_ptr<Exchange> Find(lux_http_handle handle) {
  Registry& registry = GetRegistry();
  const std::scoped_lock lock(registry.mutex);
  const auto found = registry.exchanges.find(handle);
  return found == registry.exchanges.end() ? nullptr : found->second;
}

class Exchange {
 public:
  Exchange(std::shared_ptr<HostHttpTransport::Core> core,
           penumbra::HttpRequest request,
           std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks)
      : core_(std::move(core)),
        request_(std::move(request)),
        callbacks_(std::move(callbacks)),
        request_start_(Now()) {}

  [[nodiscard]] lux_http_handle Id() const { return id_; }
  void SetId(lux_http_handle id) { id_ = id; }

  void Launch() {
    {
      const std::scoped_lock lock(state_mutex_);
      if (closed_) {
        return;
      }
      launched_ = true;
      request_start_ = Now();
    }
    std::vector<lux_http_header> headers;
    headers.reserve(request_.headers.size());
    for (const penumbra::HttpHeader& header : request_.headers) {
      headers.push_back({.name = header.name.data(),
                         .name_size = header.name.size(),
                         .value = header.value.data(),
                         .value_size = header.value.size()});
    }
    const std::optional<penumbra::ByteRange>& range = request_.range;
    const bool has_length = range.has_value() && range->length.has_value();
    const uint64_t range_offset = range.has_value() ? range->offset : 0;
    const uint64_t range_length =
        range.has_value() ? range->length.value_or(0) : 0;
    const lux_http_request description{
        .struct_size = sizeof(lux_http_request),
        .method = static_cast<uint32_t>(request_.method),
        .request_class = static_cast<uint32_t>(request_.request_class),
        .priority = static_cast<uint32_t>(request_.priority),
        .url = request_.url.data(),
        .url_size = request_.url.size(),
        .headers = headers.data(),
        .header_count = headers.size(),
        .body = request_.body.data(),
        .body_size = request_.body.size(),
        .range_offset = range_offset,
        .range_length = range_length,
        .has_range = static_cast<uint8_t>(range.has_value()),
        .has_range_length = static_cast<uint8_t>(has_length),
        .include_credentials =
            static_cast<uint8_t>(request_.include_credentials),
        .allow_https_downgrade =
            static_cast<uint8_t>(request_.redirects.allow_https_downgrade),
        .max_redirects =
            static_cast<uint32_t>(request_.redirects.max_redirects),
        .connect_timeout_ms = static_cast<uint32_t>(std::min<int64_t>(
            std::max<int64_t>(
                absl::ToInt64Milliseconds(request_.connect_timeout), 1),
            std::numeric_limits<uint32_t>::max()))};
    core_->host.start(core_->host.user_data, id_, &description);
    bool pause = false;
    {
      const std::scoped_lock lock(state_mutex_);
      pause = paused_ && !closed_;
    }
    if (pause) {
      core_->host.pause(core_->host.user_data, id_);
    }
  }

  void Cancel() {
    bool launched = false;
    std::shared_ptr<penumbra::HttpTransportCallbacks> released;
    if (!Close(&launched, &released)) {
      return;
    }
    if (launched) {
      core_->host.cancel(core_->host.user_data, id_);
    }
  }

  absl::Status SetPaused(bool paused) {
    bool forward = false;
    {
      const std::scoped_lock lock(state_mutex_);
      if (closed_) {
        return absl::FailedPreconditionError("the request has ended");
      }
      forward = launched_ && paused_ != paused;
      paused_ = paused;
    }
    if (forward) {
      (paused ? core_->host.pause : core_->host.resume)(core_->host.user_data,
                                                        id_);
    }
    return absl::OkStatus();
  }

  void Refuse(const absl::Status& error) {
    const std::scoped_lock order(delivery_mutex_);
    const Delivery delivery(*core_);
    bool launched = false;
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
    if (Close(&launched, &callbacks)) {
      static_cast<void>(callbacks->OnError(error));
    }
  }

  lux_status Respond(const lux_http_response& response) {
    const std::scoped_lock order(delivery_mutex_);
    const Delivery delivery(*core_);
    const auto callbacks = Callbacks();
    if (callbacks == nullptr) {
      return LUX_STATUS_INVALID_HANDLE;
    }
    if (responded_) {
      return LUX_STATUS_INVALID_ARGUMENT;
    }
    penumbra::HttpResponseHead head;
    head.status = static_cast<int>(response.status);
    head.protocol = static_cast<penumbra::HttpProtocol>(response.protocol);
    head.final_url =
        response.final_url_size == 0
            ? request_.url
            : std::string(response.final_url, response.final_url_size);
    head.headers.reserve(response.header_count);
    for (const lux_http_header& header :
         std::span(response.headers, response.header_count)) {
      head.headers.push_back(
          {.name = std::string(header.name, header.name_size),
           .value = header.value_size == 0
                        ? std::string()
                        : std::string(header.value, header.value_size)});
    }
    if (!request_.redirects.allow_https_downgrade &&
        absl::StartsWithIgnoreCase(request_.url, "https:") &&
        !absl::StartsWithIgnoreCase(head.final_url, "https:")) {
      Abort(absl::FailedPreconditionError(
          "redirect refused: an HTTPS request ended on another scheme"));
      return LUX_STATUS_INVALID_ARGUMENT;
    }
    responded_ = true;
    buffered_ = response.buffered != 0;
    status_ = head.status;
    protocol_ = head.protocol;
    final_url_ = head.final_url;
    response_start_ = Now();
    return Deliver(callbacks->OnResponse(std::move(head)));
  }

  lux_status Receive(const uint8_t* data, size_t size) {
    const std::scoped_lock order(delivery_mutex_);
    const Delivery delivery(*core_);
    const auto callbacks = Callbacks();
    if (callbacks == nullptr) {
      return LUX_STATUS_INVALID_HANDLE;
    }
    if (!responded_) {
      return LUX_STATUS_INVALID_ARGUMENT;
    }
    if (size == 0) {
      return LUX_STATUS_OK;
    }
    const absl::Duration arrival = Now();
    body_bytes_ += size;
    const std::span<const uint8_t> bytes(data, size);
    return Deliver(callbacks->OnChunk(
        {.data = penumbra::SharedBytes::Adopt(
             std::vector<uint8_t>(bytes.begin(), bytes.end())),
         .arrival_time = arrival}));
  }

  lux_status Finish() {
    const std::scoped_lock order(delivery_mutex_);
    const Delivery delivery(*core_);
    if (Callbacks() == nullptr) {
      return LUX_STATUS_INVALID_HANDLE;
    }
    if (!responded_) {
      return LUX_STATUS_INVALID_ARGUMENT;
    }
    bool launched = false;
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
    if (!Close(&launched, &callbacks)) {
      return LUX_STATUS_INVALID_HANDLE;
    }
    penumbra::HttpMetrics metrics;
    metrics.status = status_;
    metrics.protocol = protocol_;
    metrics.final_url = final_url_;
    metrics.request_start = request_start_;
    metrics.response_start = response_start_;
    metrics.completion = Now();
    metrics.body_bytes = body_bytes_;
    if (buffered_) {
      metrics.network_interval = penumbra::HttpNetworkInterval{
          .start = metrics.request_start, .end = metrics.completion};
    }
    static_cast<void>(callbacks->OnComplete(std::move(metrics)));
    return LUX_STATUS_OK;
  }

  lux_status Fail(const absl::Status& error) {
    const std::scoped_lock order(delivery_mutex_);
    const Delivery delivery(*core_);
    bool launched = false;
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
    if (!Close(&launched, &callbacks)) {
      return LUX_STATUS_INVALID_HANDLE;
    }
    static_cast<void>(callbacks->OnError(error));
    return LUX_STATUS_OK;
  }

 private:
  class Delivery {
   public:
    explicit Delivery(HostHttpTransport::Core& core) : core_(core) {
      ++core_.delivering;
    }
    Delivery(const Delivery&) = delete;
    Delivery& operator=(const Delivery&) = delete;
    ~Delivery() { --core_.delivering; }

   private:
    HostHttpTransport::Core& core_;
  };

  std::shared_ptr<penumbra::HttpTransportCallbacks> Callbacks() {
    const std::scoped_lock lock(state_mutex_);
    return callbacks_;
  }

  bool Close(bool* launched,
             std::shared_ptr<penumbra::HttpTransportCallbacks>* callbacks) {
    {
      const std::scoped_lock lock(state_mutex_);
      if (closed_) {
        return false;
      }
      closed_ = true;
      *launched = launched_;
      callbacks->swap(callbacks_);
    }
    {
      const std::scoped_lock lock(core_->mutex);
      core_->live.erase(id_);
    }
    Registry& registry = GetRegistry();
    const std::scoped_lock lock(registry.mutex);
    registry.exchanges.erase(id_);
    return true;
  }

  void Abort(const absl::Status& error) {
    bool launched = false;
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
    if (!Close(&launched, &callbacks)) {
      return;
    }
    core_->host.cancel(core_->host.user_data, id_);
    static_cast<void>(callbacks->OnError(error));
  }

  lux_status Deliver(const absl::Status& delivered) {
    if (delivered.ok()) {
      return LUX_STATUS_OK;
    }
    Abort(absl::AbortedError("the response could not be delivered"));
    return LUX_STATUS_INVALID_HANDLE;
  }

  const std::shared_ptr<HostHttpTransport::Core> core_;
  const penumbra::HttpRequest request_;
  lux_http_handle id_ = 0;

  std::mutex state_mutex_;
  std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks_;
  bool launched_ = false;
  bool closed_ = false;
  bool paused_ = false;

  std::recursive_mutex delivery_mutex_;
  bool responded_ = false;
  bool buffered_ = false;
  int status_ = 0;
  penumbra::HttpProtocol protocol_ = penumbra::HttpProtocol::kUnknown;
  std::string final_url_;
  absl::Duration request_start_;
  absl::Duration response_start_;
  uint64_t body_bytes_ = 0;
};

class HostRequest final : public penumbra::HttpRequestHandle {
 public:
  explicit HostRequest(std::shared_ptr<Exchange> exchange)
      : exchange_(std::move(exchange)) {}
  HostRequest(const HostRequest&) = delete;
  HostRequest& operator=(const HostRequest&) = delete;
  ~HostRequest() override { exchange_->Cancel(); }

  void Cancel() override { exchange_->Cancel(); }
  absl::Status Pause() override { return exchange_->SetPaused(true); }
  absl::Status Resume() override { return exchange_->SetPaused(false); }

 private:
  std::shared_ptr<Exchange> exchange_;
};

bool ValidText(const char* data, size_t size) {
  return data != nullptr || size == 0;
}

bool ValidResponse(const lux_http_response* response) {
  if (response == nullptr ||
      response->struct_size < sizeof(lux_http_response) ||
      response->status < 200 || response->status > 999 ||
      response->protocol > LUX_HTTP_PROTOCOL_3 || response->buffered > 1 ||
      !ValidText(response->final_url, response->final_url_size) ||
      (response->headers == nullptr && response->header_count != 0)) {
    return false;
  }
  return std::ranges::all_of(
      std::span(response->headers, response->header_count),
      [](const lux_http_header& header) {
        return header.name != nullptr && header.name_size != 0 &&
               ValidText(header.value, header.value_size);
      });
}

std::optional<absl::Status> FailureStatus(uint32_t failure) {
  switch (failure) {
    case LUX_HTTP_FAILURE_CONNECTION:
      return absl::UnavailableError("the connection failed");
    case LUX_HTTP_FAILURE_TIMEOUT:
      return absl::DeadlineExceededError("the request timed out");
    case LUX_HTTP_FAILURE_TLS:
      return absl::UnauthenticatedError("TLS: the handshake failed");
    case LUX_HTTP_FAILURE_REDIRECT:
      return absl::FailedPreconditionError("redirect refused");
    case LUX_HTTP_FAILURE_INVALID_REQUEST:
      return absl::InvalidArgumentError("the request is not supported");
    default:
      return std::nullopt;
  }
}

}

bool IsValidHostHttpTransport(const lux_http_transport& table) {
  return table.struct_size >= offsetof(lux_http_transport, release) &&
         table.start != nullptr && table.cancel != nullptr &&
         table.pause != nullptr && table.resume != nullptr;
}

HostHttpTransport::HostHttpTransport(const lux_http_transport& table,
                                     HostPostTask post)
    : core_(std::make_shared<Core>(table, std::move(post))) {}

HostHttpTransport::~HostHttpTransport() { static_cast<void>(Stop()); }

void HostHttpTransport::AdoptUserData() { core_->adopted = true; }

void HostHttpTransport::SetTlsPostQuantumMode(
    penumbra::TlsPostQuantumMode mode) {
  core_->tls_mode = mode;
}

absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>>
HostHttpTransport::Start(
    penumbra::HttpRequest request,
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) {
  if (request.url.empty() || callbacks == nullptr ||
      request.connect_timeout <= absl::ZeroDuration() ||
      request.redirects.max_redirects < 0 ||
      (!request.body.empty() &&
       request.method != penumbra::HttpMethod::kPost)) {
    return absl::InvalidArgumentError("invalid HTTP request");
  }
  auto exchange = std::make_shared<Exchange>(core_, std::move(request),
                                             std::move(callbacks));
  {
    const std::scoped_lock lock(core_->mutex);
    if (core_->stopped) {
      return absl::FailedPreconditionError("the transport is stopped");
    }
    Registry& registry = GetRegistry();
    const std::scoped_lock registry_lock(registry.mutex);
    exchange->SetId(registry.next++);
    registry.exchanges.emplace(exchange->Id(), exchange);
    core_->live.insert(exchange->Id());
  }
  if (core_->tls_mode == penumbra::TlsPostQuantumMode::kRequire) {
    core_->post(
        [exchange] {
          absl::Status error = absl::FailedPreconditionError(
              "TLS post-quantum key exchange is required: an application "
              "HTTP transport cannot prove it");
          error.SetPayload(penumbra::kTlsPostQuantumRequiredPayload,
                           absl::Cord());
          exchange->Refuse(error);
        },
        std::chrono::microseconds::zero());
  } else {
    core_->post([exchange] { exchange->Launch(); },
                std::chrono::microseconds::zero());
  }
  return std::make_unique<HostRequest>(std::move(exchange));
}

absl::Status HostHttpTransport::Stop() {
  std::vector<lux_http_handle> live;
  {
    const std::scoped_lock lock(core_->mutex);
    core_->stopped = true;
    live.assign(core_->live.begin(), core_->live.end());
  }
  for (const lux_http_handle handle : live) {
    if (const auto exchange = Find(handle); exchange != nullptr) {
      exchange->Cancel();
    }
  }
  if (core_->delivering != 0) {
    return absl::UnavailableError("a response is still being delivered");
  }
  return absl::OkStatus();
}

}

extern "C" {

lux_status lux_http_request_respond(lux_http_handle request,
                                    const lux_http_response* response) {
  const auto exchange = umbra::c_api::internal::Find(request);
  if (exchange == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  if (!umbra::c_api::internal::ValidResponse(response)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  return exchange->Respond(*response);
}

lux_status lux_http_request_receive(lux_http_handle request,
                                    const uint8_t* data, size_t size) {
  const auto exchange = umbra::c_api::internal::Find(request);
  if (exchange == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  if (data == nullptr && size != 0) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  return exchange->Receive(data, size);
}

lux_status lux_http_request_finish(lux_http_handle request) {
  const auto exchange = umbra::c_api::internal::Find(request);
  if (exchange == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  return exchange->Finish();
}

lux_status lux_http_request_fail(lux_http_handle request, uint32_t failure) {
  const auto exchange = umbra::c_api::internal::Find(request);
  if (exchange == nullptr) {
    return LUX_STATUS_INVALID_HANDLE;
  }
  const auto error = umbra::c_api::internal::FailureStatus(failure);
  if (!error.has_value()) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  return exchange->Fail(*error);
}
}
