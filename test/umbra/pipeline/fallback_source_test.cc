#include "umbra/pipeline/fallback_source.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "fake_data_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/pipeline/open_rejection.h"
#include "umbra/pipeline/sample_source.h"

namespace umbra::pipeline {
namespace {

struct Grant {
  penumbra::SeekTicket ticket = 0;
  uint32_t track_id = 0;
  size_t max_samples = 0;

  friend bool operator==(const Grant&, const Grant&) = default;
};

struct DemuxerState {
  std::shared_ptr<penumbra::FallbackByteSource> source;
  std::shared_ptr<penumbra::FallbackDemuxerCallbacks> callbacks;
  std::vector<Grant> grants;
  std::vector<penumbra::SeekTicket> seeks;
  std::string name_hint;
  int stops = 0;
};

class FakeDemuxer final : public penumbra::FallbackDemuxer {
 public:
  explicit FakeDemuxer(std::shared_ptr<DemuxerState> state)
      : state_(std::move(state)) {}

  absl::Status RequestSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                              size_t max_samples) override {
    state_->grants.push_back(
        {.ticket = ticket, .track_id = track_id, .max_samples = max_samples});
    return absl::OkStatus();
  }
  absl::Status Seek(penumbra::SeekTicket ticket,
                    penumbra::MediaTime position) override {
    static_cast<void>(position);
    state_->seeks.push_back(ticket);
    return absl::OkStatus();
  }
  absl::Status Stop() override {
    ++state_->stops;
    return absl::OkStatus();
  }

 private:
  std::shared_ptr<DemuxerState> state_;
};

class FakeProvider final : public penumbra::FallbackDemuxerProvider {
 public:
  explicit FakeProvider(std::shared_ptr<DemuxerState> state)
      : state_(std::move(state)) {}

  [[nodiscard]] absl::StatusOr<penumbra::FallbackProbe> ProbeFallbackDemuxer(
      std::span<const uint8_t> window,
      std::string_view name_hint) const override {
    static_cast<void>(name_hint);
    return penumbra::FallbackProbe{.supported = !window.empty(),
                                   .container = "fake"};
  }
  absl::StatusOr<std::unique_ptr<penumbra::FallbackDemuxer>>
  OpenFallbackDemuxer(
      penumbra::FallbackDemuxerRequest request,
      std::shared_ptr<penumbra::FallbackByteSource> source,
      std::shared_ptr<penumbra::FallbackDemuxerCallbacks> callbacks) override {
    state_->name_hint = request.name_hint;
    state_->source = std::move(source);
    state_->callbacks = std::move(callbacks);
    return std::unique_ptr<penumbra::FallbackDemuxer>(
        std::make_unique<FakeDemuxer>(state_));
  }

 private:
  std::shared_ptr<DemuxerState> state_;
};

class Sink final : public SampleSink {
 public:
  void OnOpened(SourceDescription value) override {
    description = std::move(value);
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    open_failure = std::move(value);
  }
  void OnDurationChanged(penumbra::MediaTime value) override {
    events.emplace_back("duration");
    duration = value;
  }
  void OnSeekableRangeChanged(std::optional<SeekableRange> value) override {
    range = value;
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> batch) override {
    tickets.push_back(ticket);
    for (penumbra::EncodedSample& sample : batch) {
      samples.push_back(std::move(sample));
    }
    static_cast<void>(track_id);
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    events.push_back("end " + std::to_string(track_id));
  }
  void OnSourceError(base::ErrorDetail value) override {
    source_error = std::move(value);
  }

  std::optional<SourceDescription> description;
  std::optional<base::ErrorDetail> open_failure;
  std::optional<base::ErrorDetail> source_error;
  std::optional<penumbra::MediaTime> duration;
  std::optional<SeekableRange> range;
  std::vector<penumbra::SeekTicket> tickets;
  std::vector<penumbra::EncodedSample> samples;
  std::vector<std::string> events;
};

penumbra::StreamInfo Video(uint32_t track_id, penumbra::CodecId codec) {
  penumbra::StreamInfo info;
  info.track_id = track_id;
  info.codec = codec;
  info.format = penumbra::VideoInfo{};
  return info;
}

penumbra::StreamInfo Audio(uint32_t track_id, penumbra::CodecId codec) {
  penumbra::StreamInfo info;
  info.track_id = track_id;
  info.codec = codec;
  info.format = penumbra::AudioInfo{};
  return info;
}

penumbra::EncodedSample Sample(uint32_t track_id, int64_t milliseconds) {
  penumbra::EncodedSample sample;
  sample.track_id = track_id;
  const auto time_base =
      penumbra::Rational::Create(1, 1000).value_or(penumbra::Rational());
  sample.pts = {.value = milliseconds, .time_base = time_base};
  sample.dts = sample.pts;
  sample.duration = {.value = 20, .time_base = time_base};
  return sample;
}

class RefusingCodec final : public penumbra::CapabilityProvider {
 public:
  explicit RefusingCodec(penumbra::CodecId codec) : codec_(codec) {}

  absl::StatusOr<penumbra::DecodingCapability> QueryDecoding(
      const penumbra::CapabilityRequest& request) const override {
    penumbra::DecodingCapability capability;
    capability.supported = request.stream.codec != codec_;
    return capability;
  }

  absl::StatusOr<bool> CanChangeType(
      const penumbra::StreamConfig& from,
      const penumbra::StreamConfig& to) const override {
    static_cast<void>(from);
    static_cast<void>(to);
    return false;
  }

 private:
  penumbra::CodecId codec_;
};

class FallbackSourceTest : public ::testing::Test {
 protected:
  FallbackSourceTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        data_(std::make_shared<source::test::FakeDataSource>(
            std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8}, true, true, runner_)),
        state_(std::make_shared<DemuxerState>()) {}

  void TearDown() override {
    Run([this] { source_.reset(); });
    state_->source.reset();
    state_->callbacks.reset();
    environment_.RunUntilIdle();
  }

  template <typename Call>
  void Run(Call call) {
    ASSERT_TRUE(runner_->PostTask(std::move(call)));
    environment_.RunUntilIdle();
  }

  void Open(OpenRejectionHandler on_rejected = {},
            std::shared_ptr<const penumbra::CapabilityProvider> capabilities =
                nullptr) {
    const std::shared_ptr<FallbackSlot> slot =
        CreateFallbackSlot(std::make_shared<FakeProvider>(state_), runner_,
                           std::move(capabilities));
    ASSERT_NE(slot, nullptr);
    source_ = slot->CreateSource(data_, nullptr, "source.ogg",
                                 std::move(on_rejected));
    Run([this] { source_->Open(sink_); });
    ASSERT_NE(state_->callbacks, nullptr);
  }

  void Announce(std::vector<penumbra::StreamInfo> streams,
                penumbra::TimeDelta duration, bool seekable = true) {
    penumbra::FallbackDemuxerInfo info;
    info.container = "fake";
    info.streams = std::move(streams);
    info.duration = duration;
    info.seekable = seekable;
    ASSERT_TRUE(state_->callbacks->OnOpen(std::move(info)).ok());
    environment_.RunUntilIdle();
  }

  void Deliver(penumbra::SeekTicket ticket, uint32_t track_id,
               std::vector<penumbra::EncodedSample> samples) {
    ASSERT_TRUE(
        state_->callbacks->OnSamples(ticket, track_id, std::move(samples))
            .ok());
    environment_.RunUntilIdle();
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<source::test::FakeDataSource> data_;
  std::shared_ptr<DemuxerState> state_;
  std::unique_ptr<SampleSource> source_;
  std::shared_ptr<Sink> sink_ = std::make_shared<Sink>();
};

TEST_F(FallbackSourceTest, PlaysTheFirstStreamOfEachTypeWithAKnownCodec) {
  Open();
  EXPECT_EQ(state_->name_hint, "source.ogg");
  Announce({Video(0, penumbra::CodecId::kUnknown),
            Audio(1, penumbra::CodecId::kVorbis),
            Video(2, penumbra::CodecId::kTheora),
            Audio(3, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::FromMilliseconds(4000));

  ASSERT_TRUE(sink_->description.has_value());
  ASSERT_EQ(sink_->description->streams.size(), 2U);
  EXPECT_EQ(sink_->description->streams[0].info.track_id, 1U);
  EXPECT_EQ(sink_->description->streams[1].info.track_id, 2U);
  EXPECT_EQ(sink_->description->audio_tracks.size(), 1U);
  EXPECT_EQ(sink_->description->video_tracks.size(), 1U);
  EXPECT_EQ(sink_->description->duration,
            penumbra::MediaTime::FromMicroseconds(4000000));
  ASSERT_TRUE(sink_->description->seekable_range.has_value());
  EXPECT_TRUE(sink_->description->seekable_on_resume);
  EXPECT_EQ(source_->SelectedAudioTrackId(), "1");
  EXPECT_EQ(source_->SelectedVideoTrackId(), "2");
  EXPECT_TRUE(source_->SelectAudioTrack("1"));
  EXPECT_FALSE(source_->SelectAudioTrack("3"));
  EXPECT_FALSE(source_->CanRefetch());
}

TEST_F(FallbackSourceTest, RotatedTrackUsesCodedWidthWhenDisplaySizeIsAbsent) {
  Open();
  penumbra::StreamInfo stream = Video(0, penumbra::CodecId::kTheora);
  penumbra::VideoInfo format;
  format.coded_width = 1920;
  format.coded_height = 1080;
  format.rotation = penumbra::VideoRotation::k90;
  stream.format = format;
  Announce({stream}, penumbra::TimeDelta::FromMilliseconds(4000));

  ASSERT_TRUE(sink_->description.has_value());
  ASSERT_EQ(sink_->description->video_tracks.size(), 1U);
  EXPECT_EQ(sink_->description->video_tracks.front().height, 1920);
}

TEST_F(FallbackSourceTest, KeepsOneGrantPerTrackUntilTheRequestIsFilled) {
  Open();
  Announce({Audio(0, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::FromMilliseconds(4000));
  Run([this] {
    source_->RequestSamples(7, 0, 3);
    source_->RequestSamples(7, 0, 2);
  });
  ASSERT_EQ(state_->grants.size(), 1U);
  EXPECT_EQ(state_->grants[0],
            (Grant{.ticket = 1, .track_id = 0, .max_samples = 3}));

  Deliver(1, 0, {Sample(0, 0), Sample(0, 20)});
  ASSERT_EQ(state_->grants.size(), 2U);
  EXPECT_EQ(state_->grants[1],
            (Grant{.ticket = 1, .track_id = 0, .max_samples = 3}));
  EXPECT_EQ(sink_->tickets, (std::vector<penumbra::SeekTicket>{7}));
  ASSERT_EQ(sink_->samples.size(), 2U);
  ASSERT_NE(sink_->samples[0].config_change, nullptr);
  EXPECT_EQ(sink_->samples[0].config_change->codec, penumbra::CodecId::kOpus);

  Deliver(1, 0, {Sample(0, 40), Sample(0, 60), Sample(0, 80)});
  EXPECT_EQ(state_->grants.size(), 2U);
}

TEST_F(FallbackSourceTest, HoldsUnfilledDemandUntilLoadingResumes) {
  Open();
  Announce({Audio(0, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::FromMilliseconds(4000));
  Run([this] {
    source_->RequestSamples(7, 0, 3);
    source_->SetMediaLoading(false);
    source_->RequestSamples(7, 0, 2);
  });

  Deliver(1, 0, {Sample(0, 0), Sample(0, 20)});
  ASSERT_EQ(state_->grants.size(), 1U);
  EXPECT_EQ(sink_->samples.size(), 2U);

  Run([this] { source_->SetMediaLoading(true); });
  ASSERT_EQ(state_->grants.size(), 2U);
  EXPECT_EQ(state_->grants[1],
            (Grant{.ticket = 1, .track_id = 0, .max_samples = 3}));
}

TEST_F(FallbackSourceTest, ASeekTakesALargerTicketAndDropsOlderReplies) {
  Open();
  Announce({Audio(0, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::FromMilliseconds(4000));
  Run([this] {
    source_->RequestSamples(1, 0, 4);
    source_->Seek(2, penumbra::MediaTime::FromMicroseconds(2000000));
    source_->RequestSamples(2, 0, 4);
  });
  EXPECT_EQ(state_->seeks, (std::vector<penumbra::SeekTicket>{2}));
  ASSERT_EQ(state_->grants.size(), 2U);
  EXPECT_EQ(state_->grants[1],
            (Grant{.ticket = 2, .track_id = 0, .max_samples = 4}));

  Deliver(1, 0, {Sample(0, 0)});
  EXPECT_TRUE(sink_->samples.empty());
  Deliver(2, 0, {Sample(0, 2000)});
  EXPECT_EQ(sink_->tickets, (std::vector<penumbra::SeekTicket>{2}));
}

TEST_F(FallbackSourceTest, AnnouncesTheDurationAtTheEndWhenTheFileHasNone) {
  Open();
  Announce({Audio(0, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_FALSE(sink_->description->seekable_range.has_value());
  Run([this] { source_->RequestSamples(1, 0, 4); });
  Deliver(1, 0, {Sample(0, 100)});
  ASSERT_TRUE(state_->callbacks->OnEndOfStream(1, 0).ok());
  environment_.RunUntilIdle();

  EXPECT_EQ(sink_->events, (std::vector<std::string>{"duration", "end 0"}));
  EXPECT_EQ(sink_->duration, penumbra::MediaTime::FromMicroseconds(120000));
  ASSERT_TRUE(sink_->range.has_value());

  Run([this] { source_->RequestSamples(1, 0, 1); });
  EXPECT_EQ(sink_->events.back(), "end 0");
  EXPECT_EQ(state_->grants.size(), 2U);
}

TEST_F(FallbackSourceTest, RefusesAFileWhoseOnlyVideoHasNoKnownCodec) {
  Open();
  Announce({Video(0, penumbra::CodecId::kUnknown),
            Audio(1, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  EXPECT_FALSE(sink_->description.has_value());
  ASSERT_TRUE(sink_->open_failure.has_value());
  EXPECT_EQ(sink_->open_failure->code, base::ErrorCode::kCodecUnsupported);
}

TEST_F(FallbackSourceTest, PlaysAFileWithOnlyAudio) {
  Open();
  Announce({Audio(1, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_EQ(sink_->description->streams.size(), 1U);
}

TEST_F(FallbackSourceTest, RefusesAFileWhoseVideoThePortCannotDecode) {
  Open({}, std::make_shared<RefusingCodec>(penumbra::CodecId::kTheora));
  Announce({Video(0, penumbra::CodecId::kTheora),
            Audio(1, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  EXPECT_FALSE(sink_->description.has_value());
  ASSERT_TRUE(sink_->open_failure.has_value());
  EXPECT_EQ(sink_->open_failure->code, base::ErrorCode::kCodecUnsupported);
}

TEST_F(FallbackSourceTest, PlaysVideoWhenThePortCannotDecodeTheAudio) {
  Open({}, std::make_shared<RefusingCodec>(penumbra::CodecId::kOpus));
  Announce({Video(0, penumbra::CodecId::kTheora),
            Audio(1, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_EQ(sink_->description->streams.size(), 1U);
  EXPECT_EQ(source_->SelectedVideoTrackId(), "0");
}

TEST_F(FallbackSourceTest, PlaysTheFirstVideoThePortDecodes) {
  Open({}, std::make_shared<RefusingCodec>(penumbra::CodecId::kTheora));
  Announce(
      {Video(0, penumbra::CodecId::kTheora), Video(2, penumbra::CodecId::kVp8)},
      penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(sink_->description.has_value());
  EXPECT_EQ(source_->SelectedVideoTrackId(), "2");
  EXPECT_EQ(sink_->description->video_tracks.size(), 1U);
}

TEST_F(FallbackSourceTest, RefusesAFileWithNoKnownCodec) {
  Open();
  Announce({Video(0, penumbra::CodecId::kUnknown)},
           penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(sink_->open_failure.has_value());
  EXPECT_EQ(sink_->open_failure->code, base::ErrorCode::kCodecUnsupported);
  EXPECT_EQ(state_->stops, 1);
  EXPECT_TRUE(data_->Closed());
}

TEST_F(FallbackSourceTest, OffersARejectionBeforeOpeningToTheHandler) {
  std::vector<absl::StatusCode> offered;
  Open([&offered](const absl::Status& status, const base::ErrorDetail&) {
    offered.push_back(status.code());
    return true;
  });
  ASSERT_TRUE(
      state_->callbacks->OnError(absl::InvalidArgumentError("not a container"))
          .ok());
  environment_.RunUntilIdle();
  EXPECT_EQ(
      offered,
      (std::vector<absl::StatusCode>{absl::StatusCode::kInvalidArgument}));
  EXPECT_FALSE(sink_->open_failure.has_value());
  EXPECT_EQ(state_->stops, 1);
}

TEST_F(FallbackSourceTest, ReportsAReadFailureWithoutOfferingItToTheHandler) {
  int offered = 0;
  Open([&offered](const absl::Status&, const base::ErrorDetail&) {
    ++offered;
    return true;
  });
  ASSERT_TRUE(
      state_->callbacks->OnError(absl::UnavailableError("connection lost"))
          .ok());
  environment_.RunUntilIdle();
  EXPECT_EQ(offered, 0);
  ASSERT_TRUE(sink_->open_failure.has_value());
  EXPECT_EQ(sink_->open_failure->code, base::ErrorCode::kSourceReadFailed);
}

TEST_F(FallbackSourceTest, ReportsAFailureAfterOpeningAsASourceError) {
  Open();
  Announce({Audio(0, penumbra::CodecId::kOpus)},
           penumbra::TimeDelta::Unknown());
  ASSERT_TRUE(
      state_->callbacks->OnError(absl::DataLossError("truncated")).ok());
  environment_.RunUntilIdle();
  ASSERT_TRUE(sink_->source_error.has_value());
  EXPECT_EQ(sink_->source_error->code, base::ErrorCode::kMediaCorrupt);
  EXPECT_EQ(state_->stops, 1);
}

TEST_F(FallbackSourceTest, ReadsForTheDemuxerThreadOnTheControlSequence) {
  Open();
  std::array<uint8_t, 4> bytes{};
  absl::StatusOr<size_t> read = 0;
  std::atomic<bool> done = false;
  std::thread worker([&] {
    read = state_->source->ReadAt(2, bytes);
    done = true;
  });
  while (!done) {
    environment_.RunUntilIdle();
    data_->DeliverAll();
    std::this_thread::yield();
  }
  worker.join();
  ASSERT_TRUE(read.ok()) << read.status();
  EXPECT_EQ(*read, 4U);
  EXPECT_EQ(bytes, (std::array<uint8_t, 4>{3, 4, 5, 6}));
  EXPECT_EQ(state_->source->Size(), 8U);
  EXPECT_TRUE(state_->source->Seekable());
}

TEST_F(FallbackSourceTest, ClosingReleasesABlockedRead) {
  Open();
  std::array<uint8_t, 4> bytes{};
  absl::StatusOr<size_t> read = 0;
  std::thread worker([&] { read = state_->source->ReadAt(0, bytes); });
  while (data_->InflightCount() == 0) {
    environment_.RunUntilIdle();
    std::this_thread::yield();
  }
  Run([this] { source_->Close(); });
  worker.join();
  EXPECT_EQ(read.status().code(), absl::StatusCode::kCancelled);
  EXPECT_EQ(state_->stops, 1);
  EXPECT_TRUE(data_->Closed());
}

}
}
