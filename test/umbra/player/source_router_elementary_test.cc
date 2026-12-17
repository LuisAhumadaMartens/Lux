#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_http_transport.h"
#include "fake_network.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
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

constexpr uint32_t kVideoTrack = 1;
constexpr uint32_t kAudioTrack = 2;

class ElementarySink final : public pipeline::SampleSink {
 public:
  void OnOpened(pipeline::SourceDescription value) override {
    description = std::move(value);
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    open_error = std::move(value);
  }
  void OnDurationChanged(penumbra::MediaTime duration) override {
    static_cast<void>(duration);
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    static_cast<void>(ticket);
    for (penumbra::EncodedSample& sample : samples) {
      delivered[track_id].push_back(std::move(sample));
    }
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    ++ended[track_id];
  }
  void OnSourceError(base::ErrorDetail value) override {
    source_error = std::move(value);
  }

  std::optional<pipeline::SourceDescription> description;
  std::optional<base::ErrorDetail> open_error;
  std::optional<base::ErrorDetail> source_error;
  std::map<uint32_t, std::vector<penumbra::EncodedSample>> delivered;
  std::map<uint32_t, int> ended;
};

penumbra::StreamInfo VideoStream() {
  penumbra::StreamInfo info;
  info.track_id = kVideoTrack;
  info.codec = penumbra::CodecId::kH264;
  info.time_base = penumbra::Rational::Of(1, 90000);
  info.format = penumbra::VideoInfo{};
  return info;
}

penumbra::StreamInfo AudioStream() {
  penumbra::StreamInfo info;
  info.track_id = kAudioTrack;
  info.codec = penumbra::CodecId::kAac;
  info.time_base = penumbra::Rational::Of(1, 48000);
  info.format = penumbra::AudioInfo{};
  return info;
}

penumbra::EncodedSample Sample(uint32_t track_id) {
  penumbra::EncodedSample sample;
  sample.track_id = track_id;
  sample.data = penumbra::SharedBytes::Adopt(std::vector<uint8_t>(8, 1));
  sample.key_frame = true;
  return sample;
}

class SourceRouterElementaryTest : public ::testing::Test {
 protected:
  SourceRouterElementaryTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        redactor_(std::make_shared<const base::UrlRedactor>()),
        provider_(
            std::make_shared<penumbra::test::FakeElementaryStreamProvider>(
                std::vector<std::string>{"rtsp"})),
        sink_(std::make_shared<ElementarySink>()) {}

  void Start(const std::string& url,
             const std::optional<settings::Snapshot>& settings = std::nullopt) {
    auto registry = std::make_shared<source::SchemeRegistry>();
    ASSERT_TRUE(registry->RegisterElementaryStream(provider_).ok());
    auto resolver =
        std::make_shared<source::SourceResolver>(registry, redactor_);
    auto create = CreateSourceResolver(
        resolver, runner_, std::make_shared<source::test::FakeHttpTransport>(),
        redactor_);
    routed_ = create(url, nullptr, {}, {}, false, {},
                     manifest::kDefaultDashMpdMaxBytes, settings);
    ASSERT_NE(routed_, nullptr);
    ASSERT_TRUE(runner_->PostTask([this] { routed_->Open(sink_); }));
    environment_.RunUntilIdle();
  }

  void Pump() {
    provider_->Pump();
    environment_.RunUntilIdle();
  }

  void Request(uint32_t track_id, size_t count) {
    ASSERT_TRUE(runner_->PostTask([this, track_id, count] {
      routed_->RequestSamples(1, track_id, count);
    }));
    environment_.RunUntilIdle();
  }

  void Close() {
    ASSERT_TRUE(runner_->PostTask([this] { routed_->Close(); }));
    environment_.RunUntilIdle();
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<penumbra::test::FakeElementaryStreamProvider> provider_;
  std::shared_ptr<ElementarySink> sink_;
  std::unique_ptr<pipeline::SampleSource> routed_;
};

TEST_F(SourceRouterElementaryTest, PlaysAnElementaryStreamSchemeEndToEnd) {
  provider_->SetScript({.streams = {VideoStream(), AudioStream()},
                        .samples = {Sample(kVideoTrack), Sample(kAudioTrack),
                                    Sample(kVideoTrack)},
                        .failure = std::nullopt,
                        .samples_before_streams = false,
                        .error_before_streams = false,
                        .duplicate_error = false,
                        .ignore_pause = false});
  Start("rtsp://camera.example/live");
  ASSERT_EQ(provider_->Requests().size(), 1U);
  EXPECT_EQ(provider_->Requests()[0].url, "rtsp://camera.example/live");
  EXPECT_FALSE(sink_->description.has_value());
  Pump();
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_EQ(sink_->description->streams.size(), 2U);
  Request(kVideoTrack, 8);
  Request(kAudioTrack, 8);
  EXPECT_EQ(sink_->delivered[kVideoTrack].size(), 2U);
  EXPECT_EQ(sink_->delivered[kAudioTrack].size(), 1U);
  EXPECT_EQ(sink_->ended[kVideoTrack], 1);
  EXPECT_EQ(sink_->ended[kAudioTrack], 1);
  EXPECT_FALSE(sink_->source_error.has_value());
  Close();
}

TEST_F(SourceRouterElementaryTest, UserInformationBecomesTheRequestCredential) {
  provider_->SetScript({.streams = {VideoStream()},
                        .samples = {},
                        .failure = std::nullopt,
                        .samples_before_streams = false,
                        .error_before_streams = false,
                        .duplicate_error = false,
                        .ignore_pause = false});
  Start("rtsp://viewer:secret@camera.example:8554/live?token=1");
  ASSERT_EQ(provider_->Requests().size(), 1U);
  const penumbra::ElementaryStreamRequest request = provider_->Requests()[0];
  EXPECT_EQ(request.url.find("secret"), std::string::npos);
  EXPECT_EQ(request.url.find("viewer"), std::string::npos);
  ASSERT_TRUE(request.credential.has_value());
  EXPECT_EQ(request.credential->username, "viewer");
  EXPECT_EQ(request.credential->password, "secret");
  Close();
}

TEST_F(SourceRouterElementaryTest,
       ARejectedSessionFailsTheOpenWithAMappedError) {
  provider_->SetScript({.streams = {},
                        .samples = {},
                        .failure = absl::UnauthenticatedError("rejected"),
                        .samples_before_streams = false,
                        .error_before_streams = true,
                        .duplicate_error = false,
                        .ignore_pause = false});
  Start("rtsp://camera.example/live");
  Pump();
  ASSERT_TRUE(sink_->open_error.has_value());
  EXPECT_EQ(sink_->open_error->code, base::ErrorCode::kSourceAccessDenied);
  EXPECT_FALSE(sink_->description.has_value());
}

TEST_F(SourceRouterElementaryTest, AFailureAfterTheOpenIsASourceError) {
  provider_->SetScript({.streams = {VideoStream()},
                        .samples = {Sample(kVideoTrack)},
                        .failure = absl::UnavailableError("connection lost"),
                        .samples_before_streams = false,
                        .error_before_streams = false,
                        .duplicate_error = false,
                        .ignore_pause = false});
  Start("rtsp://camera.example/live");
  Pump();
  ASSERT_TRUE(sink_->source_error.has_value());
  EXPECT_EQ(sink_->source_error->code, base::ErrorCode::kSourceReadFailed);
  EXPECT_FALSE(sink_->open_error.has_value());
}

TEST_F(SourceRouterElementaryTest, ProtocolSettingsReachTheProvider) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kNetworkRtspTransport,
                       settings::NetworkRtspTransport::kTcp)
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kUser,
                       settings::kNetworkProtocolJitterBufferMs,
                       absl::Milliseconds(300))
                  .ok());
  Start("rtsp://cam.test/live", store.TakeSnapshot());
  const std::vector<penumbra::ElementaryStreamRequest> requests =
      provider_->Requests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests.front().options,
            (std::vector<penumbra::ProtocolOption>{
                {.key = "network.protocol.jitter_buffer_ms", .value = "300"},
                {.key = "network.rtsp.transport", .value = "tcp"}}));
  Close();
}

}
}
