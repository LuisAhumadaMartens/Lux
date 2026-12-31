#include "umbra/drm/license_exchange.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/drm/drm.h"
#include "umbra/fetch/backoff.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::drm {
namespace {

std::vector<uint8_t> Bytes(const std::string& text) {
  return {text.begin(), text.end()};
}

class ZeroJitter final : public fetch::JitterSource {
 public:
  double NextUnit() override { return 0.0; }
};

struct Recorded {
  penumbra::HttpRequest request;
  std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
  bool cancelled = false;
};

class Handle final : public penumbra::HttpRequestHandle {
 public:
  explicit Handle(std::shared_ptr<Recorded> recorded)
      : recorded_(std::move(recorded)) {}
  void Cancel() override { recorded_->cancelled = true; }
  absl::Status Pause() override { return absl::OkStatus(); }
  absl::Status Resume() override { return absl::OkStatus(); }

 private:
  std::shared_ptr<Recorded> recorded_;
};

class ScriptedTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    if (start_failures > 0) {
      --start_failures;
      return absl::UnavailableError("transport is down");
    }
    auto recorded = std::make_shared<Recorded>();
    recorded->request = std::move(request);
    recorded->callbacks = std::move(callbacks);
    requests.push_back(recorded);
    return std::unique_ptr<penumbra::HttpRequestHandle>(new Handle(recorded));
  }
  absl::Status Stop() override { return absl::OkStatus(); }

  void Respond(size_t index, int status, const std::string& body,
               std::vector<penumbra::HttpHeader> headers = {}) {
    const auto& callbacks = requests.at(index)->callbacks;
    ASSERT_TRUE(callbacks
                    ->OnResponse({.status = status,
                                  .headers = std::move(headers),
                                  .protocol = penumbra::HttpProtocol::kHttp2,
                                  .final_url = ""})
                    .ok());
    if (!body.empty()) {
      ASSERT_TRUE(
          callbacks
              ->OnChunk({.data = penumbra::SharedBytes::Copy(Bytes(body)),
                         .arrival_time = absl::ZeroDuration()})
              .ok());
    }
    penumbra::HttpMetrics metrics;
    metrics.status = status;
    ASSERT_TRUE(callbacks->OnComplete(std::move(metrics)).ok());
  }

  void Fail(size_t index) {
    ASSERT_TRUE(requests.at(index)
                    ->callbacks->OnError(absl::UnavailableError("reset"))
                    .ok());
  }

  [[nodiscard]] std::string BodyOf(size_t index) const {
    const auto bytes = requests.at(index)->request.body.span();
    return {bytes.begin(), bytes.end()};
  }

  std::vector<std::shared_ptr<Recorded>> requests;
  int start_failures = 0;
};

class FakeBackend final : public Backend {
 public:
  [[nodiscard]] std::string GetKeySystem() const override {
    return "org.example.fake";
  }
  [[nodiscard]] BackendCapabilities GetCapabilities() const override {
    return {.init_data_types = {InitDataType::kCenc},
            .session_types = {SessionType::kTemporary},
            .content_types = {"video/mp4"}};
  }
  BackendSessionResult CreateSession(SessionType type) override {
    static_cast<void>(type);
    return BackendSessionResult::Success("session-1");
  }
  void GenerateRequest(std::string_view session_id, InitDataType type,
                       std::vector<uint8_t> init_data, MessageCallback message,
                       KeyStatusesCallback statuses,
                       CompletionCallback done) override {
    static_cast<void>(session_id);
    static_cast<void>(type);
    static_cast<void>(init_data);
    static_cast<void>(statuses);
    message_ = std::move(message);
    done(OperationResult::Success());
  }
  void Update(std::string_view session_id, std::vector<uint8_t> response,
              KeyStatusesCallback statuses, CompletionCallback done) override {
    static_cast<void>(session_id);
    static_cast<void>(statuses);
    updates.push_back(std::move(response));
    done(OperationResult::Success());
  }
  void Close(std::string_view session_id, CompletionCallback done) override {
    static_cast<void>(session_id);
    done(OperationResult::Success());
  }
  void DestroySession(std::string_view session_id) override {
    static_cast<void>(session_id);
  }

  MessageCallback message_;
  std::vector<std::vector<uint8_t>> updates;
};

struct Fixture {
  Fixture() {
    runner = environment.CreateSequencedTaskRunner(
        umbra::base::TaskPriority::kBackground);
    transport = std::make_shared<ScriptedTransport>();
    config.server_url = "https://license.test/acquire";
    config.timeout = absl::Seconds(5);
    config.backoff = {.max_attempts = 2,
                      .initial_backoff = absl::Milliseconds(400),
                      .max_backoff = absl::Seconds(4)};
  }

  LicenseExchange& Make() {
    exchange = std::make_unique<LicenseExchange>(
        transport, runner, config, std::make_shared<ZeroJitter>());
    return *exchange;
  }

  void Run(MessageEvent message = {.type = MessageType::kLicenseRequest,
                                   .message = {1, 2, 3}}) {
    Make().Exchange(std::move(message),
                    [this](LicenseResult value) { result = std::move(value); });
    environment.RunUntilIdle();
  }

  umbra::base::TestTaskEnvironment environment;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  std::shared_ptr<ScriptedTransport> transport;
  LicenseExchangeConfig config;
  std::unique_ptr<LicenseExchange> exchange;
  std::optional<LicenseResult> result;
};

TEST(LicenseExchangeTest, PostsTheChallengeWithConfiguredHeadersAndBody) {
  Fixture f;
  f.config.headers = {{"Authorization", "Bearer abc"}};
  f.config.body_template = R"({"challenge":"{challenge_base64}"})";
  f.config.response_json_path = "data.license";
  f.Run();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  const penumbra::HttpRequest& request = f.transport->requests[0]->request;
  EXPECT_EQ(request.method, penumbra::HttpMethod::kPost);
  EXPECT_EQ(request.url, "https://license.test/acquire");
  EXPECT_EQ(request.request_class, penumbra::RequestClass::kLicence);
  EXPECT_EQ(request.priority, penumbra::RequestPriority::kHigh);
  EXPECT_EQ(request.connect_timeout, absl::Seconds(5));
  ASSERT_EQ(request.headers.size(), 2U);
  EXPECT_EQ(request.headers[0].name, "Authorization");
  EXPECT_EQ(request.headers[0].value, "Bearer abc");
  EXPECT_EQ(request.headers[1].name, "Content-Type");
  EXPECT_EQ(request.headers[1].value, "application/octet-stream");
  EXPECT_EQ(f.transport->BodyOf(0), R"({"challenge":"AQID"})");
  EXPECT_FALSE(f.result.has_value());

  f.transport->Respond(0, 200, R"({"data":{"license":"bGljZW5zZQ=="}})");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  ASSERT_TRUE(f.result->Succeeded());
  EXPECT_EQ(f.result->license, Bytes("license"));
  EXPECT_TRUE(f.transport->requests[0]->cancelled);
}

TEST(LicenseExchangeTest, DefaultsToTheRawChallengeAndRawResponse) {
  Fixture f;
  f.Run({.type = MessageType::kLicenseRenewal, .message = {7, 8}});
  EXPECT_EQ(f.transport->BodyOf(0), std::string("\x07\x08"));
  f.transport->Respond(0, 200, "raw licence");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  ASSERT_TRUE(f.result->Succeeded());
  EXPECT_EQ(f.result->license, Bytes("raw licence"));
}

TEST(LicenseExchangeTest, ConfiguredContentTypeReplacesTheDefault) {
  Fixture f;
  f.config.headers = {{"content-type", "application/json"}};
  f.Run();
  ASSERT_EQ(f.transport->requests[0]->request.headers.size(), 1U);
  EXPECT_EQ(f.transport->requests[0]->request.headers[0].value,
            "application/json");
}

TEST(LicenseExchangeTest, DeniedLicencesFailWithoutRetrying) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 403, "denied");
  f.environment.FastForwardBy(absl::Minutes(1));
  ASSERT_TRUE(f.result.has_value());
  ASSERT_FALSE(f.result->Succeeded());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseDenied);
  EXPECT_EQ(f.result->error->category, base::ErrorCategory::kDrm);
  EXPECT_FALSE(f.result->error->retryable);
  EXPECT_EQ(f.result->error->context.at("http_status"), "403");
  EXPECT_EQ(f.transport->requests.size(), 1U);
}

TEST(LicenseExchangeTest, ClientErrorsAreFatalAndDoNotCarryTheBody) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 400, "secret licence detail");
  f.environment.FastForwardBy(absl::Minutes(1));
  ASSERT_TRUE(f.result.has_value());
  ASSERT_FALSE(f.result->Succeeded());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_FALSE(f.result->error->retryable);
  EXPECT_EQ(f.result->error->severity, base::ErrorSeverity::kFatal);
  for (const auto& [key, value] : f.result->error->context) {
    EXPECT_EQ(value.find("secret"), std::string::npos) << key;
    EXPECT_EQ(value.find("license.test"), std::string::npos) << key;
  }
  EXPECT_EQ(f.transport->requests.size(), 1U);
}

TEST(LicenseExchangeTest, ServerErrorsRetryWithBackoffThenSucceed) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 503, "busy");
  f.environment.RunUntilIdle();
  EXPECT_EQ(f.transport->requests.size(), 1U);
  f.environment.FastForwardBy(absl::Milliseconds(199));
  EXPECT_EQ(f.transport->requests.size(), 1U);
  f.environment.FastForwardBy(absl::Milliseconds(1));
  ASSERT_EQ(f.transport->requests.size(), 2U);
  f.transport->Respond(1, 500, "");
  f.environment.RunUntilIdle();
  f.environment.FastForwardBy(absl::Milliseconds(400));
  ASSERT_EQ(f.transport->requests.size(), 3U);
  f.transport->Respond(2, 200, "ok");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  ASSERT_TRUE(f.result->Succeeded());
  EXPECT_EQ(f.result->license, Bytes("ok"));
}

TEST(LicenseExchangeTest, ExhaustedRetriesReportARetryableFailure) {
  Fixture f;
  f.Run();
  for (size_t i = 0; i < 3; ++i) {
    ASSERT_EQ(f.transport->requests.size(), i + 1);
    f.transport->Respond(i, 502, "");
    f.environment.FastForwardBy(absl::Seconds(1));
  }
  f.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_EQ(f.transport->requests.size(), 3U);
  ASSERT_TRUE(f.result.has_value());
  ASSERT_FALSE(f.result->Succeeded());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_TRUE(f.result->error->retryable);
  EXPECT_EQ(f.result->error->severity, base::ErrorSeverity::kRecoverable);
  EXPECT_EQ(f.result->error->context.at("attempts"), "3");
  EXPECT_EQ(f.result->error->context.at("attempt_limit"), "3");
  EXPECT_EQ(f.result->error->context.at("http_status"), "502");
}

TEST(LicenseExchangeTest, RetryAfterExtendsTheDelayUpToTheMaximumBackoff) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 429, "", {{"Retry-After", "2"}});
  f.environment.RunUntilIdle();
  f.environment.FastForwardBy(absl::Milliseconds(1999));
  EXPECT_EQ(f.transport->requests.size(), 1U);
  f.environment.FastForwardBy(absl::Milliseconds(1));
  ASSERT_EQ(f.transport->requests.size(), 2U);
  f.transport->Respond(1, 429, "", {{"Retry-After", "3600"}});
  f.environment.RunUntilIdle();
  f.environment.FastForwardBy(absl::Milliseconds(3999));
  EXPECT_EQ(f.transport->requests.size(), 2U);
  f.environment.FastForwardBy(absl::Milliseconds(1));
  EXPECT_EQ(f.transport->requests.size(), 3U);
}

TEST(LicenseExchangeTest, TimeoutsRetryAndThenReportATimeout) {
  Fixture f;
  f.config.backoff.max_attempts = 1;
  f.Run();
  f.environment.FastForwardBy(absl::Seconds(5));
  EXPECT_TRUE(f.transport->requests[0]->cancelled);
  EXPECT_FALSE(f.result.has_value());
  f.environment.FastForwardBy(absl::Milliseconds(200));
  ASSERT_EQ(f.transport->requests.size(), 2U);
  f.environment.FastForwardBy(absl::Seconds(5));
  ASSERT_TRUE(f.result.has_value());
  ASSERT_FALSE(f.result->Succeeded());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseTimeout);
  EXPECT_TRUE(f.result->error->retryable);
  EXPECT_EQ(f.result->error->context.at("attempts"), "2");
}

TEST(LicenseExchangeTest, ResponsesAfterATimeoutAreIgnored) {
  Fixture f;
  f.config.backoff.max_attempts = 0;
  f.Run();
  f.environment.FastForwardBy(absl::Seconds(5));
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseTimeout);
  f.result.reset();
  f.transport->Respond(0, 200, "late");
  f.environment.RunUntilIdle();
  EXPECT_FALSE(f.result.has_value());
}

TEST(LicenseExchangeTest, TransportErrorsAndStartFailuresAreRetried) {
  Fixture f;
  f.transport->start_failures = 1;
  f.Run();
  f.environment.FastForwardBy(absl::Milliseconds(200));
  ASSERT_EQ(f.transport->requests.size(), 1U);
  f.transport->Fail(0);
  f.environment.RunUntilIdle();
  f.environment.FastForwardBy(absl::Milliseconds(400));
  ASSERT_EQ(f.transport->requests.size(), 2U);
  f.transport->Respond(1, 200, "ok");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_TRUE(f.result->Succeeded());
}

TEST(LicenseExchangeTest, TransportFailuresEndAsRetryableRequestFailures) {
  Fixture f;
  f.config.backoff.max_attempts = 0;
  f.transport->start_failures = 1;
  f.Run();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_TRUE(f.result->error->retryable);
}

TEST(LicenseExchangeTest, UnusableResponsesAreFatalResponseErrors) {
  Fixture f;
  f.config.response_json_path = "license";
  f.Run();
  f.transport->Respond(0, 200, R"({"nope":1})");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseResponseInvalid);
  EXPECT_FALSE(f.result->error->retryable);
}

TEST(LicenseExchangeTest, OversizedResponsesAreRejected) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 200, std::string((size_t{1} << 20) + 1, 'x'));
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseResponseInvalid);
}

TEST(LicenseExchangeTest,
     MissingServerAndIndividualizationAreConfigurationErrors) {
  Fixture f;
  f.config.server_url.clear();
  f.Run();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code,
            base::ErrorCode::kDrmConfigurationUnsupported);
  EXPECT_TRUE(f.transport->requests.empty());

  Fixture g;
  g.Run({.type = MessageType::kIndividualizationRequest, .message = {1}});
  ASSERT_TRUE(g.result.has_value());
  EXPECT_EQ(g.result->error->code,
            base::ErrorCode::kDrmConfigurationUnsupported);
  EXPECT_TRUE(g.transport->requests.empty());
}

TEST(LicenseExchangeTest, RequestHookRewritesTheRequestAsynchronously) {
  Fixture f;
  std::function<void(absl::StatusOr<LicenseRequest>)> finish;
  LicenseRequest rewritten;
  MessageType seen = MessageType::kLicenseRenewal;
  f.config.request_filter =
      [&](const LicenseRequest& request,
          const std::function<void(absl::StatusOr<LicenseRequest>)>& done) {
        seen = request.type;
        rewritten = request;
        rewritten.url += "?token=abc";
        rewritten.headers.push_back({"X-Token", "abc"});
        rewritten.body = "wrapped:" + request.body;
        finish = done;
      };
  f.Run();
  EXPECT_EQ(seen, MessageType::kLicenseRequest);
  EXPECT_TRUE(f.transport->requests.empty());
  finish(rewritten);
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  const penumbra::HttpRequest& request = f.transport->requests[0]->request;
  EXPECT_EQ(request.url, "https://license.test/acquire?token=abc");
  EXPECT_EQ(request.headers.back().name, "X-Token");
  EXPECT_EQ(f.transport->BodyOf(0), std::string("wrapped:\x01\x02\x03"));
}

TEST(LicenseExchangeTest, RequestHookFailureIsFatalAndSendsNothing) {
  Fixture f;
  f.config.request_filter =
      [](const LicenseRequest& request,
         const std::function<void(absl::StatusOr<LicenseRequest>)>& done) {
        static_cast<void>(request);
        done(absl::PermissionDeniedError("no token"));
      };
  f.Run();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_FALSE(f.result->error->retryable);
  EXPECT_TRUE(f.transport->requests.empty());
}

TEST(LicenseExchangeTest, ResponseHookUnwrapsBeforeThePathIsApplied) {
  Fixture f;
  f.config.response_json_path = "license";
  f.config.response_filter =
      [](const std::vector<uint8_t>& body,
         const std::function<void(absl::StatusOr<std::vector<uint8_t>>)>&
             done) {
        const std::string text(body.begin(), body.end());
        done(Bytes(text.substr(4)));
      };
  f.Run();
  f.transport->Respond(0, 200, R"(JWT.{"license":"bGljZW5zZQ=="})");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  ASSERT_TRUE(f.result->Succeeded());
  EXPECT_EQ(f.result->license, Bytes("license"));
}

TEST(LicenseExchangeTest, ResponseHookFailureIsAResponseError) {
  Fixture f;
  f.config.response_filter =
      [](const std::vector<uint8_t>& body,
         const std::function<void(absl::StatusOr<std::vector<uint8_t>>)>&
             done) {
        static_cast<void>(body);
        done(absl::InvalidArgumentError("bad signature"));
      };
  f.Run();
  f.transport->Respond(0, 200, "x");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_EQ(f.result->error->code, base::ErrorCode::kDrmLicenseResponseInvalid);
}

TEST(LicenseExchangeTest, DestroyingTheExchangeSilencesPendingResults) {
  Fixture f;
  f.Run();
  f.exchange.reset();
  f.transport->Respond(0, 200, "late");
  f.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_FALSE(f.result.has_value());
}

TEST(LicenseExchangeTest, AFinishedExchangeReleasesItsStateAndTransport) {
  Fixture f;
  f.Run();
  f.transport->Respond(0, 200, "licence");
  f.environment.RunUntilIdle();
  ASSERT_TRUE(f.result.has_value());
  EXPECT_TRUE(f.result->Succeeded());
  f.exchange.reset();
  f.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_EQ(f.transport.use_count(), 1);
}

TEST(LicenseExchangeTest,
     ADestroyedExchangeReleasesItsTransportAfterTheTimeout) {
  Fixture f;
  f.Run();
  f.exchange.reset();
  f.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_FALSE(f.result.has_value());
  EXPECT_EQ(f.transport.use_count(), 1);
}

TEST(LicenseExchangeTest, AttachedSessionsAnswerLicenceMessagesThroughUpdate) {
  Fixture f;
  auto backend = std::make_shared<FakeBackend>();
  auto access =
      KeySystemAccess::Request("org.example.fake",
                               {.init_data_types = {InitDataType::kCenc},
                                .session_types = {SessionType::kTemporary},
                                .content_types = {"video/mp4"}},
                               backend);
  ASSERT_TRUE(access.Succeeded());
  auto created =
      access.access->CreateMediaKeys().CreateSession(SessionType::kTemporary);
  ASSERT_TRUE(created.Succeeded());
  std::vector<OperationResult> updates;
  f.Make().Attach(*created.session, [&updates](OperationResult result) {
    updates.push_back(std::move(result));
  });
  created.session->GenerateRequest(
      InitDataType::kCenc, {1},
      [](const OperationResult& result) { static_cast<void>(result); });
  backend->message_({.type = MessageType::kLicenseRequest, .message = {5}});
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  EXPECT_TRUE(backend->updates.empty());
  f.transport->Respond(0, 200, "granted");
  f.environment.RunUntilIdle();
  ASSERT_EQ(backend->updates.size(), 1U);
  EXPECT_EQ(backend->updates[0], Bytes("granted"));
  ASSERT_EQ(updates.size(), 1U);
  EXPECT_TRUE(updates[0].Succeeded());
}

TEST(LicenseExchangeTest,
     AttachedSessionsReportLicenceFailuresWithoutUpdating) {
  Fixture f;
  auto backend = std::make_shared<FakeBackend>();
  auto access =
      KeySystemAccess::Request("org.example.fake",
                               {.init_data_types = {InitDataType::kCenc},
                                .session_types = {SessionType::kTemporary},
                                .content_types = {"video/mp4"}},
                               backend);
  ASSERT_TRUE(access.Succeeded());
  auto created =
      access.access->CreateMediaKeys().CreateSession(SessionType::kTemporary);
  ASSERT_TRUE(created.Succeeded());
  std::vector<OperationResult> updates;
  f.Make().Attach(*created.session, [&updates](OperationResult result) {
    updates.push_back(std::move(result));
  });
  created.session->GenerateRequest(
      InitDataType::kCenc, {1},
      [](const OperationResult& result) { static_cast<void>(result); });
  backend->message_({.type = MessageType::kLicenseRequest, .message = {5}});
  f.environment.RunUntilIdle();
  f.transport->Respond(0, 401, "");
  f.environment.RunUntilIdle();
  EXPECT_TRUE(backend->updates.empty());
  ASSERT_EQ(updates.size(), 1U);
  ASSERT_FALSE(updates[0].Succeeded());
  EXPECT_EQ(updates[0].error->code, base::ErrorCode::kDrmLicenseDenied);
}

TEST(LicenseExchangeConfigTest, ResolvesTheKeySystemServerAndLicenceSettings) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kAndroid);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmServersOrgW3Clearkey,
                       "https://clearkey.test/licence")
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmServersComWidevineAlpha,
                       "https://widevine.test/licence")
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmLicenseHeaders,
                       std::vector<std::string>{"X-Key: value", "broken"})
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmLicenseBodyTemplate, "{challenge_base64}")
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmLicenseResponseJsonPath, "a.b")
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmLicenseTimeoutMs, absl::Seconds(7))
                  .ok());
  const settings::Snapshot snapshot = store.TakeSnapshot();
  const LicenseExchangeConfig clearkey =
      ResolveLicenseExchangeConfig(snapshot, "org.w3.clearkey");
  EXPECT_EQ(clearkey.server_url, "https://clearkey.test/licence");
  ASSERT_EQ(clearkey.headers.size(), 1U);
  EXPECT_EQ(clearkey.headers[0].name, "X-Key");
  EXPECT_EQ(clearkey.body_template, "{challenge_base64}");
  EXPECT_EQ(clearkey.response_json_path, "a.b");
  EXPECT_EQ(clearkey.timeout, absl::Seconds(7));
  EXPECT_EQ(clearkey.backoff.max_attempts, 3);
  EXPECT_EQ(clearkey.backoff.initial_backoff, absl::Milliseconds(500));
  EXPECT_EQ(clearkey.backoff.max_backoff, absl::Milliseconds(8000));
  EXPECT_EQ(
      ResolveLicenseExchangeConfig(snapshot, "com.widevine.alpha").server_url,
      "https://widevine.test/licence");
  EXPECT_TRUE(ResolveLicenseExchangeConfig(snapshot, "com.apple.fps")
                  .server_url.empty());
  EXPECT_TRUE(ResolveLicenseExchangeConfig(snapshot, "org.example.unknown")
                  .server_url.empty());
}

}
}
