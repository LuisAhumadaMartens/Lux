#include "umbra/pipeline/elementary_stream_source.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "output_mode_capabilities.h"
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
#include "umbra/pipeline/sample_source.h"

namespace umbra::pipeline {
namespace {

constexpr uint32_t kVideoTrack = 1;
constexpr uint32_t kAudioTrack = 2;
constexpr uint32_t kTextTrack = 3;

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

penumbra::StreamInfo TextStream() {
  penumbra::StreamInfo info;
  info.track_id = kTextTrack;
  info.format = penumbra::TextInfo{};
  return info;
}

penumbra::EncodedSample Sample(uint32_t track_id, size_t bytes,
                               bool key_frame = true) {
  penumbra::EncodedSample sample;
  sample.track_id = track_id;
  sample.data = penumbra::SharedBytes::Adopt(std::vector<uint8_t>(bytes, 0));
  sample.key_frame = key_frame;
  return sample;
}

class FakeStream final : public penumbra::ElementaryStream {
 public:
  explicit FakeStream(std::shared_ptr<int> cancels, std::shared_ptr<int> pauses,
                      std::shared_ptr<int> resumes)
      : cancels_(std::move(cancels)),
        pauses_(std::move(pauses)),
        resumes_(std::move(resumes)) {}

  void Cancel() override { ++*cancels_; }
  absl::Status Pause() override {
    ++*pauses_;
    return absl::OkStatus();
  }
  absl::Status Resume() override {
    ++*resumes_;
    return absl::OkStatus();
  }

 private:
  std::shared_ptr<int> cancels_;
  std::shared_ptr<int> pauses_;
  std::shared_ptr<int> resumes_;
};

class FakeProvider final : public penumbra::ElementaryStreamProvider {
 public:
  [[nodiscard]] std::vector<std::string> Schemes() const override {
    return {"rtsp"};
  }

  absl::StatusOr<std::unique_ptr<penumbra::ElementaryStream>> Open(
      penumbra::ElementaryStreamRequest request,
      std::shared_ptr<penumbra::ElementaryStreamCallbacks> callbacks) override {
    requests.push_back(std::move(request));
    if (!open_status.ok()) {
      return open_status;
    }
    this->callbacks = std::move(callbacks);
    return std::make_unique<FakeStream>(cancels, pauses, resumes);
  }

  absl::Status open_status;
  std::vector<penumbra::ElementaryStreamRequest> requests;
  std::shared_ptr<penumbra::ElementaryStreamCallbacks> callbacks;
  std::shared_ptr<int> cancels = std::make_shared<int>(0);
  std::shared_ptr<int> pauses = std::make_shared<int>(0);
  std::shared_ptr<int> resumes = std::make_shared<int>(0);
};

class RecordingSink final : public SampleSink {
 public:
  void OnOpened(SourceDescription value) override {
    description = std::move(value);
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    open_error = std::move(value);
  }
  void OnDurationChanged(penumbra::MediaTime value) override {
    static_cast<void>(value);
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> values) override {
    for (penumbra::EncodedSample& sample : values) {
      tickets.push_back(ticket);
      samples[track_id].push_back(std::move(sample));
    }
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    ++eos[track_id];
  }
  void OnSourceError(base::ErrorDetail value) override {
    source_error = std::move(value);
  }

  std::optional<SourceDescription> description;
  std::optional<base::ErrorDetail> open_error;
  std::optional<base::ErrorDetail> source_error;
  std::map<uint32_t, std::vector<penumbra::EncodedSample>> samples;
  std::vector<penumbra::SeekTicket> tickets;
  std::map<uint32_t, int> eos;
};

class ElementaryStreamSourceTest : public ::testing::Test {
 protected:
  ElementaryStreamSourceTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        redactor_(std::make_shared<const base::UrlRedactor>()),
        provider_(std::make_shared<FakeProvider>()),
        sink_(std::make_shared<RecordingSink>()) {}

  void CreateSource(ElementaryStreamSourceOptions options = {}) {
    auto created = ElementaryStreamSource::Create(
        provider_,
        {.url = "rtsp://camera.example/live", .credential = {}, .options = {}},
        runner_, redactor_, std::move(options));
    ASSERT_TRUE(created.ok()) << created.status();
    source_ = std::move(*created);
  }

  void OpenSource() {
    ASSERT_TRUE(runner_->PostTask([this] { source_->Open(sink_); }));
    environment_.RunUntilIdle();
  }

  void Describe(std::vector<penumbra::StreamInfo> streams) {
    ASSERT_NE(provider_->callbacks, nullptr);
    ASSERT_TRUE(provider_->callbacks->OnStreams(std::move(streams)).ok());
    environment_.RunUntilIdle();
  }

  void Push(penumbra::EncodedSample sample) {
    ASSERT_TRUE(
        provider_->callbacks->OnSample(std::move(sample), absl::ZeroDuration())
            .ok());
    environment_.RunUntilIdle();
  }

  void Grant(penumbra::SeekTicket ticket, uint32_t track_id, size_t count) {
    ASSERT_TRUE(runner_->PostTask([this, ticket, track_id, count] {
      source_->RequestSamples(ticket, track_id, count);
    }));
    environment_.RunUntilIdle();
  }

  void OpenWithVideoAndAudio() {
    CreateSource();
    OpenSource();
    Describe({VideoStream(), AudioStream()});
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<FakeProvider> provider_;
  std::shared_ptr<RecordingSink> sink_;
  std::unique_ptr<ElementaryStreamSource> source_;
};

TEST_F(ElementaryStreamSourceTest, RejectsMissingDependencies) {
  EXPECT_FALSE(
      ElementaryStreamSource::Create(nullptr, {}, runner_, redactor_).ok());
  EXPECT_FALSE(
      ElementaryStreamSource::Create(provider_, {}, nullptr, redactor_).ok());
  EXPECT_FALSE(
      ElementaryStreamSource::Create(provider_, {}, runner_, nullptr).ok());
}

TEST_F(ElementaryStreamSourceTest, OpensTheProviderWithTheRequestedUrl) {
  CreateSource();
  OpenSource();
  ASSERT_EQ(provider_->requests.size(), 1U);
  EXPECT_EQ(provider_->requests[0].url, "rtsp://camera.example/live");
  EXPECT_FALSE(sink_->description.has_value());
}

TEST_F(ElementaryStreamSourceTest, DescribesVideoForAPortThatOnlyPunchesOut) {
  CreateSource({.pause_threshold_bytes = kDefaultElementaryPauseThresholdBytes,
                .capabilities = std::make_shared<test::OutputModeCapabilities>(
                    test::kPunchOutOnly)});
  OpenSource();
  Describe({VideoStream(), AudioStream()});
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_EQ(sink_->description->output_mode, penumbra::OutputMode::kPunchOut);
  ASSERT_EQ(sink_->description->streams.size(), 2U);
  EXPECT_EQ(sink_->description->streams[0].output_mode,
            penumbra::OutputMode::kPunchOut);
  EXPECT_EQ(sink_->description->streams[1].output_mode,
            penumbra::OutputMode::kTexture);
}

TEST_F(ElementaryStreamSourceTest, DescribesPlayableStreamsWithoutADuration) {
  CreateSource();
  OpenSource();
  Describe({VideoStream(), AudioStream(), TextStream()});
  ASSERT_TRUE(sink_->description.has_value());
  ASSERT_EQ(sink_->description->streams.size(), 2U);
  EXPECT_EQ(sink_->description->streams[0].info.track_id, kVideoTrack);
  EXPECT_EQ(sink_->description->streams[1].info.track_id, kAudioTrack);
  EXPECT_FALSE(sink_->description->duration.is_finite());
  EXPECT_FALSE(sink_->description->seekable_range.has_value());
  EXPECT_FALSE(sink_->description->live.has_value());
}

TEST_F(ElementaryStreamSourceTest, DeliversNothingUntilTheSinkGrantsSamples) {
  OpenWithVideoAndAudio();
  Push(Sample(kVideoTrack, 10));
  Push(Sample(kVideoTrack, 10));
  EXPECT_TRUE(sink_->samples.empty());
  Grant(1, kVideoTrack, 1);
  ASSERT_EQ(sink_->samples[kVideoTrack].size(), 1U);
  Grant(1, kVideoTrack, 5);
  EXPECT_EQ(sink_->samples[kVideoTrack].size(), 2U);
}

TEST_F(ElementaryStreamSourceTest, DeliversSamplesAsTheyArriveOnceGranted) {
  OpenWithVideoAndAudio();
  Grant(7, kAudioTrack, 2);
  Push(Sample(kAudioTrack, 4));
  ASSERT_EQ(sink_->samples[kAudioTrack].size(), 1U);
  Push(Sample(kAudioTrack, 4));
  Push(Sample(kAudioTrack, 4));
  EXPECT_EQ(sink_->samples[kAudioTrack].size(), 2U);
  EXPECT_EQ(sink_->tickets, (std::vector<penumbra::SeekTicket>{7, 7}));
}

TEST_F(ElementaryStreamSourceTest, EverySampleCarriesTheTrackConfiguration) {
  OpenWithVideoAndAudio();
  Grant(1, kVideoTrack, 4);
  Push(Sample(kVideoTrack, 3));
  ASSERT_EQ(sink_->samples[kVideoTrack].size(), 1U);
  const auto& configuration = sink_->samples[kVideoTrack][0].config_change;
  ASSERT_NE(configuration, nullptr);
  EXPECT_EQ(configuration->track_id, kVideoTrack);
  EXPECT_EQ(configuration->codec, penumbra::CodecId::kH264);
}

TEST_F(ElementaryStreamSourceTest, AProviderConfigurationChangeIsKept) {
  OpenWithVideoAndAudio();
  Grant(1, kVideoTrack, 4);
  penumbra::StreamInfo changed = VideoStream();
  changed.codec = penumbra::CodecId::kHevc;
  penumbra::EncodedSample with_change = Sample(kVideoTrack, 3);
  with_change.config_change =
      std::make_shared<const penumbra::StreamInfo>(std::move(changed));
  Push(std::move(with_change));
  Push(Sample(kVideoTrack, 3));
  ASSERT_EQ(sink_->samples[kVideoTrack].size(), 2U);
  EXPECT_EQ(sink_->samples[kVideoTrack][1].config_change->codec,
            penumbra::CodecId::kHevc);
}

TEST_F(ElementaryStreamSourceTest, IgnoresSamplesOfUnknownTracks) {
  OpenWithVideoAndAudio();
  Grant(1, kVideoTrack, 4);
  Push(Sample(kTextTrack, 3));
  Push(Sample(99, 3));
  EXPECT_TRUE(sink_->samples.empty());
}

TEST_F(ElementaryStreamSourceTest, EndsEachTrackAfterItsQueueDrains) {
  OpenWithVideoAndAudio();
  Push(Sample(kVideoTrack, 3));
  ASSERT_TRUE(provider_->callbacks->OnEnd().ok());
  environment_.RunUntilIdle();
  EXPECT_TRUE(sink_->eos.empty());
  Grant(1, kVideoTrack, 4);
  EXPECT_EQ(sink_->samples[kVideoTrack].size(), 1U);
  EXPECT_EQ(sink_->eos[kVideoTrack], 1);
  Grant(1, kVideoTrack, 4);
  EXPECT_EQ(sink_->eos[kVideoTrack], 1);
  Grant(1, kAudioTrack, 1);
  EXPECT_EQ(sink_->eos[kAudioTrack], 1);
}

TEST_F(ElementaryStreamSourceTest, PausesTheProviderWhenTheQueueIsFull) {
  CreateSource({.pause_threshold_bytes = 100, .capabilities = nullptr});
  OpenSource();
  Describe({VideoStream()});
  Push(Sample(kVideoTrack, 60));
  EXPECT_EQ(*provider_->pauses, 0);
  Push(Sample(kVideoTrack, 60));
  EXPECT_EQ(*provider_->pauses, 1);
  Push(Sample(kVideoTrack, 60));
  EXPECT_EQ(*provider_->pauses, 1);
  Grant(1, kVideoTrack, 1);
  EXPECT_EQ(*provider_->resumes, 0);
  Grant(1, kVideoTrack, 1);
  EXPECT_EQ(*provider_->resumes, 0);
  Grant(1, kVideoTrack, 1);
  EXPECT_EQ(*provider_->resumes, 1);
}

TEST_F(ElementaryStreamSourceTest, KeepsReadingWhileAnotherTrackStarves) {
  CreateSource({.pause_threshold_bytes = 100, .capabilities = nullptr});
  OpenSource();
  Describe({VideoStream(), AudioStream()});
  Grant(1, kAudioTrack, 1);
  Push(Sample(kVideoTrack, 200));
  EXPECT_EQ(*provider_->pauses, 0);
  Push(Sample(kAudioTrack, 4));
  EXPECT_EQ(sink_->samples[kAudioTrack].size(), 1U);
  EXPECT_EQ(*provider_->pauses, 1);
}

TEST_F(ElementaryStreamSourceTest, ResumesWhenATrackStarvesWhilePaused) {
  CreateSource({.pause_threshold_bytes = 100, .capabilities = nullptr});
  OpenSource();
  Describe({VideoStream(), AudioStream()});
  Push(Sample(kVideoTrack, 200));
  EXPECT_EQ(*provider_->pauses, 1);
  Grant(1, kAudioTrack, 1);
  EXPECT_EQ(*provider_->resumes, 1);
}

TEST_F(ElementaryStreamSourceTest, ASeekDiscardsGrantsAndUsesTheNewTicket) {
  OpenWithVideoAndAudio();
  Grant(1, kVideoTrack, 3);
  Push(Sample(kVideoTrack, 3));
  ASSERT_EQ(sink_->samples[kVideoTrack].size(), 1U);
  ASSERT_TRUE(runner_->PostTask([this] {
    source_->Seek(2, penumbra::MediaTime::FromMicroseconds(1000));
  }));
  environment_.RunUntilIdle();
  Push(Sample(kVideoTrack, 3));
  EXPECT_EQ(sink_->samples[kVideoTrack].size(), 1U);
  Grant(2, kVideoTrack, 1);
  ASSERT_EQ(sink_->samples[kVideoTrack].size(), 2U);
  EXPECT_EQ(sink_->tickets.back(), 2U);
}

TEST_F(ElementaryStreamSourceTest, ResolvesSeeksToTheRequestedPosition) {
  CreateSource();
  const penumbra::MediaTime position =
      penumbra::MediaTime::FromMicroseconds(42);
  const SeekPoint point =
      source_->ResolveSeek(position, SeekMode::kFast, FastSeekSnap::kNearest);
  EXPECT_EQ(point.presentation_time, position);
  EXPECT_EQ(point.decode_time, position);
}

TEST_F(ElementaryStreamSourceTest, AFailureToOpenTheProviderFailsTheOpen) {
  provider_->open_status = absl::NotFoundError("no such stream");
  CreateSource();
  OpenSource();
  ASSERT_TRUE(sink_->open_error.has_value());
  EXPECT_EQ(sink_->open_error->code, base::ErrorCode::kSourceNotFound);
}

TEST_F(ElementaryStreamSourceTest, MapsProviderErrorsBeforeTheStreamsAreKnown) {
  struct Case {
    absl::Status status;
    base::ErrorCode code;
  };
  const std::vector<Case> cases = {
      {absl::UnauthenticatedError("rejected"),
       base::ErrorCode::kSourceAccessDenied},
      {absl::PermissionDeniedError("refused"),
       base::ErrorCode::kSourceAccessDenied},
      {absl::NotFoundError("missing"), base::ErrorCode::kSourceNotFound},
      {absl::DeadlineExceededError("slow"), base::ErrorCode::kNetworkTimeout},
      {absl::UnimplementedError("no track"),
       base::ErrorCode::kSourceNotReadable},
      {absl::UnavailableError("reset"), base::ErrorCode::kSourceReadFailed}};
  for (const Case& scenario : cases) {
    const auto provider = std::make_shared<FakeProvider>();
    const auto sink = std::make_shared<RecordingSink>();
    auto created =
        ElementaryStreamSource::Create(provider, {}, runner_, redactor_);
    ASSERT_TRUE(created.ok());
    const std::unique_ptr<ElementaryStreamSource> source = std::move(*created);
    ASSERT_TRUE(runner_->PostTask([&] { source->Open(sink); }));
    environment_.RunUntilIdle();
    ASSERT_TRUE(provider->callbacks->OnError(scenario.status).ok());
    environment_.RunUntilIdle();
    ASSERT_TRUE(sink->open_error.has_value()) << scenario.status;
    EXPECT_EQ(sink->open_error->code, scenario.code) << scenario.status;
  }
}

TEST_F(ElementaryStreamSourceTest, AnErrorAfterTheOpenIsASourceError) {
  OpenWithVideoAndAudio();
  ASSERT_TRUE(
      provider_->callbacks->OnError(absl::UnavailableError("reset")).ok());
  environment_.RunUntilIdle();
  EXPECT_FALSE(sink_->open_error.has_value());
  ASSERT_TRUE(sink_->source_error.has_value());
  EXPECT_EQ(sink_->source_error->code, base::ErrorCode::kSourceReadFailed);
  EXPECT_EQ(*provider_->cancels, 1);
}

TEST_F(ElementaryStreamSourceTest, AStreamThatEndsBeforeItsTracksFailsTheOpen) {
  CreateSource();
  OpenSource();
  ASSERT_TRUE(provider_->callbacks->OnEnd().ok());
  environment_.RunUntilIdle();
  ASSERT_TRUE(sink_->open_error.has_value());
  EXPECT_EQ(sink_->open_error->code, base::ErrorCode::kSourceReadFailed);
}

TEST_F(ElementaryStreamSourceTest, AStreamOfOnlyTextFailsTheOpen) {
  CreateSource();
  OpenSource();
  Describe({TextStream()});
  ASSERT_TRUE(sink_->open_error.has_value());
  EXPECT_EQ(sink_->open_error->code, base::ErrorCode::kSourceNotReadable);
  EXPECT_FALSE(sink_->description.has_value());
}

TEST_F(ElementaryStreamSourceTest, CloseCancelsTheStreamAndIgnoresLaterData) {
  OpenWithVideoAndAudio();
  Grant(1, kVideoTrack, 4);
  ASSERT_TRUE(runner_->PostTask([this] { source_->Close(); }));
  environment_.RunUntilIdle();
  EXPECT_EQ(*provider_->cancels, 1);
  const absl::Status status = provider_->callbacks->OnSample(
      Sample(kVideoTrack, 3), absl::ZeroDuration());
  environment_.RunUntilIdle();
  EXPECT_TRUE(sink_->samples.empty());
  EXPECT_FALSE(sink_->source_error.has_value());
  static_cast<void>(status);
}

TEST_F(ElementaryStreamSourceTest, DestroyingTheSourceCancelsTheStream) {
  OpenWithVideoAndAudio();
  ASSERT_TRUE(runner_->PostTask([this] { source_.reset(); }));
  environment_.RunUntilIdle();
  EXPECT_EQ(*provider_->cancels, 1);
}

}
}
