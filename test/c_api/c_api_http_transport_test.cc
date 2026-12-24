#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/host_http_transport.h"

namespace {

using umbra::c_api::internal::HostHttpTransport;

struct HostRequestRecord {
  lux_http_handle id = 0;
  uint32_t method = 0;
  uint32_t request_class = 0;
  uint32_t priority = 0;
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  bool has_range = false;
  bool has_range_length = false;
  uint64_t range_offset = 0;
  uint64_t range_length = 0;
  bool include_credentials = false;
  bool allow_https_downgrade = false;
  uint32_t max_redirects = 0;
  uint32_t connect_timeout_ms = 0;
};

struct Host {
  std::mutex mutex;
  std::vector<HostRequestRecord> requests;
  std::vector<lux_http_handle> cancelled;
  std::vector<lux_http_handle> paused;
  std::vector<lux_http_handle> resumed;
  int released = 0;
  std::function<void(const HostRequestRecord&)> on_start;

  static void Start(void* user_data, lux_http_handle id,
                    const lux_http_request* description) {
    auto* host = static_cast<Host*>(user_data);
    HostRequestRecord record;
    record.id = id;
    record.method = description->method;
    record.request_class = description->request_class;
    record.priority = description->priority;
    record.url.assign(description->url, description->url_size);
    for (const lux_http_header& header :
         std::span(description->headers, description->header_count)) {
      record.headers.emplace_back(std::string(header.name, header.name_size),
                                  std::string(header.value, header.value_size));
    }
    record.body.assign(reinterpret_cast<const char*>(description->body),
                       description->body_size);
    record.has_range = description->has_range != 0;
    record.has_range_length = description->has_range_length != 0;
    record.range_offset = description->range_offset;
    record.range_length = description->range_length;
    record.include_credentials = description->include_credentials != 0;
    record.allow_https_downgrade = description->allow_https_downgrade != 0;
    record.max_redirects = description->max_redirects;
    record.connect_timeout_ms = description->connect_timeout_ms;
    {
      const std::scoped_lock lock(host->mutex);
      host->requests.push_back(record);
    }
    if (host->on_start) {
      host->on_start(record);
    }
  }

  static void Cancel(void* user_data, lux_http_handle id) {
    auto* host = static_cast<Host*>(user_data);
    const std::scoped_lock lock(host->mutex);
    host->cancelled.push_back(id);
  }

  static void Pause(void* user_data, lux_http_handle id) {
    auto* host = static_cast<Host*>(user_data);
    const std::scoped_lock lock(host->mutex);
    host->paused.push_back(id);
  }

  static void Resume(void* user_data, lux_http_handle id) {
    auto* host = static_cast<Host*>(user_data);
    const std::scoped_lock lock(host->mutex);
    host->resumed.push_back(id);
  }

  static void Release(void* user_data) {
    auto* host = static_cast<Host*>(user_data);
    const std::scoped_lock lock(host->mutex);
    ++host->released;
  }

  lux_http_transport Table() {
    return {.struct_size = sizeof(lux_http_transport),
            .user_data = this,
            .start = &Host::Start,
            .cancel = &Host::Cancel,
            .pause = &Host::Pause,
            .resume = &Host::Resume,
            .release = &Host::Release};
  }
};

struct Delivered {
  std::vector<penumbra::HttpResponseHead> heads;
  std::string body;
  std::vector<penumbra::HttpMetrics> completions;
  std::vector<absl::Status> errors;
  absl::Status chunk_result = absl::OkStatus();
  std::function<void()> on_chunk;
};

class Callbacks final : public penumbra::HttpTransportCallbacks {
 public:
  explicit Callbacks(std::shared_ptr<Delivered> delivered)
      : delivered_(std::move(delivered)) {}
  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    delivered_->heads.push_back(std::move(head));
    return absl::OkStatus();
  }
  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    delivered_->body.append(reinterpret_cast<const char*>(chunk.data.data()),
                            chunk.data.size());
    if (delivered_->on_chunk) {
      delivered_->on_chunk();
    }
    return delivered_->chunk_result;
  }
  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    delivered_->completions.push_back(std::move(metrics));
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status error) override {
    delivered_->errors.push_back(std::move(error));
    return absl::OkStatus();
  }

 private:
  std::shared_ptr<Delivered> delivered_;
};

lux_status Respond(lux_http_handle request, uint32_t status,
                   std::string_view final_url = {}, uint32_t buffered = 0) {
  const lux_http_response response{.struct_size = sizeof(lux_http_response),
                                   .status = status,
                                   .protocol = LUX_HTTP_PROTOCOL_2,
                                   .buffered = buffered,
                                   .final_url = final_url.data(),
                                   .final_url_size = final_url.size(),
                                   .headers = nullptr,
                                   .header_count = 0};
  return lux_http_request_respond(request, &response);
}

lux_status Receive(lux_http_handle request, std::string_view data) {
  return lux_http_request_receive(
      request, reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

class HostHttpTransportTest : public testing::Test {
 protected:
  void SetUp() override { Create(); }

  void Create() {
    const lux_http_transport table = host_.Table();
    transport_ = std::make_unique<HostHttpTransport>(
        table, [this](std::function<void()> task, std::chrono::microseconds) {
          tasks_.push_back(std::move(task));
        });
  }

  void RunTasks() {
    while (!tasks_.empty()) {
      const std::vector<std::function<void()>> ready =
          std::exchange(tasks_, {});
      for (const std::function<void()>& task : ready) {
        task();
      }
    }
  }

  static penumbra::HttpRequest Request(std::string url) {
    penumbra::HttpRequest request;
    request.url = std::move(url);
    return request;
  }

  std::unique_ptr<penumbra::HttpRequestHandle> Start(
      penumbra::HttpRequest request) {
    delivered_ = std::make_shared<Delivered>();
    auto started = transport_->Start(std::move(request),
                                     std::make_shared<Callbacks>(delivered_));
    EXPECT_TRUE(started.ok()) << started.status();
    return started.ok() ? std::move(*started) : nullptr;
  }

  lux_http_handle Launch() {
    RunTasks();
    return host_.requests.empty() ? 0 : host_.requests.back().id;
  }

  Host host_;
  std::vector<std::function<void()>> tasks_;
  std::shared_ptr<Delivered> delivered_;
  std::unique_ptr<HostHttpTransport> transport_;
};

TEST_F(HostHttpTransportTest, DescribesTheWholeRequestAfterStartReturns) {
  penumbra::HttpRequest request = Request("https://example.test/licence");
  request.method = penumbra::HttpMethod::kPost;
  request.headers = {{.name = "Authorization", .value = "Bearer token"},
                     {.name = "X-Empty", .value = ""}};
  request.range = penumbra::ByteRange{.offset = 7, .length = 9};
  request.body = penumbra::SharedBytes::Adopt({'a', 'b', 'c'});
  request.request_class = penumbra::RequestClass::kLicence;
  request.priority = penumbra::RequestPriority::kHigh;
  request.include_credentials = true;
  request.connect_timeout = absl::Seconds(3);
  request.redirects = {.max_redirects = 4, .allow_https_downgrade = true};
  const auto handle = Start(std::move(request));
  EXPECT_TRUE(host_.requests.empty());

  RunTasks();

  ASSERT_EQ(host_.requests.size(), 1U);
  const HostRequestRecord& seen = host_.requests.front();
  EXPECT_NE(seen.id, 0U);
  EXPECT_EQ(seen.method, LUX_HTTP_METHOD_POST);
  EXPECT_EQ(seen.request_class, LUX_HTTP_REQUEST_LICENCE);
  EXPECT_EQ(seen.priority, LUX_HTTP_PRIORITY_HIGH);
  EXPECT_EQ(seen.url, "https://example.test/licence");
  ASSERT_EQ(seen.headers.size(), 2U);
  EXPECT_EQ(seen.headers[0].first, "Authorization");
  EXPECT_EQ(seen.headers[0].second, "Bearer token");
  EXPECT_EQ(seen.headers[1].second, "");
  EXPECT_EQ(seen.body, "abc");
  EXPECT_TRUE(seen.has_range);
  EXPECT_TRUE(seen.has_range_length);
  EXPECT_EQ(seen.range_offset, 7U);
  EXPECT_EQ(seen.range_length, 9U);
  EXPECT_TRUE(seen.include_credentials);
  EXPECT_TRUE(seen.allow_https_downgrade);
  EXPECT_EQ(seen.max_redirects, 4U);
  EXPECT_EQ(seen.connect_timeout_ms, 3000U);
}

TEST_F(HostHttpTransportTest, DeliversHeadBodyAndMetricsOnce) {
  const auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();
  const std::string name = "Content-Type";
  const std::string value = "video/mp4";
  const lux_http_header header{.name = name.data(),
                               .name_size = name.size(),
                               .value = value.data(),
                               .value_size = value.size()};
  const lux_http_response response{.struct_size = sizeof(lux_http_response),
                                   .status = 206,
                                   .protocol = LUX_HTTP_PROTOCOL_3,
                                   .buffered = 0,
                                   .final_url = nullptr,
                                   .final_url_size = 0,
                                   .headers = &header,
                                   .header_count = 1};

  EXPECT_EQ(lux_http_request_respond(id, &response), LUX_STATUS_OK);
  EXPECT_EQ(Receive(id, "one"), LUX_STATUS_OK);
  EXPECT_EQ(Receive(id, ""), LUX_STATUS_OK);
  EXPECT_EQ(Receive(id, "two"), LUX_STATUS_OK);
  EXPECT_EQ(lux_http_request_finish(id), LUX_STATUS_OK);

  ASSERT_EQ(delivered_->heads.size(), 1U);
  EXPECT_EQ(delivered_->heads[0].status, 206);
  EXPECT_EQ(delivered_->heads[0].protocol, penumbra::HttpProtocol::kHttp3);
  EXPECT_EQ(delivered_->heads[0].final_url, "https://example.test/a");
  ASSERT_EQ(delivered_->heads[0].headers.size(), 1U);
  EXPECT_EQ(delivered_->heads[0].headers[0].value, "video/mp4");
  EXPECT_EQ(delivered_->body, "onetwo");
  ASSERT_EQ(delivered_->completions.size(), 1U);
  const penumbra::HttpMetrics& metrics = delivered_->completions[0];
  EXPECT_EQ(metrics.body_bytes, 6U);
  EXPECT_LE(metrics.request_start, metrics.response_start);
  EXPECT_LE(metrics.response_start, metrics.completion);
  EXPECT_FALSE(metrics.network_interval.has_value());
  EXPECT_EQ(lux_http_request_finish(id), LUX_STATUS_INVALID_HANDLE);
  EXPECT_EQ(Receive(id, "late"), LUX_STATUS_INVALID_HANDLE);
  EXPECT_EQ(lux_http_request_fail(id, LUX_HTTP_FAILURE_TIMEOUT),
            LUX_STATUS_INVALID_HANDLE);
  EXPECT_TRUE(host_.cancelled.empty());
  EXPECT_TRUE(delivered_->errors.empty());
}

TEST_F(HostHttpTransportTest, MeasuresABufferedResponseOverTheWholeRequest) {
  const auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();
  ASSERT_EQ(Respond(id, 200, {}, 1), LUX_STATUS_OK);
  ASSERT_EQ(Receive(id, "body"), LUX_STATUS_OK);
  ASSERT_EQ(lux_http_request_finish(id), LUX_STATUS_OK);

  ASSERT_EQ(delivered_->completions.size(), 1U);
  const penumbra::HttpMetrics& metrics = delivered_->completions[0];
  ASSERT_TRUE(metrics.network_interval.has_value());
  EXPECT_EQ(metrics.network_interval->start, metrics.request_start);
  EXPECT_EQ(metrics.network_interval->end, metrics.completion);
}

TEST_F(HostHttpTransportTest, RejectsMalformedAndOutOfOrderDeliveries) {
  const auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();

  EXPECT_EQ(Receive(id, "early"), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(lux_http_request_finish(id), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(lux_http_request_respond(id, nullptr), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(Respond(id, 100), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(lux_http_request_receive(id, nullptr, 3),
            LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(lux_http_request_fail(id, 99), LUX_STATUS_INVALID_ARGUMENT);
  lux_http_response response{};
  response.struct_size = sizeof(response) - 1;
  response.status = 200;
  EXPECT_EQ(lux_http_request_respond(id, &response),
            LUX_STATUS_INVALID_ARGUMENT);
  response.struct_size = sizeof(response);
  response.header_count = 1;
  EXPECT_EQ(lux_http_request_respond(id, &response),
            LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(Respond(id, 200), LUX_STATUS_OK);
  EXPECT_EQ(Respond(id, 200), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(delivered_->heads.size(), 1U);
  EXPECT_EQ(Respond(id + 1000, 200), LUX_STATUS_INVALID_HANDLE);
}

TEST_F(HostHttpTransportTest, MapsEachFailureToItsTransportStatus) {
  const std::vector<std::pair<uint32_t, absl::StatusCode>> cases = {
      {LUX_HTTP_FAILURE_CONNECTION, absl::StatusCode::kUnavailable},
      {LUX_HTTP_FAILURE_TIMEOUT, absl::StatusCode::kDeadlineExceeded},
      {LUX_HTTP_FAILURE_TLS, absl::StatusCode::kUnauthenticated},
      {LUX_HTTP_FAILURE_REDIRECT, absl::StatusCode::kFailedPrecondition},
      {LUX_HTTP_FAILURE_INVALID_REQUEST, absl::StatusCode::kInvalidArgument}};
  for (const auto& [failure, code] : cases) {
    const auto handle = Start(Request("https://example.test/a"));
    const lux_http_handle id = Launch();

    EXPECT_EQ(lux_http_request_fail(id, failure), LUX_STATUS_OK);

    ASSERT_EQ(delivered_->errors.size(), 1U);
    EXPECT_EQ(delivered_->errors[0].code(), code);
    EXPECT_EQ(delivered_->errors[0].message().starts_with("TLS:"),
              failure == LUX_HTTP_FAILURE_TLS);
  }
  EXPECT_TRUE(host_.cancelled.empty());
}

TEST_F(HostHttpTransportTest, CancelsOnlyRequestsTheHostHasSeen) {
  auto unseen = Start(Request("https://example.test/unseen"));
  unseen->Cancel();
  RunTasks();
  EXPECT_TRUE(host_.requests.empty());
  EXPECT_TRUE(host_.cancelled.empty());

  auto seen = Start(Request("https://example.test/seen"));
  const lux_http_handle id = Launch();
  seen->Cancel();
  seen->Cancel();
  seen.reset();

  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
  EXPECT_EQ(Respond(id, 200), LUX_STATUS_INVALID_HANDLE);
  EXPECT_TRUE(delivered_->heads.empty());
}

TEST_F(HostHttpTransportTest, DestroyingTheHandleCancels) {
  auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();

  handle.reset();

  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
}

TEST_F(HostHttpTransportTest, ForwardsPauseAndResumeWhenTheStateChanges) {
  auto handle = Start(Request("https://example.test/a"));
  EXPECT_TRUE(handle->Pause().ok());
  EXPECT_TRUE(host_.paused.empty());
  const lux_http_handle id = Launch();
  EXPECT_EQ(host_.paused, std::vector<lux_http_handle>{id});

  EXPECT_TRUE(handle->Pause().ok());
  EXPECT_TRUE(handle->Resume().ok());
  EXPECT_TRUE(handle->Resume().ok());

  EXPECT_EQ(host_.paused.size(), 1U);
  EXPECT_EQ(host_.resumed, std::vector<lux_http_handle>{id});
  handle->Cancel();
  EXPECT_EQ(handle->Pause().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(handle->Resume().code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(HostHttpTransportTest, RefusesARedirectFromHttpsToHttp) {
  const auto handle = Start(Request("HTTPS://example.test/a"));
  const lux_http_handle id = Launch();

  EXPECT_EQ(Respond(id, 200, "http://example.test/a"),
            LUX_STATUS_INVALID_ARGUMENT);

  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
  ASSERT_EQ(delivered_->errors.size(), 1U);
  EXPECT_EQ(delivered_->errors[0].code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(delivered_->heads.empty());
}

TEST_F(HostHttpTransportTest, AllowsTheDowngradeWhenTheRequestDoes) {
  penumbra::HttpRequest request = Request("https://example.test/a");
  request.redirects.allow_https_downgrade = true;
  const auto handle = Start(std::move(request));
  const lux_http_handle id = Launch();

  EXPECT_EQ(Respond(id, 200, "http://example.test/a"), LUX_STATUS_OK);

  ASSERT_EQ(delivered_->heads.size(), 1U);
  EXPECT_EQ(delivered_->heads[0].final_url, "http://example.test/a");
}

TEST_F(HostHttpTransportTest, FailsClosedWhenPostQuantumTlsIsRequired) {
  transport_->SetTlsPostQuantumMode(penumbra::TlsPostQuantumMode::kRequire);
  const auto handle = Start(Request("https://example.test/a"));

  RunTasks();

  EXPECT_TRUE(host_.requests.empty());
  EXPECT_TRUE(host_.cancelled.empty());
  ASSERT_EQ(delivered_->errors.size(), 1U);
  EXPECT_TRUE(delivered_->errors[0]
                  .GetPayload(penumbra::kTlsPostQuantumRequiredPayload)
                  .has_value());
}

TEST_F(HostHttpTransportTest, AbortsARequestWhoseBodyTheEngineRefuses) {
  const auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();
  delivered_->chunk_result = absl::UnavailableError("full");
  ASSERT_EQ(Respond(id, 200), LUX_STATUS_OK);

  EXPECT_EQ(Receive(id, "body"), LUX_STATUS_INVALID_HANDLE);

  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
  ASSERT_EQ(delivered_->errors.size(), 1U);
  EXPECT_EQ(delivered_->errors[0].code(), absl::StatusCode::kAborted);
}

TEST_F(HostHttpTransportTest, AllowsTheEngineToPauseFromInsideADelivery) {
  auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();
  delivered_->on_chunk = [&handle] { EXPECT_TRUE(handle->Pause().ok()); };
  ASSERT_EQ(Respond(id, 200), LUX_STATUS_OK);

  EXPECT_EQ(Receive(id, "body"), LUX_STATUS_OK);

  EXPECT_EQ(host_.paused, std::vector<lux_http_handle>{id});
}

TEST_F(HostHttpTransportTest, StopsOnceNoDeliveryIsInProgress) {
  auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();
  absl::Status during;
  delivered_->on_chunk = [this, &during] { during = transport_->Stop(); };
  ASSERT_EQ(Respond(id, 200), LUX_STATUS_OK);
  ASSERT_EQ(Receive(id, "body"), LUX_STATUS_OK);

  EXPECT_EQ(during.code(), absl::StatusCode::kUnavailable);
  EXPECT_TRUE(transport_->Stop().ok());
  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
  EXPECT_EQ(lux_http_request_finish(id), LUX_STATUS_INVALID_HANDLE);
  auto refused = transport_->Start(Request("https://example.test/b"),
                                   std::make_shared<Callbacks>(delivered_));
  EXPECT_EQ(refused.status().code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(HostHttpTransportTest, RejectsInvalidRequests) {
  const auto start = [this](penumbra::HttpRequest request) {
    return transport_
        ->Start(std::move(request),
                std::make_shared<Callbacks>(std::make_shared<Delivered>()))
        .status()
        .code();
  };
  EXPECT_EQ(start(Request("")), absl::StatusCode::kInvalidArgument);
  penumbra::HttpRequest timeout = Request("https://example.test/a");
  timeout.connect_timeout = absl::ZeroDuration();
  EXPECT_EQ(start(timeout), absl::StatusCode::kInvalidArgument);
  penumbra::HttpRequest redirects = Request("https://example.test/a");
  redirects.redirects.max_redirects = -1;
  EXPECT_EQ(start(redirects), absl::StatusCode::kInvalidArgument);
  penumbra::HttpRequest body = Request("https://example.test/a");
  body.body = penumbra::SharedBytes::Adopt({'x'});
  EXPECT_EQ(start(body), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(transport_->Start(Request("https://example.test/a"), nullptr)
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_F(HostHttpTransportTest, ReleasesAdoptedUserDataAfterTheLastRequest) {
  transport_->AdoptUserData();
  auto handle = Start(Request("https://example.test/a"));
  const lux_http_handle id = Launch();

  transport_.reset();
  EXPECT_EQ(host_.cancelled, std::vector<lux_http_handle>{id});
  EXPECT_EQ(host_.released, 0);
  handle.reset();

  EXPECT_EQ(host_.released, 1);
}

TEST_F(HostHttpTransportTest, LeavesUserDataThatWasNeverAdopted) {
  transport_.reset();

  EXPECT_EQ(host_.released, 0);
}

TEST(HostHttpTransportTableTest, RequiresEveryFunctionButRelease) {
  Host host;
  const lux_http_transport complete = host.Table();
  EXPECT_TRUE(umbra::c_api::internal::IsValidHostHttpTransport(complete));
  lux_http_transport short_table = complete;
  short_table.struct_size = offsetof(lux_http_transport, release);
  EXPECT_TRUE(umbra::c_api::internal::IsValidHostHttpTransport(short_table));
  short_table.struct_size -= 1;
  EXPECT_FALSE(umbra::c_api::internal::IsValidHostHttpTransport(short_table));
  for (const auto member :
       {&lux_http_transport::cancel, &lux_http_transport::pause,
        &lux_http_transport::resume}) {
    lux_http_transport missing = complete;
    missing.*member = nullptr;
    EXPECT_FALSE(umbra::c_api::internal::IsValidHostHttpTransport(missing));
  }
  lux_http_transport missing = complete;
  missing.start = nullptr;
  EXPECT_FALSE(umbra::c_api::internal::IsValidHostHttpTransport(missing));
}

#ifdef LUX_C_API_DESKTOP_PLAYBACK

class CApiHostTransportPlaybackTest : public testing::Test {
 protected:
  void SetUp() override {
    std::ifstream input(std::filesystem::path(LUX_PROGRESSIVE_FIXTURE_DIR) /
                            "progressive_faststart.mp4",
                        std::ios::binary);
    file_.assign(std::istreambuf_iterator<char>(input),
                 std::istreambuf_iterator<char>());
    ASSERT_FALSE(file_.empty());
    table_ = host_.Table();
    config_.struct_size = sizeof(config_);
    config_.notify = [](void* data) {
      auto* test = static_cast<CApiHostTransportPlaybackTest*>(data);
      const std::scoped_lock lock(test->mutex_);
      ++test->notifications_;
      test->notified_.notify_all();
    };
    config_.user_data = this;
    config_.headless = 1;
    config_.http_transport = &table_;
  }

  void TearDown() override {
    if (player_ != 0) {
      EXPECT_EQ(lux_player_destroy(player_), LUX_STATUS_OK);
    }
  }

  void Load() {
    ASSERT_EQ(lux_player_create(&config_, &player_), LUX_STATUS_OK);
    const std::string source = "https://media.example.test/clip.mp4";
    ASSERT_EQ(lux_player_set_source(player_, source.data(), source.size()),
              LUX_STATUS_OK);
  }

  void Serve(const HostRequestRecord& request) {
    const size_t offset =
        request.has_range ? static_cast<size_t>(request.range_offset) : 0;
    ASSERT_LE(offset, file_.size());
    size_t length = file_.size() - offset;
    if (request.has_range_length && request.range_length < length) {
      length = static_cast<size_t>(request.range_length);
    }
    std::vector<std::pair<std::string, std::string>> headers = {
        {"Content-Type", "video/mp4"},
        {"Content-Length", std::to_string(length)},
        {"Accept-Ranges", "bytes"}};
    if (request.has_range) {
      headers.emplace_back("Content-Range",
                           "bytes " + std::to_string(offset) + "-" +
                               std::to_string(offset + length - 1) + "/" +
                               std::to_string(file_.size()));
    }
    std::vector<lux_http_header> views;
    views.reserve(headers.size());
    for (const auto& [name, value] : headers) {
      views.push_back({.name = name.data(),
                       .name_size = name.size(),
                       .value = value.data(),
                       .value_size = value.size()});
    }
    const lux_http_response response{.struct_size = sizeof(lux_http_response),
                                     .status = request.has_range ? 206U : 200U,
                                     .protocol = LUX_HTTP_PROTOCOL_2,
                                     .buffered = 1,
                                     .final_url = nullptr,
                                     .final_url_size = 0,
                                     .headers = views.data(),
                                     .header_count = views.size()};
    if (lux_http_request_respond(request.id, &response) != LUX_STATUS_OK ||
        Receive(request.id, std::string_view(file_).substr(offset, length)) !=
            LUX_STATUS_OK) {
      return;
    }
    static_cast<void>(lux_http_request_finish(request.id));
  }

  std::optional<uint32_t> DrainUntil(
      uint32_t wanted, const std::function<void()>& between = {}) {
    const auto deadline = std::chrono::steady_clock::now() + kPatience;
    int seen = 0;
    for (;;) {
      lux_event event{};
      event.struct_size = sizeof(event);
      uint8_t available = 0;
      do {
        if (lux_player_poll_event(player_, &event, &available) !=
            LUX_STATUS_OK) {
          return std::nullopt;
        }
        if (available != 0 &&
            (event.type == wanted || event.type == LUX_EVENT_ERROR)) {
          return event.type;
        }
      } while (available != 0);
      if (between) {
        between();
      }
      std::unique_lock lock(mutex_);
      const bool notified = notified_.wait_for(
          lock, timer_period_, [this, seen] { return notifications_ > seen; });
      if (!notified && (timer_period_ >= kPatience ||
                        std::chrono::steady_clock::now() > deadline)) {
        return std::nullopt;
      }
      seen = notifications_;
    }
  }

  std::vector<HostRequestRecord> TakeRequests() {
    const std::scoped_lock lock(host_.mutex);
    std::vector<HostRequestRecord> taken(
        host_.requests.begin() + static_cast<std::ptrdiff_t>(served_),
        host_.requests.end());
    served_ = host_.requests.size();
    return taken;
  }

  static constexpr std::chrono::milliseconds kPatience{30000};

  std::chrono::milliseconds timer_period_ = kPatience;
  Host host_;
  lux_http_transport table_{};
  lux_player_config config_{};
  lux_handle player_ = 0;
  std::string file_;
  std::mutex mutex_;
  std::condition_variable notified_;
  int notifications_ = 0;
  size_t served_ = 0;
};

TEST_F(CApiHostTransportPlaybackTest, LoadsMetadataThroughTheHostStack) {
  Load();

  const auto reached = DrainUntil(LUX_EVENT_LOADEDMETADATA, [this] {
    for (const HostRequestRecord& request : TakeRequests()) {
      Serve(request);
    }
  });

  EXPECT_EQ(reached, std::optional<uint32_t>(LUX_EVENT_LOADEDMETADATA));
  double duration = 0;
  EXPECT_EQ(lux_player_get_duration(player_, &duration), LUX_STATUS_OK);
  EXPECT_GT(duration, 0);
  ASSERT_FALSE(host_.requests.empty());
  EXPECT_EQ(host_.requests.front().url, "https://media.example.test/clip.mp4");
  EXPECT_EQ(host_.released, 0);
  ASSERT_EQ(lux_player_destroy(player_), LUX_STATUS_OK);
  player_ = 0;
  EXPECT_EQ(host_.released, 1);
}

TEST_F(CApiHostTransportPlaybackTest, NotifiesWhenAnotherThreadDelivers) {
  std::vector<std::thread> deliveries;
  Load();

  const auto reached =
      DrainUntil(LUX_EVENT_LOADEDMETADATA, [this, &deliveries] {
        for (const HostRequestRecord& request : TakeRequests()) {
          deliveries.emplace_back([this, request] { Serve(request); });
        }
      });
  for (std::thread& delivery : deliveries) {
    delivery.join();
  }

  EXPECT_EQ(reached, std::optional<uint32_t>(LUX_EVENT_LOADEDMETADATA));
}

TEST_F(CApiHostTransportPlaybackTest, ReportsAHostFailureAsAPlayerError) {
  timer_period_ = std::chrono::milliseconds(10);
  Load();
  ASSERT_EQ(lux_settings_set(player_, "network.retry.max_attempts",
                             sizeof("network.retry.max_attempts") - 1, "1", 1),
            LUX_STATUS_OK);

  const auto reached = DrainUntil(LUX_EVENT_LOADEDMETADATA, [this] {
    for (const HostRequestRecord& request : TakeRequests()) {
      EXPECT_EQ(lux_http_request_fail(request.id, LUX_HTTP_FAILURE_CONNECTION),
                LUX_STATUS_OK);
    }
  });

  EXPECT_EQ(reached, std::optional<uint32_t>(LUX_EVENT_ERROR));
}

TEST_F(CApiHostTransportPlaybackTest, RejectsAnIncompleteTableWithoutRelease) {
  table_.start = nullptr;

  EXPECT_EQ(lux_player_create(&config_, &player_), LUX_STATUS_INVALID_ARGUMENT);

  EXPECT_EQ(player_, 0U);
  EXPECT_EQ(host_.released, 0);
}

TEST_F(CApiHostTransportPlaybackTest, IgnoresTheFieldInAnOlderConfiguration) {
  table_.start = nullptr;
  config_.struct_size = offsetof(lux_player_config, http_transport);

  EXPECT_EQ(lux_player_create(&config_, &player_), LUX_STATUS_OK);

  ASSERT_EQ(lux_player_destroy(player_), LUX_STATUS_OK);
  player_ = 0;
  EXPECT_EQ(host_.released, 0);
}

#endif

}
