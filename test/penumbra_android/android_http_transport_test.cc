#include "penumbra/android/android_http_transport.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/time/time.h"
#include "fake_http_stack.h"
#include "gtest/gtest.h"
#include "penumbra/android/http_stack.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"

namespace penumbra::android::test {
namespace {

class Recorder final : public HttpTransportCallbacks {
 public:
  absl::Status OnResponse(HttpResponseHead head) override {
    heads.push_back(std::move(head));
    return Note("head");
  }
  absl::Status OnChunk(HttpChunk chunk) override {
    const auto view = chunk.data.span();
    body.append(view.begin(), view.end());
    arrivals.push_back(chunk.arrival_time);
    return Note("chunk");
  }
  absl::Status OnComplete(HttpMetrics metrics) override {
    completions.push_back(std::move(metrics));
    return Note("complete");
  }
  absl::Status OnError(absl::Status error) override {
    errors.push_back(std::move(error));
    return Note("error");
  }

  absl::Status Note(const std::string& event) {
    events.push_back(event);
    if (on_event) {
      on_event(event);
    }
    return verdict;
  }

  std::vector<std::string> events;
  std::vector<HttpResponseHead> heads;
  std::string body;
  std::vector<absl::Duration> arrivals;
  std::vector<HttpMetrics> completions;
  std::vector<absl::Status> errors;
  std::function<void(const std::string&)> on_event;
  absl::Status verdict;
};

SharedBytes Bytes(const std::string& text) {
  return SharedBytes::Adopt({text.begin(), text.end()});
}

StackResponse Response(int status, std::string redirect_url = "") {
  return {.status = status,
          .headers = {{.name = "Content-Type", .value = "video/mp4"}},
          .protocol = HttpProtocol::kHttp2,
          .redirect_url = std::move(redirect_url)};
}

HttpRequest Request(std::string url) {
  HttpRequest request;
  request.url = std::move(url);
  return request;
}

std::optional<std::string> Header(const StackRequest& request,
                                  const std::string& name) {
  for (const HttpHeader& header : request.headers) {
    if (absl::EqualsIgnoreCase(header.name, name)) {
      return header.value;
    }
  }
  return std::nullopt;
}

class AndroidHttpTransportTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto transport = AndroidHttpTransport::Create(stack_);
    ASSERT_TRUE(transport.ok()) << transport.status();
    transport_ = *std::move(transport);
  }

  std::unique_ptr<HttpRequestHandle> Start(HttpRequest request) {
    auto handle = transport_->Start(std::move(request), recorder_);
    EXPECT_TRUE(handle.ok()) << handle.status();
    return handle.ok() ? *std::move(handle) : nullptr;
  }

  std::shared_ptr<StackExchangeEvents> Events(size_t index) {
    return stack_->Exchange(index)->events;
  }

  std::shared_ptr<FakeHttpStack> stack_ = std::make_shared<FakeHttpStack>();
  std::shared_ptr<AndroidHttpTransport> transport_;
  std::shared_ptr<Recorder> recorder_ = std::make_shared<Recorder>();
};

TEST_F(AndroidHttpTransportTest, CreateRejectsAMissingStack) {
  EXPECT_EQ(AndroidHttpTransport::Create(nullptr).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_F(AndroidHttpTransportTest, StartRejectsInvalidRequests) {
  const std::vector<std::string> urls = {"",
                                         "movie.mp4",
                                         "file:///movie.mp4",
                                         "ftp://host/movie.mp4",
                                         "http://",
                                         "http:///movie.mp4",
                                         "http://host:70000/",
                                         "http://host:+80/",
                                         "http://host:8a/",
                                         "http://[::1/",
                                         "https://evil.test\\@host/",
                                         "http://[::1]x/",
                                         "http://ho st/",
                                         "http://host/a\r\nb"};
  for (const std::string& url : urls) {
    EXPECT_EQ(transport_->Start(Request(url), recorder_).status().code(),
              absl::StatusCode::kInvalidArgument)
        << url;
  }
  std::vector<HttpRequest> requests;
  for (const HttpHeader& header :
       {HttpHeader{.name = "", .value = "x"},
        HttpHeader{.name = "X:Y", .value = "x"},
        HttpHeader{.name = "X", .value = "a\r\nCookie: b"},
        HttpHeader{.name = "X", .value = std::string("a\0b", 3)}}) {
    HttpRequest request = Request("https://host/");
    request.headers = {header};
    requests.push_back(std::move(request));
  }
  HttpRequest body_on_get = Request("https://host/");
  body_on_get.body = Bytes("x");
  requests.push_back(std::move(body_on_get));
  HttpRequest empty_range = Request("https://host/");
  empty_range.range = ByteRange{.offset = 4, .length = 0};
  requests.push_back(std::move(empty_range));
  HttpRequest overflowing_range = Request("https://host/");
  overflowing_range.range =
      ByteRange{.offset = std::numeric_limits<uint64_t>::max(), .length = 2};
  requests.push_back(std::move(overflowing_range));
  for (HttpRequest& request : requests) {
    EXPECT_EQ(transport_->Start(std::move(request), recorder_).status().code(),
              absl::StatusCode::kInvalidArgument);
  }
  EXPECT_EQ(stack_->Opened(), 0U);
}

TEST_F(AndroidHttpTransportTest, ARangeAsksForUncompressedBytes) {
  HttpRequest request = Request("https://host/movie.mp4");
  request.range = ByteRange{.offset = 100, .length = 50};
  request.priority = RequestPriority::kHigh;
  request.connect_timeout = absl::Seconds(3);
  const auto handle = Start(std::move(request));
  const StackRequest& sent = stack_->Exchange(0)->request;
  EXPECT_EQ(Header(sent, "Range"), "bytes=100-149");
  EXPECT_EQ(Header(sent, "Accept-Encoding"), "identity");
  EXPECT_EQ(sent.priority, RequestPriority::kHigh);
  EXPECT_EQ(sent.connect_timeout, absl::Seconds(3));
}

TEST_F(AndroidHttpTransportTest, AnOpenRangeAndTheCallersEncodingAreKept) {
  HttpRequest request = Request("https://host/movie.mp4");
  request.range = ByteRange{.offset = 7, .length = std::nullopt};
  request.headers = {{.name = "accept-encoding", .value = "gzip"}};
  const auto handle = Start(std::move(request));
  const StackRequest& sent = stack_->Exchange(0)->request;
  EXPECT_EQ(Header(sent, "Range"), "bytes=7-");
  EXPECT_EQ(sent.headers.size(), 2U);
}

TEST_F(AndroidHttpTransportTest, AWholeResourceLeavesEncodingToTheStack) {
  const auto handle = Start(Request("https://host/master.m3u8"));
  EXPECT_TRUE(stack_->Exchange(0)->request.headers.empty());
}

TEST_F(AndroidHttpTransportTest, ForbiddenCleartextFailsWithAClearError) {
  stack_->ForbidCleartext("example.com");
  const absl::Status status =
      transport_->Start(Request("HTTP://user@Example.COM:8080/a"), recorder_)
          .status();
  EXPECT_EQ(status.code(), absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(status.message(),
            "cleartext HTTP to example.com is not permitted by the app's "
            "network security configuration");
  EXPECT_EQ(stack_->Opened(), 0U);
  EXPECT_TRUE(recorder_->events.empty());
}

TEST_F(AndroidHttpTransportTest, OnlyCleartextAsksTheSecurityConfiguration) {
  const auto secure = Start(Request("https://example.com/a"));
  const auto plain = Start(Request("http://[::1]:90/a"));
  EXPECT_EQ(stack_->CleartextQueries(), std::vector<std::string>{"::1"});
}

TEST_F(AndroidHttpTransportTest, DeliversTheHeadTheBodyAndOneCompletion) {
  const auto handle = Start(Request("https://host/movie.mp4"));
  const auto events = Events(0);
  events->OnResponse(Response(206));
  events->OnData(Bytes("abc"));
  events->OnData(SharedBytes());
  events->OnData(Bytes("de"));
  events->OnFinished();
  events->OnData(Bytes("late"));
  events->OnFailed(StackFailure::kOther, "late");

  EXPECT_EQ(recorder_->events,
            (std::vector<std::string>{"head", "chunk", "chunk", "complete"}));
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads[0].status, 206);
  EXPECT_EQ(recorder_->heads[0].protocol, HttpProtocol::kHttp2);
  EXPECT_EQ(recorder_->heads[0].final_url, "https://host/movie.mp4");
  ASSERT_EQ(recorder_->heads[0].headers.size(), 1U);
  EXPECT_EQ(recorder_->body, "abcde");
  ASSERT_EQ(recorder_->completions.size(), 1U);
  const HttpMetrics& metrics = recorder_->completions[0];
  EXPECT_EQ(metrics.status, 206);
  EXPECT_EQ(metrics.protocol, HttpProtocol::kHttp2);
  EXPECT_EQ(metrics.body_bytes, 5U);
  EXPECT_EQ(metrics.final_url, "https://host/movie.mp4");
  EXPECT_FALSE(metrics.coarse_timing);
  EXPECT_LE(metrics.request_start, metrics.response_start);
  EXPECT_LE(metrics.response_start, recorder_->arrivals.front());
  EXPECT_LE(recorder_->arrivals.back(), metrics.completion);
}

TEST_F(AndroidHttpTransportTest, FollowsARedirectAndIgnoresTheOldExchange) {
  const auto handle = Start(Request("https://host/a"));
  const auto first = Events(0);
  first->OnResponse(Response(302, "https://cdn.host/b"));
  ASSERT_EQ(stack_->Opened(), 2U);
  EXPECT_TRUE(stack_->Exchange(0)->cancelled);
  first->OnData(Bytes("redirect body"));
  first->OnFinished();
  first->OnFailed(StackFailure::kOther, "closed");
  EXPECT_TRUE(recorder_->events.empty());

  const auto second = Events(1);
  second->OnResponse(Response(200));
  second->OnFinished();
  ASSERT_EQ(recorder_->completions.size(), 1U);
  EXPECT_EQ(recorder_->heads.at(0).final_url, "https://cdn.host/b");
  EXPECT_EQ(recorder_->completions[0].final_url, "https://cdn.host/b");
  EXPECT_EQ(recorder_->completions[0].body_bytes, 0U);
}

TEST_F(AndroidHttpTransportTest, APostBecomesAGetAfter301302And303) {
  for (const int status : {301, 302, 303}) {
    HttpRequest request = Request("https://host/licence");
    request.method = HttpMethod::kPost;
    request.body = Bytes("challenge");
    request.headers = {{.name = "Content-Type", .value = "text/xml"},
                       {.name = "X-Kept", .value = "1"}};
    const size_t index = stack_->Opened();
    const auto handle = Start(std::move(request));
    Events(index)->OnResponse(Response(status, "https://host/next"));
    const StackRequest& sent = stack_->Exchange(index + 1)->request;
    EXPECT_EQ(sent.method, HttpMethod::kGet) << status;
    EXPECT_TRUE(sent.body.empty()) << status;
    EXPECT_EQ(sent.headers.size(), 1U) << status;
  }
}

TEST_F(AndroidHttpTransportTest, A307KeepsTheMethodAndBody) {
  for (const int status : {307, 308}) {
    HttpRequest request = Request("https://host/licence");
    request.method = HttpMethod::kPost;
    request.body = Bytes("challenge");
    const size_t index = stack_->Opened();
    const auto handle = Start(std::move(request));
    Events(index)->OnResponse(Response(status, "https://host/next"));
    const StackRequest& sent = stack_->Exchange(index + 1)->request;
    EXPECT_EQ(sent.method, HttpMethod::kPost) << status;
    EXPECT_EQ(sent.body.size(), 9U) << status;
  }
}

TEST_F(AndroidHttpTransportTest, AHeadStaysAHeadAfter303) {
  HttpRequest request = Request("https://host/a");
  request.method = HttpMethod::kHead;
  const auto handle = Start(std::move(request));
  Events(0)->OnResponse(Response(303, "https://host/b"));
  EXPECT_EQ(stack_->Exchange(1)->request.method, HttpMethod::kHead);
}

TEST_F(AndroidHttpTransportTest, CredentialsStayOnTheirOrigin) {
  HttpRequest request = Request("https://host/a");
  request.headers = {{.name = "Authorization", .value = "Bearer t"},
                     {.name = "cookie", .value = "s=1"},
                     {.name = "Proxy-Authorization", .value = "Basic x"},
                     {.name = "Host", .value = "host"},
                     {.name = "X-Kept", .value = "1"}};
  const auto handle = Start(std::move(request));
  Events(0)->OnResponse(Response(302, "https://HOST:443/b"));
  EXPECT_EQ(stack_->Exchange(1)->request.headers.size(), 5U);
  Events(1)->OnResponse(Response(302, "https://host:444/c"));
  const StackRequest& sent = stack_->Exchange(2)->request;
  ASSERT_EQ(sent.headers.size(), 1U);
  EXPECT_EQ(sent.headers[0].name, "X-Kept");
}

TEST_F(AndroidHttpTransportTest, ARedirectWithABackslashedHostIsRefused) {
  HttpRequest request = Request("https://host/a");
  request.headers = {{.name = "Authorization", .value = "Bearer t"}};
  const auto handle = Start(std::move(request));
  Events(0)->OnResponse(Response(302, "https://evil.test\\@host/b"));
  EXPECT_EQ(stack_->Opened(), 1U);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(AndroidHttpTransportTest, RedirectsStopAtTheLimit) {
  HttpRequest request = Request("https://host/0");
  request.redirects.max_redirects = 1;
  const auto handle = Start(std::move(request));
  Events(0)->OnResponse(Response(302, "https://host/1"));
  Events(1)->OnResponse(Response(302, "https://host/2"));
  EXPECT_EQ(stack_->Opened(), 2U);
  EXPECT_TRUE(stack_->Exchange(1)->cancelled);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(recorder_->events, std::vector<std::string>{"error"});
}

TEST_F(AndroidHttpTransportTest, AnHttpsToHttpRedirectIsRefusedByDefault) {
  const auto handle = Start(Request("https://host/a"));
  Events(0)->OnResponse(Response(301, "http://host/a"));
  EXPECT_EQ(stack_->Opened(), 1U);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(recorder_->errors[0].message(), "HTTPS to HTTP redirect refused");
}

TEST_F(AndroidHttpTransportTest, AnAllowedDowngradeStillObeysCleartextPolicy) {
  stack_->ForbidCleartext("blocked.test");
  HttpRequest request = Request("https://host/a");
  request.redirects.allow_https_downgrade = true;
  const auto handle = Start(std::move(request));
  Events(0)->OnResponse(Response(302, "http://open.test/b"));
  ASSERT_EQ(stack_->Opened(), 2U);
  Events(1)->OnResponse(Response(302, "http://blocked.test/c"));
  EXPECT_EQ(stack_->Opened(), 2U);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kPermissionDenied);
}

TEST_F(AndroidHttpTransportTest, ARedirectToAnotherSchemeIsRefused) {
  const auto handle = Start(Request("https://host/a"));
  Events(0)->OnResponse(Response(302, "file:///etc/hosts"));
  EXPECT_EQ(stack_->Opened(), 1U);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(AndroidHttpTransportTest, A3xxWithoutALocationIsAResponse) {
  const auto handle = Start(Request("https://host/a"));
  Events(0)->OnResponse(Response(304));
  Events(0)->OnFinished();
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads[0].status, 304);
  EXPECT_EQ(stack_->Opened(), 1U);
}

TEST_F(AndroidHttpTransportTest, StackFailuresKeepTheirCause) {
  struct Case {
    StackFailure failure;
    absl::StatusCode code;
    std::string message;
  };
  for (const Case& entry :
       {Case{.failure = StackFailure::kTimeout,
             .code = absl::StatusCode::kDeadlineExceeded,
             .message = "Android HTTP request timed out: why"},
        Case{.failure = StackFailure::kTls,
             .code = absl::StatusCode::kUnauthenticated,
             .message = "TLS: why"},
        Case{.failure = StackFailure::kOther,
             .code = absl::StatusCode::kUnavailable,
             .message = "Android HTTP request failed: why"}}) {
    const size_t index = stack_->Opened();
    const auto handle = Start(Request("https://host/a"));
    Events(index)->OnFailed(entry.failure, "why");
    EXPECT_EQ(recorder_->errors.back().code(), entry.code);
    EXPECT_EQ(recorder_->errors.back().message(), entry.message);
  }
}

TEST_F(AndroidHttpTransportTest, AStackThatSkipsTheResponseIsAnError) {
  const auto first = Start(Request("https://host/a"));
  Events(0)->OnData(Bytes("x"));
  const auto second = Start(Request("https://host/b"));
  Events(1)->OnFinished();
  EXPECT_EQ(recorder_->events, (std::vector<std::string>{"error", "error"}));
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kInternal);
  EXPECT_EQ(recorder_->errors[1].code(), absl::StatusCode::kUnavailable);
}

TEST_F(AndroidHttpTransportTest, AStackThatCannotOpenFailsTheStart) {
  stack_->FailNextOpen(absl::UnavailableError("no stack"));
  EXPECT_EQ(
      transport_->Start(Request("https://host/a"), recorder_).status().code(),
      absl::StatusCode::kUnavailable);
  EXPECT_TRUE(recorder_->events.empty());
}

TEST_F(AndroidHttpTransportTest, AStackThatCannotOpenARedirectReportsIt) {
  const auto handle = Start(Request("https://host/a"));
  const auto events = Events(0);
  stack_->FailNextOpen(absl::UnavailableError("no stack"));
  events->OnResponse(Response(302, "https://host/b"));
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_EQ(recorder_->errors[0].code(), absl::StatusCode::kUnavailable);
}

TEST_F(AndroidHttpTransportTest, PauseAndResumeFollowTheRequestAcrossHops) {
  const auto handle = Start(Request("https://host/a"));
  ASSERT_TRUE(handle->Pause().ok());
  EXPECT_TRUE(stack_->Exchange(0)->paused);
  Events(0)->OnResponse(Response(302, "https://host/b"));
  EXPECT_TRUE(stack_->Exchange(1)->request.paused);
  EXPECT_EQ(stack_->Exchange(1)->pauses, 0);
  ASSERT_TRUE(handle->Resume().ok());
  EXPECT_EQ(stack_->Exchange(1)->resumes, 1);
  EXPECT_EQ(stack_->Exchange(0)->resumes, 0);
}

TEST_F(AndroidHttpTransportTest, ARefusedCallbackCancelsTheRequest) {
  const auto handle = Start(Request("https://host/a"));
  const auto events = Events(0);
  recorder_->verdict = absl::CancelledError("enough");
  events->OnResponse(Response(200));
  EXPECT_TRUE(stack_->Exchange(0)->cancelled);
  events->OnData(Bytes("x"));
  events->OnFinished();
  EXPECT_EQ(recorder_->events, std::vector<std::string>{"head"});
  EXPECT_EQ(handle->Pause().code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(AndroidHttpTransportTest, AFinishedRequestReleasesItsExchange) {
  auto handle = Start(Request("https://host/a"));
  Events(0)->OnResponse(Response(200));
  Events(0)->OnFinished();
  EXPECT_EQ(stack_->Exchange(0)->events, nullptr);
  handle.reset();
  EXPECT_FALSE(stack_->Exchange(0)->cancelled);
  EXPECT_EQ(recorder_.use_count(), 1);
}

TEST_F(AndroidHttpTransportTest, StopWaitsForTheCallbackInFlight) {
  const auto handle = Start(Request("https://host/a"));
  const auto other = Start(Request("https://host/b"));
  const auto events = Events(0);
  const auto other_events = Events(1);
  absl::Status during;
  recorder_->on_event = [&](const std::string&) {
    during = transport_->Stop();
  };
  events->OnResponse(Response(200));
  EXPECT_EQ(during.code(), absl::StatusCode::kUnavailable);
  EXPECT_TRUE(transport_->Stop().ok());
  EXPECT_TRUE(stack_->Exchange(0)->cancelled);
  EXPECT_TRUE(stack_->Exchange(1)->cancelled);
  events->OnData(Bytes("x"));
  other_events->OnResponse(Response(200));
  EXPECT_EQ(recorder_->events, std::vector<std::string>{"head"});
  EXPECT_EQ(
      transport_->Start(Request("https://host/c"), recorder_).status().code(),
      absl::StatusCode::kFailedPrecondition);
}

TEST_F(AndroidHttpTransportTest, DestroyingTheTransportCancelsItsRequests) {
  const auto handle = Start(Request("https://host/a"));
  const auto events = Events(0);
  transport_.reset();
  EXPECT_TRUE(stack_->Exchange(0)->cancelled);
  events->OnResponse(Response(200));
  EXPECT_TRUE(recorder_->events.empty());
}

TEST(AndroidHttpProtocolTest, MapsTheNamesBothStacksReport) {
  EXPECT_EQ(ProtocolFromName("HTTP/1.0"), HttpProtocol::kHttp1_0);
  EXPECT_EQ(ProtocolFromName("http/1.1"), HttpProtocol::kHttp1_1);
  EXPECT_EQ(ProtocolFromName("h2"), HttpProtocol::kHttp2);
  EXPECT_EQ(ProtocolFromName("h3-29"), HttpProtocol::kHttp3);
  EXPECT_EQ(ProtocolFromName("quic/1+spdy/3"), HttpProtocol::kHttp3);
  EXPECT_EQ(ProtocolFromName("http/2+quic/43"), HttpProtocol::kHttp3);
  EXPECT_EQ(ProtocolFromName("unknown"), HttpProtocol::kUnknown);
  EXPECT_EQ(ProtocolFromName(""), HttpProtocol::kUnknown);
}

}
}
