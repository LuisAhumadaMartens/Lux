#include "umbra/source/local_file_transport.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_http_transport.h"
#include "fake_stream_provider.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"

namespace umbra::source {
namespace {

constexpr std::string_view kUrl = "file:///show/segment.m4s";

class Recorder final : public penumbra::HttpTransportCallbacks {
 public:
  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    heads.push_back(std::move(head));
    return response_status;
  }
  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    body.append(chunk.data.span().begin(), chunk.data.span().end());
    arrivals.push_back(chunk.arrival_time);
    return absl::OkStatus();
  }
  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    completions.push_back(std::move(metrics));
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status error) override {
    errors.push_back(std::move(error));
    return absl::OkStatus();
  }

  [[nodiscard]] std::string Header(const std::string& name) const {
    for (const penumbra::HttpHeader& header : heads.front().headers) {
      if (header.name == name) {
        return header.value;
      }
    }
    return {};
  }

  absl::Status response_status;
  std::vector<penumbra::HttpResponseHead> heads;
  std::string body;
  std::vector<absl::Duration> arrivals;
  std::vector<penumbra::HttpMetrics> completions;
  std::vector<absl::Status> errors;
};

class LocalFileTransportTest : public ::testing::Test {
 protected:
  LocalFileTransportTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        files_(std::make_shared<test::FakeStreamProvider>(
            std::vector<uint8_t>{}, true, true, 4)),
        network_(std::make_shared<test::FakeHttpTransport>()),
        recorder_(std::make_shared<Recorder>()),
        transport_(files_, network_, runner_) {}

  void Run() { environment_.RunUntilIdle(); }

  std::shared_ptr<test::FakeStreamState> Start(
      std::optional<penumbra::ByteRange> range = std::nullopt) {
    penumbra::HttpRequest request;
    request.url = std::string(kUrl);
    request.range = range;
    auto started = transport_.Start(std::move(request), recorder_);
    EXPECT_TRUE(started.ok()) << started.status();
    handle_ = *std::move(started);
    return files_->Streams().back();
  }

  static absl::Status Open(test::FakeStreamState& state, uint64_t size) {
    penumbra::ByteStreamInfo info;
    info.seekable = true;
    info.size = size;
    info.final_url = std::string(kUrl);
    return state.callbacks->OnOpen(std::move(info));
  }

  static void Send(test::FakeStreamState& state, const std::string& text) {
    const std::vector<uint8_t> bytes(text.begin(), text.end());
    penumbra::ByteStreamChunk chunk;
    chunk.data = penumbra::SharedBytes::Copy(bytes);
    chunk.arrival_time = absl::Seconds(7);
    EXPECT_TRUE(state.callbacks->OnData(std::move(chunk)).ok());
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<test::FakeStreamProvider> files_;
  std::shared_ptr<test::FakeHttpTransport> network_;
  std::shared_ptr<Recorder> recorder_;
  LocalFileTransport transport_;
  std::unique_ptr<penumbra::HttpRequestHandle> handle_;
};

TEST_F(LocalFileTransportTest, ServesAWholeFileAsAnHttpResponse) {
  const auto state = Start();
  EXPECT_EQ(state->request.url, kUrl);
  EXPECT_EQ(state->request.offset, 0U);
  EXPECT_FALSE(state->request.length.has_value());

  ASSERT_TRUE(Open(*state, 6).ok());
  Send(*state, "abcd");
  Send(*state, "ef");
  ASSERT_TRUE(state->callbacks->OnEnd().ok());

  Run();
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads.front().status, 200);
  EXPECT_EQ(recorder_->heads.front().final_url, kUrl);
  EXPECT_EQ(recorder_->Header("Content-Length"), "6");
  EXPECT_EQ(recorder_->body, "abcdef");
  EXPECT_EQ(recorder_->arrivals.front(), absl::Seconds(7));
  ASSERT_EQ(recorder_->completions.size(), 1U);
  EXPECT_EQ(recorder_->completions.front().status, 200);
  EXPECT_EQ(recorder_->completions.front().body_bytes, 6U);
  EXPECT_FALSE(recorder_->completions.front().cache_hit);
  EXPECT_TRUE(network_->Requests().empty());
}

TEST_F(LocalFileTransportTest, ServesAByteRangeAsPartialContent) {
  const auto state = Start(penumbra::ByteRange{.offset = 2, .length = 3});
  EXPECT_EQ(state->request.offset, 2U);
  EXPECT_EQ(state->request.length, 3U);

  ASSERT_TRUE(Open(*state, 10).ok());

  Run();
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads.front().status, 206);
  EXPECT_EQ(recorder_->Header("Content-Range"), "bytes 2-4/10");
  EXPECT_EQ(recorder_->Header("Content-Length"), "3");
}

TEST_F(LocalFileTransportTest, CutsARangeAtTheEndOfTheFile) {
  const auto state = Start(penumbra::ByteRange{.offset = 8, .length = 100});

  ASSERT_TRUE(Open(*state, 10).ok());

  Run();
  EXPECT_EQ(recorder_->Header("Content-Range"), "bytes 8-9/10");
}

TEST_F(LocalFileTransportTest, RefusesARangeThatStartsPastTheEnd) {
  const auto state =
      Start(penumbra::ByteRange{.offset = 10, .length = std::nullopt});

  EXPECT_TRUE(absl::IsCancelled(Open(*state, 10)));

  Run();
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads.front().status, 416);
  ASSERT_EQ(recorder_->completions.size(), 1U);
  EXPECT_EQ(recorder_->completions.front().status, 416);
}

TEST_F(LocalFileTransportTest, AnswersAMissingFileAsNotFound) {
  for (const absl::Status& error :
       {absl::NotFoundError("missing"),
        absl::FailedPreconditionError("a directory")}) {
    recorder_ = std::make_shared<Recorder>();
    const auto state = Start();

    static_cast<void>(state->callbacks->OnError(error));

    Run();
    ASSERT_EQ(recorder_->heads.size(), 1U);
    EXPECT_EQ(recorder_->heads.front().status, 404);
    EXPECT_EQ(recorder_->completions.size(), 1U);
    EXPECT_TRUE(recorder_->errors.empty());
  }
}

TEST_F(LocalFileTransportTest, AnswersAnUnreadableFileAsForbidden) {
  const auto state = Start();

  static_cast<void>(
      state->callbacks->OnError(absl::PermissionDeniedError("denied")));

  Run();
  ASSERT_EQ(recorder_->heads.size(), 1U);
  EXPECT_EQ(recorder_->heads.front().status, 403);
}

TEST_F(LocalFileTransportTest, DoesNotCompleteAResponseThatWasRejected) {
  recorder_->response_status = absl::CancelledError("done");
  const auto state = Start();

  static_cast<void>(state->callbacks->OnError(absl::NotFoundError("missing")));

  Run();
  EXPECT_TRUE(recorder_->completions.empty());
}

TEST_F(LocalFileTransportTest, DropsQueuedCallbacksAfterACancel) {
  const auto state = Start();
  ASSERT_TRUE(Open(*state, 4).ok());
  Send(*state, "abcd");

  handle_->Cancel();
  Run();

  EXPECT_TRUE(recorder_->heads.empty());
  EXPECT_TRUE(recorder_->body.empty());
}

TEST_F(LocalFileTransportTest, DropsQueuedCallbacksOnceTheRequestIsDestroyed) {
  const auto state = Start();
  ASSERT_TRUE(Open(*state, 4).ok());

  handle_.reset();
  Run();

  EXPECT_TRUE(recorder_->heads.empty());
}

TEST_F(LocalFileTransportTest, ForwardsAReadFailureAfterTheResponse) {
  const auto state = Start();
  ASSERT_TRUE(Open(*state, 6).ok());

  static_cast<void>(state->callbacks->OnError(absl::NotFoundError("removed")));

  Run();
  EXPECT_EQ(recorder_->heads.size(), 1U);
  ASSERT_EQ(recorder_->errors.size(), 1U);
  EXPECT_TRUE(absl::IsNotFound(recorder_->errors.front()));
  EXPECT_TRUE(recorder_->completions.empty());
}

TEST_F(LocalFileTransportTest, ControlsTheFileStream) {
  const auto state = Start();

  EXPECT_TRUE(handle_->Pause().ok());
  EXPECT_TRUE(handle_->Resume().ok());
  handle_->Cancel();

  EXPECT_EQ(state->pauses, 1);
  EXPECT_EQ(state->resumes, 1);
  EXPECT_TRUE(state->cancelled);
}

TEST_F(LocalFileTransportTest, ReportsAFileThatCannotBeOpened) {
  files_->RejectOpens(absl::InvalidArgumentError("bad path"));
  penumbra::HttpRequest request;
  request.url = std::string(kUrl);

  const auto started = transport_.Start(std::move(request), recorder_);

  EXPECT_TRUE(absl::IsInvalidArgument(started.status()));
}

TEST_F(LocalFileTransportTest, SendsEverythingElseToTheNetwork) {
  penumbra::HttpRequest remote;
  remote.url = "https://example.test/segment.m4s";
  ASSERT_TRUE(transport_.Start(std::move(remote), recorder_).ok());
  penumbra::HttpRequest post;
  post.url = std::string(kUrl);
  post.method = penumbra::HttpMethod::kPost;
  ASSERT_TRUE(transport_.Start(std::move(post), recorder_).ok());

  EXPECT_EQ(network_->Requests().size(), 2U);
  EXPECT_TRUE(files_->Streams().empty());
}

}
}
