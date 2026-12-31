#include "umbra/drm/license_exchange.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/lock.h"
#include "umbra/base/task_runner.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/license_wrapping.h"
#include "umbra/fetch/backoff.h"
#include "umbra/fetch/fetch_failure.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::drm {
namespace {

constexpr size_t kMaxResponseBytes = size_t{1} << 20;
constexpr std::string_view kDefaultContentType = "application/octet-stream";

base::ErrorDetail LicenseError(base::ErrorCode code,
                               base::ErrorSeverity severity, bool retryable,
                               std::map<std::string, std::string> context) {
  return {code,      base::ErrorCategory::kDrm, severity,
          retryable, std::move(context),        nullptr};
}

LicenseResult Failure(base::ErrorDetail error) {
  return {.license = {}, .error = std::move(error)};
}

LicenseResult FatalFailure(base::ErrorCode code, std::string reason) {
  return Failure(LicenseError(code, base::ErrorSeverity::kFatal, false,
                              {{"reason", std::move(reason)}}));
}

bool HasHeader(const std::vector<penumbra::HttpHeader>& headers,
               std::string_view name) {
  return std::ranges::any_of(headers,
                             [name](const penumbra::HttpHeader& header) {
                               return absl::EqualsIgnoreCase(header.name, name);
                             });
}

bool IsTransientStatus(int status) {
  return status == 408 || status == 425 || status == 429 ||
         (status >= 500 && status <= 599);
}

struct Attempt {
  int status = 0;
  bool transport_failed = false;
  bool timed_out = false;
  bool completed = false;
  bool overflowed = false;
  std::optional<absl::Duration> retry_after;
  std::vector<uint8_t> body;
};

}

namespace internal {

struct LicenseExchangeState {
  LicenseExchangeState(std::shared_ptr<penumbra::HttpTransport> transport_value,
                       std::shared_ptr<base::SequencedTaskRunner> runner_value,
                       LicenseExchangeConfig config_value,
                       std::shared_ptr<fetch::JitterSource> jitter_value)
      : transport(std::move(transport_value)),
        runner(std::move(runner_value)),
        config(std::move(config_value)),
        jitter(std::move(jitter_value)) {}

  struct Attachment {
    Attachment(MediaKeySession session_value, CompletionCallback updated_value)
        : session(std::move(session_value)),
          updated(std::move(updated_value)) {}

    MediaKeySession session;
    CompletionCallback updated;
  };

  std::shared_ptr<penumbra::HttpTransport> transport;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  LicenseExchangeConfig config;
  std::shared_ptr<fetch::JitterSource> jitter;
  std::atomic<bool> stopped = false;
  base::Lock lock;
  std::vector<std::shared_ptr<Attachment>> attachments;
};

}

namespace {

using State = internal::LicenseExchangeState;

class AttemptCallbacks;

class Operation : public std::enable_shared_from_this<Operation> {
 public:
  Operation(std::shared_ptr<State> state, LicenseCallback done)
      : state_(std::move(state)), done_(std::move(done)) {}

  void Begin(MessageEvent message) {
    const LicenseExchangeConfig& config = state_->config;
    if (message.type == MessageType::kIndividualizationRequest) {
      Finish(FatalFailure(base::ErrorCode::kDrmConfigurationUnsupported,
                          "individualization requests are not sent to a "
                          "licence server"));
      return;
    }
    if (config.server_url.empty()) {
      Finish(FatalFailure(base::ErrorCode::kDrmConfigurationUnsupported,
                          "no licence server is configured"));
      return;
    }
    request_.type = message.type;
    request_.url = config.server_url;
    request_.headers = config.headers;
    if (!HasHeader(request_.headers, "Content-Type")) {
      request_.headers.push_back(
          {"Content-Type", std::string(kDefaultContentType)});
    }
    request_.body = BuildLicenseBody(config.body_template, message.message);
    if (!config.request_filter) {
      StartAttempt();
      return;
    }
    config.request_filter(
        request_,
        [self = shared_from_this()](absl::StatusOr<LicenseRequest> filtered) {
          self->state_->runner->PostTask(
              [self, filtered = std::move(filtered)]() mutable {
                self->OnRequestFiltered(std::move(filtered));
              });
        });
  }

  Attempt& CurrentAttempt() { return attempt_; }
  [[nodiscard]] bool Stale(int attempt_id) const {
    return state_->stopped || finished_ || attempt_id_ != attempt_id;
  }

  void EndAttempt() {
    ++attempt_id_;
    CancelHandle();
    const bool success = attempt_.completed && !attempt_.overflowed &&
                         attempt_.status >= 200 && attempt_.status < 300;
    if (success) {
      Unwrap();
      return;
    }
    if (attempt_.overflowed) {
      Finish(FatalFailure(base::ErrorCode::kDrmLicenseResponseInvalid,
                          "licence response is too large"));
      return;
    }
    const std::string status = std::to_string(attempt_.status);
    if (attempt_.completed &&
        (attempt_.status == 401 || attempt_.status == 403)) {
      Finish(Failure(LicenseError(base::ErrorCode::kDrmLicenseDenied,
                                  base::ErrorSeverity::kFatal, false,
                                  {{"http_status", status}})));
      return;
    }
    const bool transient =
        attempt_.timed_out || attempt_.transport_failed ||
        (attempt_.completed && IsTransientStatus(attempt_.status));
    if (!transient) {
      Finish(Failure(LicenseError(base::ErrorCode::kDrmLicenseRequestFailed,
                                  base::ErrorSeverity::kFatal, false,
                                  {{"http_status", status}})));
      return;
    }
    if (retries_ < state_->config.backoff.max_attempts) {
      ScheduleRetry();
      return;
    }
    const std::string attempts = std::to_string(retries_ + 1);
    const std::string limit =
        std::to_string(state_->config.backoff.max_attempts + 1);
    if (attempt_.timed_out) {
      Finish(Failure(
          LicenseError(base::ErrorCode::kDrmLicenseTimeout,
                       base::ErrorSeverity::kRecoverable, true,
                       {{"attempts", attempts}, {"attempt_limit", limit}})));
      return;
    }
    Finish(Failure(LicenseError(base::ErrorCode::kDrmLicenseRequestFailed,
                                base::ErrorSeverity::kRecoverable, true,
                                {{"attempts", attempts},
                                 {"attempt_limit", limit},
                                 {"http_status", status}})));
  }

  void StartAttempt();

 private:
  void OnRequestFiltered(absl::StatusOr<LicenseRequest> filtered) {
    if (state_->stopped || finished_) {
      return;
    }
    if (!filtered.ok()) {
      Finish(FatalFailure(base::ErrorCode::kDrmLicenseRequestFailed,
                          "licence request hook failed: " +
                              std::string(filtered.status().message())));
      return;
    }
    request_ = *std::move(filtered);
    StartAttempt();
  }

  void ScheduleRetry() {
    const fetch::BackoffPolicy& policy = state_->config.backoff;
    absl::Duration delay =
        fetch::BackoffDelay(policy, retries_, *state_->jitter);
    if (attempt_.retry_after.has_value()) {
      delay =
          std::min(std::max(delay, *attempt_.retry_after), policy.max_backoff);
    }
    ++retries_;
    state_->runner->PostDelayedTask(
        [self = shared_from_this(), attempt_id = attempt_id_]() {
          if (!self->Stale(attempt_id)) {
            self->StartAttempt();
          }
        },
        delay);
  }

  void Unwrap() {
    std::vector<uint8_t> body = std::move(attempt_.body);
    const LicenseResponseFilter& filter = state_->config.response_filter;
    if (!filter) {
      FinishUnwrapped(std::move(body));
      return;
    }
    filter(std::move(body), [self = shared_from_this()](
                                absl::StatusOr<std::vector<uint8_t>> filtered) {
      self->state_->runner->PostTask(
          [self, filtered = std::move(filtered)]() mutable {
            if (self->state_->stopped || self->finished_) {
              return;
            }
            if (!filtered.ok()) {
              self->Finish(
                  FatalFailure(base::ErrorCode::kDrmLicenseResponseInvalid,
                               "licence response hook failed: " +
                                   std::string(filtered.status().message())));
              return;
            }
            self->FinishUnwrapped(*std::move(filtered));
          });
    });
  }

  void FinishUnwrapped(std::vector<uint8_t> body) {
    auto license =
        UnwrapLicenseResponse(state_->config.response_json_path, body);
    if (!license.ok()) {
      Finish(FatalFailure(base::ErrorCode::kDrmLicenseResponseInvalid,
                          std::string(license.status().message())));
      return;
    }
    Finish({.license = *std::move(license), .error = std::nullopt});
  }

  void CancelHandle() {
    if (handle_) {
      handle_->Cancel();
      handle_.reset();
    }
  }

  void Finish(LicenseResult result) {
    if (finished_) {
      return;
    }
    finished_ = true;
    CancelHandle();
    const LicenseCallback done = std::move(done_);
    if (done) {
      done(std::move(result));
    }
  }

  std::shared_ptr<State> state_;
  LicenseCallback done_;
  LicenseRequest request_;
  Attempt attempt_;
  int attempt_id_ = 0;
  int retries_ = 0;
  bool finished_ = false;
  std::unique_ptr<penumbra::HttpRequestHandle> handle_;
};

class AttemptCallbacks final : public penumbra::HttpTransportCallbacks {
 public:
  AttemptCallbacks(std::weak_ptr<Operation> operation,
                   std::shared_ptr<base::SequencedTaskRunner> runner,
                   int attempt_id)
      : operation_(std::move(operation)),
        runner_(std::move(runner)),
        attempt_id_(attempt_id) {}

  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    Post([status = head.status, retry_after = fetch::ParseRetryAfter(
                                    head.headers)](Operation& operation) {
      operation.CurrentAttempt().status = status;
      operation.CurrentAttempt().retry_after = retry_after;
    });
    return absl::OkStatus();
  }

  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    Post([bytes = std::move(chunk.data)](Operation& operation) {
      Attempt& attempt = operation.CurrentAttempt();
      const auto data = bytes.span();
      if (attempt.body.size() + data.size() > kMaxResponseBytes) {
        attempt.overflowed = true;
        return;
      }
      attempt.body.insert(attempt.body.end(), data.begin(), data.end());
    });
    return absl::OkStatus();
  }

  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    Post([status = metrics.status](Operation& operation) {
      Attempt& attempt = operation.CurrentAttempt();
      if (attempt.status == 0) {
        attempt.status = status;
      }
      attempt.completed = true;
      operation.EndAttempt();
    });
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status error) override {
    static_cast<void>(error);
    Post([](Operation& operation) {
      operation.CurrentAttempt().transport_failed = true;
      operation.EndAttempt();
    });
    return absl::OkStatus();
  }

 private:
  template <typename Step>
  void Post(Step step) {
    runner_->PostTask([weak_operation = operation_, attempt_id = attempt_id_,
                       step = std::move(step)]() mutable {
      const std::shared_ptr<Operation> operation = weak_operation.lock();
      if (operation && !operation->Stale(attempt_id)) {
        step(*operation);
      }
    });
  }

  std::weak_ptr<Operation> operation_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  int attempt_id_;
};

void Operation::StartAttempt() {
  attempt_ = {};
  const int attempt_id = ++attempt_id_;
  penumbra::HttpRequest http;
  http.method = penumbra::HttpMethod::kPost;
  http.url = request_.url;
  http.headers = request_.headers;
  http.body = penumbra::SharedBytes::Copy(
      {reinterpret_cast<const uint8_t*>(request_.body.data()),
       request_.body.size()});
  http.request_class = penumbra::RequestClass::kLicence;
  http.priority = penumbra::RequestPriority::kHigh;
  http.connect_timeout = state_->config.timeout;
  auto started = state_->transport->Start(
      std::move(http), std::make_shared<AttemptCallbacks>(
                           weak_from_this(), state_->runner, attempt_id));
  if (!started.ok()) {
    attempt_.transport_failed = true;
    EndAttempt();
    return;
  }
  handle_ = std::move(*started);
  state_->runner->PostDelayedTask(
      [self = shared_from_this(), attempt_id]() {
        if (self->Stale(attempt_id)) {
          return;
        }
        self->attempt_.timed_out = true;
        self->EndAttempt();
      },
      state_->config.timeout);
}

}

LicenseExchangeConfig ResolveLicenseExchangeConfig(
    const settings::Snapshot& snapshot, std::string_view key_system) {
  LicenseExchangeConfig config;
  if (key_system == "com.widevine.alpha") {
    config.server_url = snapshot.Get(settings::kDrmServersComWidevineAlpha);
  } else if (key_system == "com.microsoft.playready") {
    config.server_url =
        snapshot.Get(settings::kDrmServersComMicrosoftPlayready);
  } else if (key_system == "com.apple.fps") {
    config.server_url = snapshot.Get(settings::kDrmServersComAppleFps);
  } else if (key_system == "org.w3.clearkey") {
    config.server_url = snapshot.Get(settings::kDrmServersOrgW3Clearkey);
  }
  const std::vector<std::string> headers =
      snapshot.Get(settings::kDrmLicenseHeaders);
  config.headers = ParseLicenseHeaders(headers);
  config.body_template = snapshot.Get(settings::kDrmLicenseBodyTemplate);
  config.response_json_path =
      snapshot.Get(settings::kDrmLicenseResponseJsonPath);
  config.timeout = snapshot.Get(settings::kDrmLicenseTimeoutMs);
  config.backoff.max_attempts =
      static_cast<int>(snapshot.Get(settings::kNetworkRetryMaxAttempts));
  config.backoff.initial_backoff =
      snapshot.Get(settings::kNetworkRetryInitialBackoffMs);
  config.backoff.max_backoff =
      snapshot.Get(settings::kNetworkRetryMaxBackoffMs);
  return config;
}

LicenseExchange::LicenseExchange(
    std::shared_ptr<penumbra::HttpTransport> transport,
    std::shared_ptr<base::SequencedTaskRunner> runner,
    LicenseExchangeConfig config, std::shared_ptr<fetch::JitterSource> jitter)
    : state_(std::make_shared<internal::LicenseExchangeState>(
          std::move(transport), std::move(runner), std::move(config),
          std::move(jitter))) {}

LicenseExchange::~LicenseExchange() { state_->stopped = true; }

void LicenseExchange::Exchange(MessageEvent message, LicenseCallback done) {
  const std::shared_ptr<internal::LicenseExchangeState> state = state_;
  state->runner->PostTask(
      [state, message = std::move(message), done = std::move(done)]() mutable {
        if (state->stopped) {
          return;
        }
        auto operation = std::make_shared<Operation>(state, std::move(done));
        operation->Begin(std::move(message));
      });
}

void LicenseExchange::Attach(MediaKeySession session,
                             CompletionCallback updated) {
  auto attachment =
      std::make_shared<internal::LicenseExchangeState::Attachment>(
          std::move(session), std::move(updated));
  {
    const base::AutoLock hold(state_->lock);
    state_->attachments.push_back(attachment);
  }
  attachment->session.SetMessageHandler(
      [weak_state = std::weak_ptr<internal::LicenseExchangeState>(state_),
       weak_attachment =
           std::weak_ptr<internal::LicenseExchangeState::Attachment>(
               attachment)](const MessageEvent& message) {
        const auto state = weak_state.lock();
        const auto target = weak_attachment.lock();
        if (!state || !target || state->stopped) {
          return;
        }
        state->runner->PostTask(
            [state, target, copy = MessageEvent(message)]() mutable {
              if (state->stopped) {
                return;
              }
              auto operation = std::make_shared<Operation>(
                  state, [target](LicenseResult result) {
                    if (!result.Succeeded()) {
                      if (target->updated) {
                        target->updated(
                            OperationResult::Failure(*std::move(result.error)));
                      }
                      return;
                    }
                    target->session.Update(std::move(result.license),
                                           target->updated);
                  });
              operation->Begin(std::move(copy));
            });
      });
}

}
