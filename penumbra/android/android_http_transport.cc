#include "penumbra/android/android_http_transport.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/android/http_stack.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"

namespace penumbra::android {
namespace {

constexpr int kMaxPort = 65535;

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()));
}

struct Url {
  std::string scheme;
  std::string host;
  int port = 0;
};

std::optional<Url> ParseUrl(std::string_view text) {
  if (std::ranges::any_of(text, [](char c) {
        return absl::ascii_isspace(static_cast<unsigned char>(c)) ||
               absl::ascii_iscntrl(static_cast<unsigned char>(c));
      })) {
    return std::nullopt;
  }
  const size_t scheme_end = text.find("://");
  if (scheme_end == std::string_view::npos) {
    return std::nullopt;
  }
  Url url;
  url.scheme = absl::AsciiStrToLower(text.substr(0, scheme_end));
  if (url.scheme != "http" && url.scheme != "https") {
    return std::nullopt;
  }
  std::string_view authority = text.substr(scheme_end + 3);
  authority = authority.substr(0, authority.find_first_of("/?#"));
  if (authority.find('\\') != std::string_view::npos) {
    return std::nullopt;
  }
  if (const size_t at = authority.rfind('@'); at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  std::string_view port;
  if (authority.starts_with('[')) {
    const size_t close = authority.find(']');
    if (close == std::string_view::npos) {
      return std::nullopt;
    }
    url.host = absl::AsciiStrToLower(authority.substr(1, close - 1));
    const std::string_view rest = authority.substr(close + 1);
    if (!rest.empty() && !rest.starts_with(':')) {
      return std::nullopt;
    }
    port = rest.empty() ? rest : rest.substr(1);
  } else {
    const size_t colon = authority.find(':');
    url.host = absl::AsciiStrToLower(authority.substr(0, colon));
    if (colon != std::string_view::npos) {
      port = authority.substr(colon + 1);
    }
  }
  if (url.host.empty()) {
    return std::nullopt;
  }
  url.port = url.scheme == "https" ? 443 : 80;
  if (!port.empty() &&
      (!std::ranges::all_of(port,
                            [](char c) {
                              return absl::ascii_isdigit(
                                  static_cast<unsigned char>(c));
                            }) ||
       !absl::SimpleAtoi(port, &url.port) || url.port > kMaxPort)) {
    return std::nullopt;
  }
  return url;
}

bool SameOrigin(const Url& a, const Url& b) {
  return a.scheme == b.scheme && a.host == b.host && a.port == b.port;
}

bool ValidHeader(const HttpHeader& header) {
  constexpr std::string_view kForbidden("\r\n\0", 3);
  return !header.name.empty() &&
         header.name.find_first_of(kForbidden) == std::string::npos &&
         header.name.find(':') == std::string::npos &&
         header.value.find_first_of(kForbidden) == std::string::npos;
}

bool HasHeader(const std::vector<HttpHeader>& headers, std::string_view name) {
  return std::ranges::any_of(headers, [name](const HttpHeader& header) {
    return absl::EqualsIgnoreCase(header.name, name);
  });
}

void RemoveHeader(std::vector<HttpHeader>& headers, std::string_view name) {
  std::erase_if(headers, [name](const HttpHeader& header) {
    return absl::EqualsIgnoreCase(header.name, name);
  });
}

bool IsRedirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 ||
         status == 308;
}

absl::Status CleartextError(const Url& url) {
  return absl::PermissionDeniedError(absl::StrCat(
      "cleartext HTTP to ", url.host,
      " is not permitted by the app's network security configuration"));
}

absl::Status StatusFrom(StackFailure failure, std::string_view detail) {
  switch (failure) {
    case StackFailure::kTimeout:
      return absl::DeadlineExceededError(
          absl::StrCat("Android HTTP request timed out: ", detail));
    case StackFailure::kTls:
      return absl::UnauthenticatedError(absl::StrCat("TLS: ", detail));
    case StackFailure::kOther:
      break;
  }
  return absl::UnavailableError(
      absl::StrCat("Android HTTP request failed: ", detail));
}

struct Transfer {
  std::shared_ptr<HttpTransportCallbacks> callbacks;
  RedirectPolicy redirect_policy;
  RequestPriority priority = RequestPriority::kNormal;
  absl::Duration connect_timeout;
  absl::Duration request_start;

  std::mutex mutex;
  HttpMethod method = HttpMethod::kGet;
  std::string url;
  std::vector<HttpHeader> headers;
  SharedBytes body;
  std::shared_ptr<StackExchange> exchange;
  uint64_t hop = 0;
  int redirects = 0;
  bool paused = false;
  bool cancelled = false;
  bool finished = false;
  bool head_delivered = false;
  int status = 0;
  HttpProtocol protocol = HttpProtocol::kUnknown;
  absl::Duration response_start;
  uint64_t body_bytes = 0;

  [[nodiscard]] bool Stale(uint64_t event_hop) const {
    return event_hop != hop || cancelled || finished;
  }
};

void CancelTransfer(Transfer& transfer) {
  std::shared_ptr<StackExchange> exchange;
  {
    const std::scoped_lock lock(transfer.mutex);
    if (transfer.cancelled || transfer.finished) {
      return;
    }
    transfer.cancelled = true;
    exchange = std::move(transfer.exchange);
  }
  if (exchange != nullptr) {
    exchange->Cancel();
  }
}

}

class AndroidHttpTransport::Core
    : public std::enable_shared_from_this<AndroidHttpTransport::Core> {
 public:
  explicit Core(std::shared_ptr<HttpStack> stack) : stack_(std::move(stack)) {}

  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request, std::shared_ptr<HttpTransportCallbacks> callbacks);
  absl::Status Stop();

  void Response(const std::shared_ptr<Transfer>& transfer, uint64_t hop,
                StackResponse response);
  void Data(Transfer& transfer, uint64_t hop, SharedBytes data);
  void Finished(Transfer& transfer, uint64_t hop);
  void Failed(Transfer& transfer, uint64_t hop, absl::Status error);

 private:
  absl::Status Open(const std::shared_ptr<Transfer>& transfer, uint64_t hop);
  void Redirect(const std::shared_ptr<Transfer>& transfer, uint64_t hop,
                const StackResponse& response);

  template <typename Call>
  void Deliver(Transfer& transfer, Call call) {
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_) {
        return;
      }
      ++callbacks_in_flight_;
    }
    const absl::Status status = call(*transfer.callbacks);
    {
      const std::scoped_lock lock(mutex_);
      --callbacks_in_flight_;
    }
    if (!status.ok()) {
      CancelTransfer(transfer);
    }
  }

  std::shared_ptr<HttpStack> stack_;
  std::mutex mutex_;
  std::vector<std::weak_ptr<Transfer>> transfers_;
  int callbacks_in_flight_ = 0;
  bool stopped_ = false;
};

namespace {

class HopEvents final : public StackExchangeEvents {
 public:
  HopEvents(std::shared_ptr<AndroidHttpTransport::Core> core,
            std::shared_ptr<Transfer> transfer, uint64_t hop)
      : core_(std::move(core)), transfer_(std::move(transfer)), hop_(hop) {}

  void OnResponse(StackResponse response) override {
    core_->Response(transfer_, hop_, std::move(response));
  }
  void OnData(SharedBytes data) override {
    core_->Data(*transfer_, hop_, std::move(data));
  }
  void OnFinished() override { core_->Finished(*transfer_, hop_); }
  void OnFailed(StackFailure failure, std::string_view detail) override {
    core_->Failed(*transfer_, hop_, StatusFrom(failure, detail));
  }

 private:
  std::shared_ptr<AndroidHttpTransport::Core> core_;
  std::shared_ptr<Transfer> transfer_;
  uint64_t hop_;
};

class Handle final : public HttpRequestHandle {
 public:
  explicit Handle(std::shared_ptr<Transfer> transfer)
      : transfer_(std::move(transfer)) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle() override { CancelTransfer(*transfer_); }

  void Cancel() override { CancelTransfer(*transfer_); }
  absl::Status Pause() override { return SetPaused(true); }
  absl::Status Resume() override { return SetPaused(false); }

 private:
  absl::Status SetPaused(bool paused) {
    std::shared_ptr<StackExchange> exchange;
    {
      const std::scoped_lock lock(transfer_->mutex);
      if (transfer_->cancelled || transfer_->finished) {
        return absl::FailedPreconditionError("the request is not active");
      }
      transfer_->paused = paused;
      exchange = transfer_->exchange;
    }
    if (exchange != nullptr) {
      paused ? exchange->Pause() : exchange->Resume();
    }
    return absl::OkStatus();
  }

  std::shared_ptr<Transfer> transfer_;
};

}

absl::StatusOr<std::unique_ptr<HttpRequestHandle>>
AndroidHttpTransport::Core::Start(
    HttpRequest request, std::shared_ptr<HttpTransportCallbacks> callbacks) {
  if (callbacks == nullptr || request.connect_timeout <= absl::ZeroDuration() ||
      request.redirects.max_redirects < 0 ||
      (request.method != HttpMethod::kPost && !request.body.empty()) ||
      (request.range.has_value() && request.range->length == 0) ||
      (request.range.has_value() && request.range->length.has_value() &&
       *request.range->length - 1 >
           std::numeric_limits<uint64_t>::max() - request.range->offset) ||
      !std::ranges::all_of(request.headers, ValidHeader)) {
    return absl::InvalidArgumentError("invalid HTTP request");
  }
  const std::optional<Url> url = ParseUrl(request.url);
  if (!url.has_value()) {
    return absl::InvalidArgumentError("invalid HTTP URL");
  }
  {
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      return absl::FailedPreconditionError("transport is stopped");
    }
  }
  if (url->scheme == "http" && !stack_->CleartextPermitted(url->host)) {
    return CleartextError(*url);
  }
  auto transfer = std::make_shared<Transfer>();
  transfer->callbacks = std::move(callbacks);
  transfer->redirect_policy = request.redirects;
  transfer->priority = request.priority;
  transfer->connect_timeout = request.connect_timeout;
  transfer->request_start = Now();
  transfer->method = request.method;
  transfer->url = std::move(request.url);
  transfer->headers = std::move(request.headers);
  transfer->body = std::move(request.body);
  if (request.range.has_value()) {
    const ByteRange range = *request.range;
    std::string value = absl::StrCat("bytes=", range.offset, "-");
    if (range.length.has_value()) {
      absl::StrAppend(&value, range.offset + *range.length - 1);
    }
    transfer->headers.push_back({.name = "Range", .value = std::move(value)});
  }
  if (HasHeader(transfer->headers, "range") &&
      !HasHeader(transfer->headers, "accept-encoding")) {
    transfer->headers.push_back(
        {.name = "Accept-Encoding", .value = "identity"});
  }
  {
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      return absl::FailedPreconditionError("transport is stopped");
    }
    std::erase_if(transfers_, [](const std::weak_ptr<Transfer>& entry) {
      return entry.expired();
    });
    transfers_.push_back(transfer);
  }
  if (absl::Status status = Open(transfer, 0); !status.ok()) {
    CancelTransfer(*transfer);
    return status;
  }
  return std::make_unique<Handle>(std::move(transfer));
}

absl::Status AndroidHttpTransport::Core::Open(
    const std::shared_ptr<Transfer>& transfer, uint64_t hop) {
  StackRequest request;
  {
    const std::scoped_lock lock(transfer->mutex);
    if (transfer->Stale(hop)) {
      return absl::OkStatus();
    }
    request.method = transfer->method;
    request.url = transfer->url;
    request.headers = transfer->headers;
    request.body = transfer->body;
    request.priority = transfer->priority;
    request.connect_timeout = transfer->connect_timeout;
    request.paused = transfer->paused;
  }
  const bool opened_paused = request.paused;
  absl::StatusOr<std::unique_ptr<StackExchange>> opened = stack_->Open(
      std::move(request),
      std::make_shared<HopEvents>(shared_from_this(), transfer, hop));
  if (!opened.ok()) {
    return opened.status();
  }
  const std::shared_ptr<StackExchange> exchange = *std::move(opened);
  bool stale = false;
  bool paused = false;
  {
    const std::scoped_lock lock(transfer->mutex);
    stale = transfer->Stale(hop);
    paused = transfer->paused;
    if (!stale) {
      transfer->exchange = exchange;
    }
  }
  if (stale) {
    exchange->Cancel();
  } else if (paused != opened_paused) {
    paused ? exchange->Pause() : exchange->Resume();
  }
  return absl::OkStatus();
}

absl::Status AndroidHttpTransport::Core::Stop() {
  std::vector<std::shared_ptr<Transfer>> active;
  bool busy = false;
  {
    const std::scoped_lock lock(mutex_);
    stopped_ = true;
    busy = callbacks_in_flight_ > 0;
    for (const std::weak_ptr<Transfer>& entry : transfers_) {
      if (std::shared_ptr<Transfer> transfer = entry.lock()) {
        active.push_back(std::move(transfer));
      }
    }
  }
  for (const std::shared_ptr<Transfer>& transfer : active) {
    CancelTransfer(*transfer);
  }
  if (busy) {
    return absl::UnavailableError("a transport callback is still in flight");
  }
  return absl::OkStatus();
}

void AndroidHttpTransport::Core::Response(
    const std::shared_ptr<Transfer>& transfer, uint64_t hop,
    StackResponse response) {
  if (IsRedirect(response.status) && !response.redirect_url.empty()) {
    Redirect(transfer, hop, response);
    return;
  }
  HttpResponseHead head;
  {
    const std::scoped_lock lock(transfer->mutex);
    if (transfer->Stale(hop) || transfer->head_delivered) {
      return;
    }
    transfer->head_delivered = true;
    transfer->status = response.status;
    transfer->protocol = response.protocol;
    transfer->response_start = Now();
    head.final_url = transfer->url;
  }
  head.status = response.status;
  head.protocol = response.protocol;
  head.headers = std::move(response.headers);
  Deliver(*transfer, [&head](HttpTransportCallbacks& callbacks) {
    return callbacks.OnResponse(std::move(head));
  });
}

void AndroidHttpTransport::Core::Redirect(
    const std::shared_ptr<Transfer>& transfer, uint64_t hop,
    const StackResponse& response) {
  std::shared_ptr<StackExchange> previous;
  const std::optional<Url> target = ParseUrl(response.redirect_url);
  absl::Status refusal;
  bool cleartext = false;
  uint64_t next = 0;
  {
    const std::scoped_lock lock(transfer->mutex);
    if (transfer->Stale(hop) || transfer->head_delivered) {
      return;
    }
    previous = std::move(transfer->exchange);
    next = ++transfer->hop;
    const std::optional<Url> source = ParseUrl(transfer->url);
    if (transfer->redirects >= transfer->redirect_policy.max_redirects) {
      refusal = absl::FailedPreconditionError("too many redirects");
    } else if (!target.has_value() || !source.has_value()) {
      refusal = absl::FailedPreconditionError(
          "redirect to an unsupported or invalid URL refused");
    } else if (source->scheme == "https" && target->scheme == "http" &&
               !transfer->redirect_policy.allow_https_downgrade) {
      refusal = absl::FailedPreconditionError("HTTPS to HTTP redirect refused");
    } else {
      ++transfer->redirects;
      cleartext = target->scheme == "http";
      const bool to_get =
          (response.status == 303 && transfer->method != HttpMethod::kHead) ||
          ((response.status == 301 || response.status == 302) &&
           transfer->method == HttpMethod::kPost);
      if (to_get) {
        transfer->method = HttpMethod::kGet;
        transfer->body = SharedBytes();
        RemoveHeader(transfer->headers, "content-type");
        RemoveHeader(transfer->headers, "content-length");
      }
      if (!SameOrigin(*source, *target)) {
        RemoveHeader(transfer->headers, "authorization");
        RemoveHeader(transfer->headers, "proxy-authorization");
        RemoveHeader(transfer->headers, "cookie");
        RemoveHeader(transfer->headers, "host");
      }
      transfer->url = response.redirect_url;
    }
  }
  if (previous != nullptr) {
    previous->Cancel();
  }
  if (refusal.ok() && cleartext && !stack_->CleartextPermitted(target->host)) {
    refusal = CleartextError(*target);
  }
  if (refusal.ok()) {
    refusal = Open(transfer, next);
  }
  if (!refusal.ok()) {
    Failed(*transfer, next, std::move(refusal));
  }
}

void AndroidHttpTransport::Core::Data(Transfer& transfer, uint64_t hop,
                                      SharedBytes data) {
  const absl::Duration arrival = Now();
  bool headless = false;
  {
    const std::scoped_lock lock(transfer.mutex);
    if (transfer.Stale(hop) || data.empty()) {
      return;
    }
    headless = !transfer.head_delivered;
    if (!headless) {
      transfer.body_bytes += data.size();
    }
  }
  if (headless) {
    Failed(transfer, hop,
           absl::InternalError("the HTTP stack sent a body before a response"));
    return;
  }
  Deliver(transfer, [&data, arrival](HttpTransportCallbacks& callbacks) {
    return callbacks.OnChunk(
        {.data = std::move(data), .arrival_time = arrival});
  });
}

void AndroidHttpTransport::Core::Finished(Transfer& transfer, uint64_t hop) {
  HttpMetrics metrics;
  std::shared_ptr<StackExchange> exchange;
  bool headless = false;
  {
    const std::scoped_lock lock(transfer.mutex);
    if (transfer.Stale(hop)) {
      return;
    }
    headless = !transfer.head_delivered;
    if (!headless) {
      transfer.finished = true;
      exchange = std::move(transfer.exchange);
      metrics.status = transfer.status;
      metrics.protocol = transfer.protocol;
      metrics.final_url = transfer.url;
      metrics.request_start = transfer.request_start;
      metrics.response_start = transfer.response_start;
      metrics.body_bytes = transfer.body_bytes;
    }
  }
  if (headless) {
    Failed(transfer, hop,
           absl::UnavailableError("the HTTP stack ended without a response"));
    return;
  }
  metrics.completion = Now();
  Deliver(transfer, [&metrics](HttpTransportCallbacks& callbacks) {
    return callbacks.OnComplete(std::move(metrics));
  });
}

void AndroidHttpTransport::Core::Failed(Transfer& transfer, uint64_t hop,
                                        absl::Status error) {
  std::shared_ptr<StackExchange> exchange;
  {
    const std::scoped_lock lock(transfer.mutex);
    if (transfer.Stale(hop)) {
      return;
    }
    transfer.finished = true;
    exchange = std::move(transfer.exchange);
  }
  if (exchange != nullptr) {
    exchange->Cancel();
  }
  Deliver(transfer, [&error](HttpTransportCallbacks& callbacks) {
    return callbacks.OnError(std::move(error));
  });
}

HttpProtocol ProtocolFromName(std::string_view name) {
  const std::string lower = absl::AsciiStrToLower(name);
  if (lower == "http/1.0") {
    return HttpProtocol::kHttp1_0;
  }
  if (lower == "http/1.1") {
    return HttpProtocol::kHttp1_1;
  }
  if (lower == "h2") {
    return HttpProtocol::kHttp2;
  }
  if (lower.starts_with("h3") || lower.starts_with("quic") ||
      lower.starts_with("http/2+quic")) {
    return HttpProtocol::kHttp3;
  }
  return HttpProtocol::kUnknown;
}

absl::StatusOr<std::shared_ptr<AndroidHttpTransport>>
AndroidHttpTransport::Create(std::shared_ptr<HttpStack> stack) {
  if (stack == nullptr) {
    return absl::InvalidArgumentError("an HTTP stack is required");
  }
  return std::shared_ptr<AndroidHttpTransport>(
      new AndroidHttpTransport(std::make_shared<Core>(std::move(stack))));
}

AndroidHttpTransport::AndroidHttpTransport(std::shared_ptr<Core> core)
    : core_(std::move(core)) {}

AndroidHttpTransport::~AndroidHttpTransport() {
  static_cast<void>(core_->Stop());
}

absl::StatusOr<std::unique_ptr<HttpRequestHandle>> AndroidHttpTransport::Start(
    HttpRequest request, std::shared_ptr<HttpTransportCallbacks> callbacks) {
  return core_->Start(std::move(request), std::move(callbacks));
}

absl::Status AndroidHttpTransport::Stop() { return core_->Stop(); }

}
