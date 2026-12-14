#include "umbra/source/idle_read_guard.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_http_transport.h"
#include "fake_stream_provider.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::source {

namespace {

using test::FakeHttpTransport;
using test::FakeStreamProvider;

constexpr IdleReadTimeouts kTimeouts{.connect = absl::Seconds(2),
                                     .read = absl::Seconds(5)};

class TransportRecorder final : public penumbra::HttpTransportCallbacks {
 public:
  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    statuses.push_back(head.status);
    return absl::OkStatus();
  }
  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    bytes += chunk.data.size();
    return absl::OkStatus();
  }
  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    static_cast<void>(metrics);
    ++completions;
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status error) override {
    errors.push_back(std::move(error));
    return absl::OkStatus();
  }

  std::vector<int> statuses;
  size_t bytes = 0;
  int completions = 0;
  std::vector<absl::Status> errors;
};

class StreamRecorder final : public penumbra::ByteStreamCallbacks {
 public:
  absl::Status OnOpen(penumbra::ByteStreamInfo info) override {
    static_cast<void>(info);
    ++opens;
    return absl::OkStatus();
  }
  absl::Status OnData(penumbra::ByteStreamChunk chunk) override {
    bytes += chunk.data.size();
    return absl::OkStatus();
  }
  absl::Status OnEnd() override {
    ++ends;
    return absl::OkStatus();
  }
  absl::Status OnError(absl::Status error) override {
    errors.push_back(std::move(error));
    return absl::OkStatus();
  }

  int opens = 0;
  size_t bytes = 0;
  int ends = 0;
  std::vector<absl::Status> errors;
};

class IdleReadGuardTest : public ::testing::Test {
 protected:
  IdleReadGuardTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        transport_(std::make_shared<FakeHttpTransport>()),
        provider_(std::make_shared<FakeStreamProvider>(
            std::vector<uint8_t>(64, 7), true, true, 16)) {
    provider_->SetSchemes({"http", "https"});
    auto guard =
        IdleReadGuard::Create(runner_, kTimeouts, &environment_.clock());
    EXPECT_TRUE(guard.ok());
    guard_ = *std::move(guard);
    guarded_transport_ = guard_->Wrap(transport_);
    guarded_provider_ = guard_->Wrap(
        std::static_pointer_cast<penumbra::ByteStreamProvider>(provider_));
  }

  void TearDown() override {
    Run([&] {
      handles_.clear();
      streams_.clear();
    });
  }

  void Run(absl::AnyInvocable<void() &&> task) {
    ASSERT_TRUE(runner_->PostTask(std::move(task)));
    environment_.RunUntilIdle();
  }

  void Advance(absl::Duration duration) {
    environment_.FastForwardBy(duration);
  }

  std::shared_ptr<TransportRecorder> StartRequest(
      absl::Duration connect_timeout = absl::ZeroDuration()) {
    auto recorder = std::make_shared<TransportRecorder>();
    Run([&] {
      penumbra::HttpRequest request;
      request.url = "https://media.example/segment.ts";
      request.connect_timeout = connect_timeout;
      auto handle = guarded_transport_->Start(std::move(request), recorder);
      ASSERT_TRUE(handle.ok());
      handles_.push_back(*std::move(handle));
    });
    return recorder;
  }

  std::shared_ptr<StreamRecorder> OpenStream(
      const std::string& url = "https://media.example/movie.mp4",
      absl::Duration connect_timeout = absl::ZeroDuration()) {
    auto recorder = std::make_shared<StreamRecorder>();
    Run([&] {
      penumbra::ByteStreamRequest request;
      request.url = url;
      request.connect_timeout = connect_timeout;
      auto stream = guarded_provider_->Open(std::move(request), recorder);
      ASSERT_TRUE(stream.ok());
      streams_.push_back(*std::move(stream));
    });
    return recorder;
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<FakeHttpTransport> transport_;
  std::shared_ptr<FakeStreamProvider> provider_;
  std::shared_ptr<IdleReadGuard> guard_;
  std::shared_ptr<penumbra::HttpTransport> guarded_transport_;
  std::shared_ptr<penumbra::ByteStreamProvider> guarded_provider_;
  std::vector<std::unique_ptr<penumbra::HttpRequestHandle>> handles_;
  std::vector<std::unique_ptr<penumbra::ByteStream>> streams_;
};

TEST_F(IdleReadGuardTest, CreateRejectsAMissingRunnerAndNonPositiveTimeouts) {
  EXPECT_EQ(IdleReadGuard::Create(nullptr).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(IdleReadGuard::Create(runner_, {.connect = absl::ZeroDuration(),
                                            .read = absl::Seconds(1)})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(guard_
                ->SetTimeouts(
                    {.connect = absl::Seconds(1), .read = absl::ZeroDuration()})
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(guard_->Timeouts().read, kTimeouts.read);
}

TEST_F(IdleReadGuardTest, TimeoutsComeFromTheSettingsSnapshot) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  const IdleReadTimeouts defaults =
      IdleReadTimeoutsFromSettings(store.TakeSnapshot());
  EXPECT_EQ(defaults.connect, IdleReadTimeouts().connect);
  EXPECT_EQ(defaults.read, IdleReadTimeouts().read);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kNetworkHttpReadTimeoutMs,
                       absl::Milliseconds(1500))
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kNetworkHttpConnectTimeoutMs,
                       absl::Milliseconds(3000))
                  .ok());
  const IdleReadTimeouts timeouts =
      IdleReadTimeoutsFromSettings(store.TakeSnapshot());
  EXPECT_EQ(timeouts.read, absl::Milliseconds(1500));
  EXPECT_EQ(timeouts.connect, absl::Milliseconds(3000));
}

TEST_F(IdleReadGuardTest, ARequestWithoutAHeadFailsAfterConnectPlusRead) {
  const auto recorder = StartRequest();
  Advance(absl::Milliseconds(6900));
  EXPECT_TRUE(recorder->errors.empty());
  EXPECT_FALSE(transport_->Requests()[0]->cancelled);
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].code(), absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(recorder->errors[0].message(), "no data arrived for 7000 ms");
  EXPECT_TRUE(transport_->Requests()[0]->cancelled);
}

TEST_F(IdleReadGuardTest, TheRequestConnectTimeoutSetsTheFirstAllowance) {
  const auto recorder = StartRequest(absl::Seconds(10));
  Advance(absl::Milliseconds(14900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].message(), "no data arrived for 15000 ms");
}

TEST_F(IdleReadGuardTest, AResponseThatStallsAfterItsHeadFailsAfterRead) {
  const auto recorder = StartRequest();
  Advance(absl::Seconds(1));
  transport_->Respond(0, 200, {{.name = "Content-Length", .value = "64"}});
  Advance(absl::Milliseconds(4900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].code(), absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(recorder->errors[0].message(), "no data arrived for 5000 ms");
  EXPECT_EQ(recorder->statuses, std::vector<int>{200});
  EXPECT_TRUE(transport_->Requests()[0]->cancelled);
}

TEST_F(IdleReadGuardTest, EveryChunkRestartsTheAllowance) {
  const auto recorder = StartRequest();
  transport_->Respond(0, 200, {});
  for (int index = 0; index < 6; ++index) {
    Advance(absl::Seconds(4));
    transport_->Chunk(0, std::vector<uint8_t>(8, 1));
  }
  EXPECT_TRUE(recorder->errors.empty());
  EXPECT_EQ(recorder->bytes, 48U);
  transport_->Complete(0, 200, 48);
  Advance(absl::Hours(1));
  EXPECT_TRUE(recorder->errors.empty());
  EXPECT_EQ(recorder->completions, 1);
  EXPECT_FALSE(transport_->Requests()[0]->cancelled);
}

TEST_F(IdleReadGuardTest, APausedRequestDoesNotExpireUntilItResumes) {
  const auto recorder = StartRequest();
  transport_->Respond(0, 200, {});
  Advance(absl::Seconds(3));
  Run([&] { EXPECT_TRUE(handles_[0]->Pause().ok()); });
  Advance(absl::Hours(1));
  EXPECT_TRUE(recorder->errors.empty());
  Run([&] { EXPECT_TRUE(handles_[0]->Resume().ok()); });
  Advance(absl::Milliseconds(4900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(transport_->Requests()[0]->pauses, 1);
  EXPECT_EQ(transport_->Requests()[0]->resumes, 1);
}

TEST_F(IdleReadGuardTest, AResumeWhileTheTimerIsPendingRestartsTheAllowance) {
  const auto recorder = StartRequest();
  transport_->Respond(0, 200, {});
  Advance(absl::Seconds(1));
  Run([&] { EXPECT_TRUE(handles_[0]->Pause().ok()); });
  Advance(absl::Seconds(2));
  Run([&] { EXPECT_TRUE(handles_[0]->Resume().ok()); });
  Advance(absl::Milliseconds(4900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  EXPECT_EQ(recorder->errors.size(), 1U);
}

TEST_F(IdleReadGuardTest, ACancelledOrDestroyedRequestNeverExpires) {
  const auto cancelled = StartRequest();
  const auto destroyed = StartRequest();
  Run([&] {
    handles_[0]->Cancel();
    handles_[1].reset();
  });
  Advance(absl::Hours(1));
  EXPECT_TRUE(cancelled->errors.empty());
  EXPECT_TRUE(destroyed->errors.empty());
  EXPECT_TRUE(transport_->Requests()[0]->cancelled);
  EXPECT_TRUE(transport_->Requests()[1]->cancelled);
}

TEST_F(IdleReadGuardTest, ATransportFailureIsReportedOnceAndStopsTheTimer) {
  const auto recorder = StartRequest();
  transport_->Fail(0, absl::UnavailableError("reset"));
  Advance(absl::Hours(1));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].code(), absl::StatusCode::kUnavailable);
}

TEST_F(IdleReadGuardTest, CallbacksThatArriveAfterTheExpiryAreDropped) {
  const auto recorder = StartRequest();
  transport_->Respond(0, 200, {});
  Advance(absl::Seconds(6));
  ASSERT_EQ(recorder->errors.size(), 1U);
  transport_->Chunk(0, std::vector<uint8_t>(8, 1));
  transport_->Complete(0, 200, 8);
  transport_->Fail(0, absl::CancelledError("cancelled"));
  EXPECT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->bytes, 0U);
  EXPECT_EQ(recorder->completions, 0);
}

TEST_F(IdleReadGuardTest, NewTimeoutsApplyToRequestsStartedAfterwards) {
  const auto before = StartRequest();
  ASSERT_TRUE(
      guard_
          ->SetTimeouts({.connect = absl::Seconds(2), .read = absl::Seconds(1)})
          .ok());
  const auto after = StartRequest();
  transport_->Respond(0, 200, {});
  transport_->Respond(1, 200, {});
  Advance(absl::Milliseconds(1100));
  EXPECT_TRUE(before->errors.empty());
  ASSERT_EQ(after->errors.size(), 1U);
  EXPECT_EQ(after->errors[0].message(), "no data arrived for 1000 ms");
  Advance(absl::Seconds(4));
  EXPECT_EQ(before->errors.size(), 1U);
}

TEST_F(IdleReadGuardTest, AFailedStartReturnsTheTransportStatus) {
  transport_->FailNextStart(absl::InvalidArgumentError("bad url"));
  auto recorder = std::make_shared<TransportRecorder>();
  Run([&] {
    auto handle = guarded_transport_->Start({}, recorder);
    EXPECT_EQ(handle.status().code(), absl::StatusCode::kInvalidArgument);
  });
  Advance(absl::Hours(1));
  EXPECT_TRUE(recorder->errors.empty());
}

TEST_F(IdleReadGuardTest, AByteStreamThatNeverOpensFailsAfterConnectPlusRead) {
  const auto recorder = OpenStream();
  Advance(absl::Milliseconds(6900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].code(), absl::StatusCode::kDeadlineExceeded);
  EXPECT_TRUE(provider_->Streams()[0]->cancelled);
}

TEST_F(IdleReadGuardTest, AGuardedByteStreamCarriesTheLoadConnectTimeout) {
  static_cast<void>(OpenStream());
  ASSERT_EQ(provider_->Streams().size(), 1U);
  EXPECT_EQ(provider_->Streams()[0]->request.connect_timeout,
            absl::Milliseconds(2000));
}

TEST_F(IdleReadGuardTest, AByteStreamConnectTimeoutOfTheRequestIsKept) {
  const auto recorder =
      OpenStream("https://media.example/movie.mp4", absl::Seconds(10));
  ASSERT_EQ(provider_->Streams().size(), 1U);
  EXPECT_EQ(provider_->Streams()[0]->request.connect_timeout,
            absl::Seconds(10));
  Advance(absl::Milliseconds(14900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  EXPECT_EQ(recorder->errors.size(), 1U);
}

TEST_F(IdleReadGuardTest, AGuardedRequestCarriesTheLoadConnectTimeout) {
  static_cast<void>(StartRequest());
  ASSERT_EQ(transport_->Requests().size(), 1U);
  EXPECT_EQ(transport_->Requests()[0]->request.connect_timeout,
            absl::Milliseconds(2000));
}

TEST_F(IdleReadGuardTest, AByteStreamThatStallsAfterOpeningFailsAfterRead) {
  const auto recorder = OpenStream();
  ASSERT_TRUE(provider_->Step(0));
  ASSERT_TRUE(provider_->Step(0));
  Advance(absl::Milliseconds(4900));
  EXPECT_TRUE(recorder->errors.empty());
  Advance(absl::Milliseconds(200));
  ASSERT_EQ(recorder->errors.size(), 1U);
  EXPECT_EQ(recorder->errors[0].message(), "no data arrived for 5000 ms");
  EXPECT_EQ(recorder->opens, 1);
  EXPECT_EQ(recorder->bytes, 16U);
  EXPECT_TRUE(provider_->Streams()[0]->cancelled);
  EXPECT_FALSE(provider_->Step(0));
}

TEST_F(IdleReadGuardTest, AByteStreamThatEndsOrPausesIsLeftAlone) {
  const auto ended = OpenStream();
  const auto paused = OpenStream();
  while (provider_->Step(0)) {
  }
  ASSERT_TRUE(provider_->Step(1));
  Run([&] { EXPECT_TRUE(streams_[1]->Pause().ok()); });
  Advance(absl::Hours(1));
  EXPECT_EQ(ended->ends, 1);
  EXPECT_EQ(ended->bytes, 64U);
  EXPECT_TRUE(ended->errors.empty());
  EXPECT_TRUE(paused->errors.empty());
  Run([&] { EXPECT_TRUE(streams_[1]->Resume().ok()); });
  Advance(absl::Milliseconds(5100));
  EXPECT_EQ(paused->errors.size(), 1U);
}

TEST_F(IdleReadGuardTest, OnlyHttpStreamsAndHttpProvidersAreGuarded) {
  provider_->SetSchemes({"http", "ws"});
  const auto other = OpenStream("ws://media.example/live");
  Advance(absl::Hours(1));
  EXPECT_TRUE(other->errors.empty());
  EXPECT_FALSE(provider_->Streams()[0]->cancelled);

  const auto files = std::make_shared<FakeStreamProvider>(
      std::vector<uint8_t>(8, 1), true, true, 8);
  const std::shared_ptr<penumbra::ByteStreamProvider> unguarded = files;
  EXPECT_EQ(guard_->Wrap(unguarded), unguarded);
  EXPECT_EQ(guard_->Wrap(std::shared_ptr<penumbra::ByteStreamProvider>()),
            nullptr);
  EXPECT_EQ(guard_->Wrap(std::shared_ptr<penumbra::HttpTransport>()), nullptr);
}

TEST_F(IdleReadGuardTest, AGuardedProviderForwardsSchemesAndSiblingListing) {
  provider_->SetSiblingFileUrls({"https://media.example/movie.srt"});
  EXPECT_EQ(guarded_provider_->Schemes(),
            (std::vector<std::string>{"http", "https"}));
  std::optional<std::vector<std::string>> listed;
  guarded_provider_->ListSiblingFileUrls(
      "https://media.example/movie.mp4",
      [&](absl::StatusOr<std::vector<std::string>> urls) {
        ASSERT_TRUE(urls.ok());
        listed = *std::move(urls);
      });
  ASSERT_TRUE(listed.has_value());
  EXPECT_EQ(listed->size(), 1U);
}

}

}
