#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "device.h"
#include "gtest/gtest.h"
#include "http_test_server.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/single_thread_task_executor.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/base/url_redactor.h"
#include "umbra/source/byte_stream_data_source.h"
#include "umbra/source/data_source.h"
#include "umbra/source/http_byte_stream_provider.h"
#include "umbra/source/read_request.h"

namespace penumbra::android::test {
namespace {

using desktop::test::HttpTestServer;
using desktop::test::SendHead;
using desktop::test::SendResponse;
using desktop::test::ServerConnection;
using desktop::test::ServerHandler;
using desktop::test::ServerRequest;

constexpr std::chrono::seconds kWait{60};
constexpr size_t kMebibyte = 1048576;

std::string Pattern(size_t size) {
  std::string bytes(size, '\0');
  for (size_t i = 0; i < size; ++i) {
    bytes[i] = static_cast<char>((i * 31 + 17) & 0xFF);
  }
  return bytes;
}

std::string Header(const ServerRequest& request, const std::string& name) {
  const auto found = request.headers.find(name);
  return found == request.headers.end() ? std::string() : found->second;
}

void WriteBody(ServerConnection& connection, std::string_view body) {
  constexpr size_t kPiece = 16384;
  for (size_t position = 0; position < body.size() && connection.Open();
       position += kPiece) {
    connection.Write(body.substr(position, kPiece));
  }
}

ServerHandler FileHandler(std::string content) {
  return [content = std::move(content)](ServerConnection& connection,
                                        const ServerRequest& request) {
    const std::string range = Header(request, "range");
    if (!range.starts_with("bytes=")) {
      if (SendHead(connection, 200,
                   {{.name = "Accept-Ranges", .value = "bytes"},
                    {.name = "Content-Length",
                     .value = absl::StrCat(content.size())}})) {
        WriteBody(connection, content);
      }
      return;
    }
    const size_t first = std::stoull(range.substr(6));
    if (first >= content.size()) {
      SendResponse(connection, 416,
                   {{.name = "Content-Range",
                     .value = absl::StrCat("bytes */", content.size())}},
                   "");
      return;
    }
    if (SendHead(
            connection, 206,
            {{.name = "Accept-Ranges", .value = "bytes"},
             {.name = "Content-Range",
              .value = absl::StrCat("bytes ", first, "-", content.size() - 1,
                                    "/", content.size())},
             {.name = "Content-Length",
              .value = absl::StrCat(content.size() - first)}})) {
      WriteBody(connection, std::string_view(content).substr(first));
    }
  };
}

class Collector final : public HttpTransportCallbacks {
 public:
  absl::Status OnResponse(HttpResponseHead value) override {
    const std::scoped_lock lock(mutex_);
    head = std::move(value);
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnChunk(HttpChunk chunk) override {
    const std::scoped_lock lock(mutex_);
    const auto view = chunk.data.span();
    body.append(view.begin(), view.end());
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnComplete(HttpMetrics value) override {
    const std::scoped_lock lock(mutex_);
    metrics = std::move(value);
    wake_.notify_all();
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status value) override {
    const std::scoped_lock lock(mutex_);
    error = std::move(value);
    wake_.notify_all();
    return absl::OkStatus();
  }

  bool WaitFor(const std::function<bool()>& done) {
    std::unique_lock lock(mutex_);
    return wake_.wait_for(lock, kWait, done);
  }
  bool WaitTerminal() {
    return WaitFor([this] { return metrics.has_value() || error.has_value(); });
  }
  size_t BodySize() {
    const std::scoped_lock lock(mutex_);
    return body.size();
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::optional<HttpResponseHead> head;
  std::string body;
  std::optional<HttpMetrics> metrics;
  std::optional<absl::Status> error;
};

class Reports final : public umbra::source::HttpRequestObserver {
 public:
  void OnRequestComplete(
      const umbra::source::HttpRequestReport& report) override {
    reports.push_back(report);
  }
  std::vector<umbra::source::HttpRequestReport> reports;
};

class StreamRecorder final : public ByteStreamCallbacks {
 public:
  absl::Status OnOpen(ByteStreamInfo) override { return absl::OkStatus(); }
  absl::Status OnData(ByteStreamChunk chunk) override {
    const auto view = chunk.data.span();
    data.append(view.begin(), view.end());
    return absl::OkStatus();
  }
  absl::Status OnEnd() override {
    ended = true;
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status) override { return absl::OkStatus(); }

  std::string data;
  bool ended = false;
};

class AndroidSourceTest : public ::testing::TestWithParam<HttpStackKind> {
 protected:
  AndroidSourceTest()
      : executor_(umbra::base::GetDefaultTickClock()),
        runner_(executor_.CreateSequencedTaskRunner(
            umbra::base::TaskPriority::kControl)),
        redactor_(std::make_shared<umbra::base::UrlRedactor>()),
        observer_(std::make_shared<Reports>()) {}

  void SetUp() override {
    transport_ = MakeDeviceTransport(GetParam());
    ASSERT_NE(transport_, nullptr);
  }

  void TearDown() override {
    runner_->PostTask([this] {
      sources_.clear();
      streams_.clear();
      provider_.reset();
    });
    executor_.RunUntilIdle();
    handle_.reset();
    for (const auto& server : servers_) {
      server->Stop();
    }
  }

  std::string Serve(ServerHandler handler) {
    auto server = HttpTestServer::Start(false, std::move(handler));
    EXPECT_TRUE(server.ok()) << server.status();
    servers_.push_back(*std::move(server));
    return servers_.back()->BaseUrl();
  }

  std::shared_ptr<Collector> Fetch(HttpRequest request) {
    auto collector = std::make_shared<Collector>();
    auto handle = transport_->Start(std::move(request), collector);
    EXPECT_TRUE(handle.ok()) << handle.status();
    if (handle.ok()) {
      handle_ = *std::move(handle);
    }
    return collector;
  }

  void MakeProvider(umbra::source::HttpByteStreamOptions options = {}) {
    umbra::source::HttpByteStreamDependencies dependencies;
    dependencies.transport = transport_;
    dependencies.runner = runner_;
    dependencies.redactor = redactor_;
    dependencies.observer = observer_;
    auto provider = umbra::source::HttpByteStreamProvider::Create(
        std::move(dependencies), std::move(options));
    ASSERT_TRUE(provider.ok()) << provider.status();
    provider_ = *std::move(provider);
  }

  bool RunUntil(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + kWait;
    while (std::chrono::steady_clock::now() < deadline) {
      executor_.RunUntilIdle();
      if (done()) {
        return true;
      }
      std::unique_lock lock(idle_mutex_);
      idle_.wait_for(lock, std::chrono::milliseconds(2));
    }
    return false;
  }

  absl::StatusOr<std::shared_ptr<umbra::source::DataSource>> OpenSource(
      const std::string& url, uint64_t offset = 0) {
    std::optional<absl::StatusOr<std::shared_ptr<umbra::source::DataSource>>>
        result;
    std::shared_ptr<umbra::source::OpenRequest> request;
    runner_->PostTask([&] {
      ByteStreamRequest stream_request;
      stream_request.url = url;
      stream_request.offset = offset;
      request = umbra::source::ByteStreamDataSource::Open(
          provider_, std::move(stream_request), runner_, redactor_, {},
          [&](absl::StatusOr<std::shared_ptr<umbra::source::DataSource>> r) {
            result = std::move(r);
          });
    });
    EXPECT_TRUE(RunUntil([&] { return result.has_value(); }));
    if (!result.has_value()) {
      return absl::InternalError("open did not finish");
    }
    if (result->ok()) {
      sources_.push_back(**result);
    }
    return *std::move(result);
  }

  absl::StatusOr<std::string> ReadAt(umbra::source::DataSource& source,
                                     uint64_t offset, size_t size) {
    std::optional<absl::StatusOr<SharedBytes>> result;
    std::shared_ptr<umbra::source::ReadRequest> request;
    runner_->PostTask([&] {
      request = source.Read(offset, size, [&](absl::StatusOr<SharedBytes> r) {
        result = std::move(r);
      });
    });
    EXPECT_TRUE(RunUntil([&] { return result.has_value(); }));
    if (!result.has_value()) {
      return absl::InternalError("read did not finish");
    }
    if (!result->ok()) {
      return result->status();
    }
    const auto view = (*result)->span();
    return std::string(view.begin(), view.end());
  }

  static std::optional<umbra::base::ErrorCode> CodeOf(
      const absl::Status& status) {
    const auto detail = umbra::base::GetErrorDetail(status);
    if (!detail.ok() || !detail->has_value()) {
      return std::nullopt;
    }
    return detail->value().code;
  }

  umbra::base::SingleThreadTaskExecutor executor_;
  std::shared_ptr<umbra::base::SequencedTaskRunner> runner_;
  std::shared_ptr<umbra::base::UrlRedactor> redactor_;
  std::shared_ptr<Reports> observer_;
  std::shared_ptr<HttpTransport> transport_;
  std::unique_ptr<HttpRequestHandle> handle_;
  std::shared_ptr<umbra::source::HttpByteStreamProvider> provider_;
  std::vector<std::shared_ptr<umbra::source::DataSource>> sources_;
  std::vector<std::unique_ptr<ByteStream>> streams_;
  std::vector<std::unique_ptr<HttpTestServer>> servers_;
  std::mutex idle_mutex_;
  std::condition_variable idle_;
};

TEST_P(AndroidSourceTest, ReadsARangeAndSeeksWithoutRestartingAtZero) {
  const std::string content = Pattern(8 * kMebibyte);
  const std::string base = Serve(FileHandler(content));
  MakeProvider();
  auto source = OpenSource(base + "/movie.mp4");
  ASSERT_TRUE(source.ok()) << source.status();
  EXPECT_TRUE((*source)->Info().seekable);
  EXPECT_EQ((*source)->Info().size, content.size());
  const auto head = ReadAt(**source, 0, 1000);
  ASSERT_TRUE(head.ok()) << head.status();
  EXPECT_EQ(*head, content.substr(0, 1000));
  const auto far = ReadAt(**source, 6 * kMebibyte, 1000);
  ASSERT_TRUE(far.ok()) << far.status();
  EXPECT_EQ(*far, content.substr(6 * kMebibyte, 1000));
}

TEST_P(AndroidSourceTest, AnOffsetAtTheEndIsAnEmptyStreamFrom416) {
  const std::string content = Pattern(1234);
  const std::string base = Serve(FileHandler(content));
  MakeProvider();
  auto source = OpenSource(base + "/movie.mp4", content.size());
  ASSERT_TRUE(source.ok()) << source.status();
  const auto empty = ReadAt(**source, content.size(), 10);
  ASSERT_TRUE(empty.ok()) << empty.status();
  EXPECT_TRUE(empty->empty());
}

TEST_P(AndroidSourceTest, TheTransportFollowsRedirectsItself) {
  const std::string content = Pattern(100000);
  const std::string base =
      Serve([file = FileHandler(content)](ServerConnection& connection,
                                          const ServerRequest& request) {
        if (request.target == "/start") {
          SendResponse(connection, 302, {{.name = "Location", .value = "file"}},
                       "moved");
          return;
        }
        file(connection, request);
      });
  HttpRequest request;
  request.url = base + "/start";
  const auto collector = Fetch(std::move(request));
  ASSERT_TRUE(collector->WaitTerminal());
  ASSERT_TRUE(collector->metrics.has_value());
  EXPECT_EQ(collector->metrics->final_url, base + "/file");
  EXPECT_EQ(collector->body, content);
  EXPECT_EQ(servers_[0]->Requests().size(), 2U);
}

TEST_P(AndroidSourceTest, ARedirectLoopStopsAtTheLimit) {
  const std::string base = Serve([](ServerConnection& connection,
                                    const ServerRequest&) {
    SendResponse(connection, 302, {{.name = "Location", .value = "/loop"}}, "");
  });
  MakeProvider();
  auto source = OpenSource(base + "/loop");
  ASSERT_FALSE(source.ok());
  EXPECT_EQ(CodeOf(source.status()),
            umbra::base::ErrorCode::kNetworkRedirectRefused);
  EXPECT_EQ(servers_[0]->Requests().size(), 21U);
}

TEST_P(AndroidSourceTest, ACrossOriginRedirectDropsCredentials) {
  const std::string target =
      Serve([](ServerConnection& connection, const ServerRequest&) {
        SendResponse(connection, 200, {}, "ok");
      });
  const std::string base =
      Serve([target](ServerConnection& connection, const ServerRequest&) {
        SendResponse(connection, 307,
                     {{.name = "Location", .value = target + "/to"}}, "");
      });
  HttpRequest request;
  request.method = HttpMethod::kPost;
  request.url = base + "/from";
  request.headers = {{.name = "Authorization", .value = "Bearer secret"},
                     {.name = "Content-Type", .value = "text/plain"}};
  request.body = SharedBytes::Adopt({'b', 'o', 'd', 'y'});
  const auto collector = Fetch(std::move(request));
  ASSERT_TRUE(collector->WaitTerminal());
  ASSERT_TRUE(collector->metrics.has_value());
  const std::vector<ServerRequest> first = servers_[1]->Requests();
  const std::vector<ServerRequest> second = servers_[0]->Requests();
  ASSERT_EQ(first.size(), 1U);
  ASSERT_EQ(second.size(), 1U);
  EXPECT_EQ(Header(first[0], "authorization"), "Bearer secret");
  EXPECT_EQ(first[0].body, "body");
  EXPECT_EQ(second[0].method, "POST");
  EXPECT_EQ(second[0].body, "body");
  EXPECT_EQ(Header(second[0], "authorization"), "");
}

TEST_P(AndroidSourceTest, AHeadHasNoBody) {
  const std::string base =
      Serve([](ServerConnection& connection, const ServerRequest&) {
        SendHead(connection, 200, {{.name = "Content-Length", .value = "10"}});
      });
  HttpRequest request;
  request.method = HttpMethod::kHead;
  request.url = base + "/head";
  const auto collector = Fetch(std::move(request));
  ASSERT_TRUE(collector->WaitTerminal());
  ASSERT_TRUE(collector->metrics.has_value());
  EXPECT_TRUE(collector->body.empty());
  EXPECT_EQ(servers_[0]->Requests().at(0).method, "HEAD");
}

TEST_P(AndroidSourceTest, ServerErrorsKeepTheirStatusAndRetryAfter) {
  const std::string base =
      Serve([](ServerConnection& connection, const ServerRequest&) {
        SendResponse(connection, 503, {{.name = "Retry-After", .value = "2"}},
                     "busy");
      });
  MakeProvider();
  auto source = OpenSource(base + "/movie.mp4");
  ASSERT_FALSE(source.ok());
  EXPECT_EQ(CodeOf(source.status()),
            umbra::base::ErrorCode::kNetworkServerError);
  const auto detail = umbra::base::GetErrorDetail(source.status());
  ASSERT_TRUE(detail.ok() && detail->has_value());
  EXPECT_EQ(detail->value().context.at("retry_after"), "2");
}

TEST_P(AndroidSourceTest, ASilentServerTripsTheIdleReadTimer) {
  std::atomic<bool> release = false;
  const std::string base =
      Serve([&release](ServerConnection& connection, const ServerRequest&) {
        std::mutex mutex;
        std::condition_variable idle;
        std::unique_lock lock(mutex);
        while (connection.Open() && !release) {
          idle.wait_for(lock, std::chrono::milliseconds(5));
        }
      });
  umbra::source::HttpByteStreamOptions options;
  options.connect_timeout = absl::Milliseconds(500);
  options.read_timeout = absl::Milliseconds(500);
  MakeProvider(std::move(options));
  auto source = OpenSource(base + "/movie.mp4");
  release = true;
  ASSERT_FALSE(source.ok());
  EXPECT_EQ(CodeOf(source.status()), umbra::base::ErrorCode::kNetworkTimeout);
}

TEST_P(AndroidSourceTest, EveryRequestReportsItsTiming) {
  const std::string content = Pattern(200000);
  const std::string base = Serve(FileHandler(content));
  MakeProvider();
  auto recorder = std::make_shared<StreamRecorder>();
  runner_->PostTask([&] {
    ByteStreamRequest request;
    request.url = base + "/movie.mp4";
    auto stream = provider_->Open(std::move(request), recorder);
    ASSERT_TRUE(stream.ok()) << stream.status();
    streams_.push_back(*std::move(stream));
  });
  ASSERT_TRUE(RunUntil([&] { return recorder->ended; }));
  EXPECT_EQ(recorder->data, content);
  ASSERT_EQ(observer_->reports.size(), 1U);
  const umbra::source::HttpRequestReport& report = observer_->reports[0];
  EXPECT_EQ(report.body_bytes, content.size());
  EXPECT_EQ(report.protocol, GetParam() == HttpStackKind::kHttpEngine
                                 ? HttpProtocol::kUnknown
                                 : HttpProtocol::kHttp1_1);
  EXPECT_FALSE(report.coarse_timing);
}

TEST_P(AndroidSourceTest, PauseHoldsTheServerBackAndResumeContinues) {
  constexpr size_t kTotal = 64 * kMebibyte;
  std::atomic<size_t> written = 0;
  const std::string base =
      Serve([&written](ServerConnection& connection, const ServerRequest&) {
        const std::string piece(65536, 'x');
        if (!SendHead(
                connection, 200,
                {{.name = "Content-Length", .value = absl::StrCat(kTotal)}})) {
          return;
        }
        while (written < kTotal && connection.Write(piece)) {
          written += piece.size();
        }
      });
  HttpRequest request;
  request.url = base + "/large";
  const auto collector = Fetch(std::move(request));
  ASSERT_NE(handle_, nullptr);
  ASSERT_TRUE(handle_->Pause().ok());
  ASSERT_TRUE(collector->WaitFor([&] { return collector->head.has_value(); }));
  std::mutex mutex;
  std::condition_variable idle;
  std::unique_lock lock(mutex);
  size_t previous = 0;
  int stable = 0;
  for (int attempt = 0; attempt < 600 && stable < 10; ++attempt) {
    idle.wait_for(lock, std::chrono::milliseconds(100));
    stable = written == previous ? stable + 1 : 0;
    previous = written;
  }
  EXPECT_LT(written.load(), kTotal);
  EXPECT_LE(collector->BodySize(), 65536U);
  ASSERT_TRUE(handle_->Resume().ok());
  ASSERT_TRUE(collector->WaitTerminal());
  ASSERT_TRUE(collector->metrics.has_value());
  EXPECT_EQ(collector->metrics->body_bytes, kTotal);
}

TEST_P(AndroidSourceTest, CancelClosesTheConnection) {
  std::atomic<bool> closed = false;
  const std::string base =
      Serve([&closed](ServerConnection& connection, const ServerRequest&) {
        const std::string piece(4096, 'x');
        SendHead(connection, 200, {});
        while (connection.Write(piece)) {
        }
        closed = true;
      });
  HttpRequest request;
  request.url = base + "/endless";
  const auto collector = Fetch(std::move(request));
  ASSERT_TRUE(collector->WaitFor([&] { return !collector->body.empty(); }));
  handle_->Cancel();
  EXPECT_TRUE(RunUntil([&] { return closed.load(); }));
}

TEST_P(AndroidSourceTest, CleartextTheAppForbidsFailsWithAClearError) {
  Serve([](ServerConnection& connection, const ServerRequest&) {
    SendResponse(connection, 200, {}, "ok");
  });
  const std::string url =
      absl::StrCat("http://127.0.0.1:", servers_[0]->Port(), "/blocked");
  HttpRequest request;
  request.url = url;
  const absl::Status status =
      transport_->Start(std::move(request), std::make_shared<Collector>())
          .status();
  EXPECT_EQ(status.code(), absl::StatusCode::kPermissionDenied);
  EXPECT_NE(status.message().find("cleartext HTTP to 127.0.0.1"),
            std::string_view::npos)
      << status;
  MakeProvider();
  auto source = OpenSource(url);
  ASSERT_FALSE(source.ok());
  EXPECT_EQ(CodeOf(source.status()),
            umbra::base::ErrorCode::kNetworkRequestFailed);
  EXPECT_NE(source.status().message().find("cleartext"), std::string_view::npos)
      << source.status();
  EXPECT_TRUE(servers_[0]->Requests().empty());
}

INSTANTIATE_TEST_SUITE_P(
    Android, AndroidSourceTest, ::testing::ValuesIn(DeviceStacks()),
    [](const ::testing::TestParamInfo<HttpStackKind>& info) {
      return info.param == HttpStackKind::kHttpEngine ? "http_engine"
                                                      : "url_connection";
    });

}
}
