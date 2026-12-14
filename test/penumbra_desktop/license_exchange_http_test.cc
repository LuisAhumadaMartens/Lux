#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "http_test_server.h"
#include "penumbra/desktop/curl_http_transport.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/single_thread_task_executor.h"
#include "umbra/base/task_runner.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/license_exchange.h"
#include "umbra/fetch/backoff.h"

namespace penumbra::desktop {
namespace {

using test::HttpTestServer;
using test::ServerConnection;
using test::ServerRequest;
using umbra::base::ErrorCode;
using umbra::drm::LicenseExchange;
using umbra::drm::LicenseExchangeConfig;
using umbra::drm::LicenseRequest;
using umbra::drm::LicenseResult;
using umbra::drm::MessageEvent;
using umbra::drm::MessageType;

constexpr std::string_view kWrappedLicence =
    R"({"data":{"license":"bGljZW5zZQ=="}})";

class ZeroJitter final : public umbra::fetch::JitterSource {
 public:
  double NextUnit() override { return 0.0; }
};

std::vector<uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

std::string Header(const ServerRequest& request, const std::string& name) {
  const auto found = request.headers.find(name);
  return found == request.headers.end() ? std::string() : found->second;
}

class LicenseServerTest : public ::testing::Test {
 protected:
  LicenseServerTest()
      : runner_(executor_.CreateSequencedTaskRunner(
            umbra::base::TaskPriority::kControl)) {}

  void SetUp() override {
    auto transport = CurlHttpTransport::Create();
    ASSERT_TRUE(transport.ok());
    transport_ = *std::move(transport);
    config_.timeout = absl::Seconds(10);
    config_.backoff = {.max_attempts = 1,
                       .initial_backoff = absl::Milliseconds(50),
                       .max_backoff = absl::Milliseconds(200)};
  }

  void TearDown() override {
    release_.store(true);
    exchange_.reset();
    executor_.RunUntilIdle();
    if (server_ != nullptr) {
      server_->Stop();
    }
    ASSERT_TRUE(transport_->Stop().ok());
  }

  void StartServer(test::ServerHandler handler) {
    auto server = HttpTestServer::Start(false, std::move(handler));
    ASSERT_TRUE(server.ok());
    server_ = *std::move(server);
    config_.server_url = server_->BaseUrl() + "/acquire";
  }

  void StartServerWithStatuses(std::vector<int> statuses) {
    auto attempt = std::make_shared<std::atomic<size_t>>(0);
    StartServer([statuses = std::move(statuses), attempt](
                    ServerConnection& connection, const ServerRequest&) {
      const size_t index = attempt->fetch_add(1);
      const int status = statuses[std::min(index, statuses.size() - 1)];
      test::SendResponse(
          connection, status,
          {{.name = "Content-Type", .value = "application/json"}},
          status == 200 ? kWrappedLicence : "unavailable");
    });
  }

  bool RunUntil(const std::function<bool()>& done) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < deadline) {
      executor_.RunUntilIdle();
      if (done()) {
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
  }

  void Settle(absl::Duration duration) {
    const auto deadline =
        std::chrono::steady_clock::now() + absl::ToChronoMilliseconds(duration);
    while (std::chrono::steady_clock::now() < deadline) {
      executor_.RunUntilIdle();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

  LicenseResult Exchange() {
    exchange_ = std::make_unique<LicenseExchange>(
        transport_, runner_, config_, std::make_shared<ZeroJitter>());
    std::optional<LicenseResult> result;
    exchange_->Exchange(
        MessageEvent{.type = MessageType::kLicenseRequest,
                     .message = {1, 2, 3}},
        [&result](LicenseResult value) { result = std::move(value); });
    EXPECT_TRUE(RunUntil([&result] { return result.has_value(); }));
    return result.value_or(LicenseResult{});
  }

  static void ExpectRedacted(const LicenseResult& result) {
    ASSERT_TRUE(result.error.has_value());
    for (const auto& [key, value] : result.error->context) {
      EXPECT_EQ(value.find("127.0.0.1"), std::string::npos) << key;
      EXPECT_EQ(value.find("unavailable"), std::string::npos) << key;
    }
  }

  umbra::base::SingleThreadTaskExecutor executor_;
  std::shared_ptr<umbra::base::SequencedTaskRunner> runner_;
  std::shared_ptr<CurlHttpTransport> transport_;
  std::unique_ptr<HttpTestServer> server_;
  LicenseExchangeConfig config_;
  std::unique_ptr<LicenseExchange> exchange_;
  std::atomic<bool> release_{false};
};

TEST_F(LicenseServerTest, ServerSeesConfiguredHeadersAndTheWrappedBody) {
  StartServerWithStatuses({200});
  config_.headers = {{.name = "Authorization", .value = "Bearer abc"},
                     {.name = "X-Tenant", .value = "lux"}};
  config_.body_template = R"({"challenge":"{challenge_base64}"})";
  config_.response_json_path = "data.license";
  const LicenseResult result = Exchange();
  ASSERT_TRUE(result.Succeeded());
  EXPECT_EQ(result.license, Bytes("license"));

  const std::vector<ServerRequest> requests = server_->Requests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests[0].method, "POST");
  EXPECT_EQ(requests[0].target, "/acquire");
  EXPECT_EQ(Header(requests[0], "authorization"), "Bearer abc");
  EXPECT_EQ(Header(requests[0], "x-tenant"), "lux");
  EXPECT_EQ(Header(requests[0], "content-type"), "application/octet-stream");
  EXPECT_EQ(requests[0].body, R"({"challenge":"AQID"})");
}

TEST_F(LicenseServerTest, RawChallengeAndRawLicenceByDefault) {
  StartServer([](ServerConnection& connection, const ServerRequest&) {
    test::SendResponse(connection, 200, {}, "raw licence");
  });
  const LicenseResult result = Exchange();
  ASSERT_TRUE(result.Succeeded());
  EXPECT_EQ(result.license, Bytes("raw licence"));
  const std::vector<ServerRequest> requests = server_->Requests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests[0].body, std::string("\x01\x02\x03", 3));
}

TEST_F(LicenseServerTest, HooksRewriteTheRequestAndUnwrapTheResponse) {
  StartServer([](ServerConnection& connection, const ServerRequest&) {
    test::SendResponse(connection, 200, {},
                       std::string("LUX:") + std::string(kWrappedLicence));
  });
  config_.response_json_path = "data.license";
  config_.request_filter =
      [runner = runner_](
          LicenseRequest request,
          std::function<void(absl::StatusOr<LicenseRequest>)> next) {
        request.headers.push_back({.name = "X-Token", .value = "signed"});
        request.body = "wrapped:" + request.body;
        runner->PostTask(
            [request = std::move(request), next = std::move(next)]() mutable {
              next(std::move(request));
            });
      };
  config_.response_filter =
      [](std::vector<uint8_t> body,
         const std::function<void(absl::StatusOr<std::vector<uint8_t>>)>&
             next) {
        constexpr size_t kPrefix = 4;
        if (body.size() < kPrefix) {
          next(absl::InvalidArgumentError("short"));
          return;
        }
        next(std::vector<uint8_t>(body.begin() + kPrefix, body.end()));
      };
  const LicenseResult result = Exchange();
  ASSERT_TRUE(result.Succeeded());
  EXPECT_EQ(result.license, Bytes("license"));
  const std::vector<ServerRequest> requests = server_->Requests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(Header(requests[0], "x-token"), "signed");
  EXPECT_EQ(requests[0].body, std::string("wrapped:\x01\x02\x03", 11));
}

TEST_F(LicenseServerTest, ServerErrorsAreRetriedUntilTheLicenceArrives) {
  StartServerWithStatuses({503, 200});
  config_.response_json_path = "data.license";
  const LicenseResult result = Exchange();
  ASSERT_TRUE(result.Succeeded());
  EXPECT_EQ(result.license, Bytes("license"));
  EXPECT_EQ(server_->Requests().size(), 2U);
}

TEST_F(LicenseServerTest, ExhaustedRetriesEndInARecoverableDrmError) {
  StartServerWithStatuses({502});
  const LicenseResult result = Exchange();
  ASSERT_FALSE(result.Succeeded());
  EXPECT_EQ(result.error->code, ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_EQ(result.error->category, umbra::base::ErrorCategory::kDrm);
  EXPECT_TRUE(result.error->retryable);
  EXPECT_EQ(result.error->severity, umbra::base::ErrorSeverity::kRecoverable);
  EXPECT_EQ(result.error->context.at("http_status"), "502");
  EXPECT_EQ(result.error->context.at("attempts"), "2");
  EXPECT_EQ(server_->Requests().size(), 2U);
  ExpectRedacted(result);
}

TEST_F(LicenseServerTest, DeniedLicencesAreNotRetried) {
  StartServerWithStatuses({403});
  const LicenseResult result = Exchange();
  ASSERT_FALSE(result.Succeeded());
  EXPECT_EQ(result.error->code, ErrorCode::kDrmLicenseDenied);
  EXPECT_FALSE(result.error->retryable);
  EXPECT_EQ(result.error->context.at("http_status"), "403");
  Settle(absl::Milliseconds(300));
  EXPECT_EQ(server_->Requests().size(), 1U);
  ExpectRedacted(result);
}

TEST_F(LicenseServerTest, ClientErrorsAreFatal) {
  StartServerWithStatuses({400});
  const LicenseResult result = Exchange();
  ASSERT_FALSE(result.Succeeded());
  EXPECT_EQ(result.error->code, ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_FALSE(result.error->retryable);
  EXPECT_EQ(result.error->severity, umbra::base::ErrorSeverity::kFatal);
  Settle(absl::Milliseconds(300));
  EXPECT_EQ(server_->Requests().size(), 1U);
  ExpectRedacted(result);
}

TEST_F(LicenseServerTest, StalledServersTimeOutAndAreRetried) {
  StartServer([this](ServerConnection& connection, const ServerRequest&) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!release_.load() && connection.Open() &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  });
  config_.timeout = absl::Milliseconds(300);
  const LicenseResult result = Exchange();
  ASSERT_FALSE(result.Succeeded());
  EXPECT_EQ(result.error->code, ErrorCode::kDrmLicenseTimeout);
  EXPECT_EQ(result.error->category, umbra::base::ErrorCategory::kDrm);
  EXPECT_TRUE(result.error->retryable);
  EXPECT_EQ(result.error->context.at("attempts"), "2");
  EXPECT_EQ(server_->Requests().size(), 2U);
  ExpectRedacted(result);
}

TEST_F(LicenseServerTest, AnUnreachableServerIsARecoverableDrmError) {
  StartServerWithStatuses({200});
  server_->Stop();
  server_.reset();
  const LicenseResult result = Exchange();
  ASSERT_FALSE(result.Succeeded());
  EXPECT_EQ(result.error->code, ErrorCode::kDrmLicenseRequestFailed);
  EXPECT_TRUE(result.error->retryable);
  EXPECT_EQ(result.error->context.at("attempts"), "2");
  ExpectRedacted(result);
}

}
}
