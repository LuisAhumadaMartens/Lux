#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_http_transport.h"
#include "fake_stream_provider.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/base/url_redactor.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/source_router.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace umbra::player::internal {
namespace {

constexpr absl::Duration kMaxBackoff = absl::Milliseconds(400);

class OpenSink final : public pipeline::SampleSink {
 public:
  void OnOpened(pipeline::SourceDescription value) override {
    description = std::move(value);
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    error = std::move(value);
  }
  void OnDurationChanged(penumbra::MediaTime duration) override {
    static_cast<void>(duration);
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    static_cast<void>(samples);
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
  }
  void OnSourceError(base::ErrorDetail value) override {
    error = std::move(value);
  }

  std::optional<pipeline::SourceDescription> description;
  std::optional<base::ErrorDetail> error;
};

class SourceRouterOpenRetryTest : public ::testing::Test {
 protected:
  SourceRouterOpenRetryTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        redactor_(std::make_shared<const base::UrlRedactor>()),
        sink_(std::make_shared<OpenSink>()) {}

  static settings::Snapshot RetrySettings(std::int64_t max_attempts) {
    settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
    EXPECT_TRUE(store
                    .Set(settings::Layer::kIntegrator,
                         settings::kNetworkRetryMaxAttempts, max_attempts)
                    .ok());
    EXPECT_TRUE(store
                    .Set(settings::Layer::kIntegrator,
                         settings::kNetworkRetryInitialBackoffMs,
                         absl::Milliseconds(100))
                    .ok());
    EXPECT_TRUE(store
                    .Set(settings::Layer::kIntegrator,
                         settings::kNetworkRetryMaxBackoffMs, kMaxBackoff)
                    .ok());
    return store.TakeSnapshot();
  }

  void Start(const std::optional<settings::Snapshot>& load_settings) {
    const std::string playlist =
        "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXTINF:4,\nsegment.ts\n"
        "#EXT-X-ENDLIST\n";
    provider_ = std::make_shared<source::test::FakeStreamProvider>(
        std::vector<uint8_t>(playlist.begin(), playlist.end()), true, true,
        4096);
    provider_->SetSchemes({"https"});
    transport_ = std::make_shared<source::test::FakeHttpTransport>();
    auto registry = std::make_shared<source::SchemeRegistry>();
    ASSERT_TRUE(registry->RegisterByteStream(provider_).ok());
    auto resolver =
        std::make_shared<source::SourceResolver>(registry, redactor_);
    auto create =
        CreateSourceResolver(resolver, runner_, transport_, redactor_);
    routed_ = create("https://media.example/index.m3u8", nullptr, {}, {}, false,
                     {}, manifest::kDefaultDashMpdMaxBytes, load_settings);
    ASSERT_NE(routed_, nullptr);
    ASSERT_TRUE(runner_->PostTask([this] { routed_->Open(sink_); }));
    environment_.RunUntilIdle();
  }

  void Settle(int rounds) {
    for (int round = 0; round < rounds; ++round) {
      provider_->StepAll();
      environment_.RunUntilIdle();
      environment_.FastForwardBy(kMaxBackoff);
    }
    provider_->StepAll();
    environment_.RunUntilIdle();
  }

  void Close() {
    ASSERT_TRUE(runner_->PostTask([this] { routed_->Close(); }));
    environment_.RunUntilIdle();
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<OpenSink> sink_;
  std::shared_ptr<source::test::FakeStreamProvider> provider_;
  std::shared_ptr<source::test::FakeHttpTransport> transport_;
  std::unique_ptr<pipeline::SampleSource> routed_;
};

TEST_F(SourceRouterOpenRetryTest, ATransientOpenFailureIsRetriedAndRecovers) {
  Start(RetrySettings(3));
  provider_->FailOpenWith(absl::UnavailableError("connection reset"), 2);
  Settle(4);
  EXPECT_FALSE(sink_->error.has_value());
  EXPECT_EQ(provider_->Streams().size(), 3U);
  EXPECT_FALSE(transport_->Requests().empty());
  Close();
}

TEST_F(SourceRouterOpenRetryTest, ATimedOutOpenIsRetried) {
  Start(RetrySettings(3));
  provider_->FailOpenWith(absl::DeadlineExceededError("no data for 20000 ms"),
                          1);
  Settle(3);
  EXPECT_FALSE(sink_->error.has_value());
  EXPECT_EQ(provider_->Streams().size(), 2U);
  Close();
}

TEST_F(SourceRouterOpenRetryTest, AFailureAfterTheOpenIsRetriedToo) {
  Start(RetrySettings(3));
  ASSERT_FALSE(provider_->Streams().empty());
  ASSERT_TRUE(provider_->Step(0));
  environment_.RunUntilIdle();
  provider_->FailStreamAfterOpen(0, absl::UnavailableError("peer reset"));
  environment_.RunUntilIdle();
  Settle(3);
  EXPECT_FALSE(sink_->error.has_value());
  EXPECT_GE(provider_->Streams().size(), 2U);
  EXPECT_FALSE(transport_->Requests().empty());
  Close();
}

TEST_F(SourceRouterOpenRetryTest, TheRetryBudgetBoundsTheAttempts) {
  Start(RetrySettings(2));
  provider_->FailOpenWith(absl::DeadlineExceededError("no data for 20000 ms"));
  Settle(6);
  ASSERT_TRUE(sink_->error.has_value());
  EXPECT_EQ(sink_->error->code, base::ErrorCode::kNetworkTimeout);
  EXPECT_EQ(provider_->Streams().size(), 3U);
  EXPECT_TRUE(transport_->Requests().empty());
}

TEST_F(SourceRouterOpenRetryTest, ABudgetOfZeroFailsAtOnce) {
  Start(RetrySettings(0));
  provider_->FailOpenWith(absl::UnavailableError("connection reset"));
  Settle(2);
  ASSERT_TRUE(sink_->error.has_value());
  EXPECT_EQ(provider_->Streams().size(), 1U);
}

TEST_F(SourceRouterOpenRetryTest, APermanentFailureIsNotRetried) {
  Start(RetrySettings(3));
  provider_->FailOpenWith(absl::NotFoundError("gone"));
  Settle(3);
  ASSERT_TRUE(sink_->error.has_value());
  EXPECT_EQ(sink_->error->code, base::ErrorCode::kSourceNotFound);
  EXPECT_EQ(provider_->Streams().size(), 1U);
}

TEST_F(SourceRouterOpenRetryTest, ALoadWithoutSettingsDoesNotRetry) {
  Start(std::nullopt);
  provider_->FailOpenWith(absl::UnavailableError("connection reset"), 1);
  Settle(3);
  ASSERT_TRUE(sink_->error.has_value());
  EXPECT_EQ(provider_->Streams().size(), 1U);
}

TEST_F(SourceRouterOpenRetryTest, ClosingDuringTheBackoffCancelsTheRetry) {
  Start(RetrySettings(3));
  provider_->FailOpenWith(absl::UnavailableError("connection reset"), 1);
  provider_->StepAll();
  environment_.RunUntilIdle();
  ASSERT_EQ(provider_->Streams().size(), 1U);
  Close();
  environment_.FastForwardBy(absl::Seconds(10));
  EXPECT_EQ(provider_->Streams().size(), 1U);
  EXPECT_FALSE(sink_->error.has_value());
}

}
}
