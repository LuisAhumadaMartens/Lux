#include "umbra/pipeline/progressive_source.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_data_source.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "mkv_builder.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "ts_builder.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/base/url_redactor.h"
#include "umbra/pipeline/media_events.h"
#include "umbra/pipeline/playback_state.h"
#include "umbra/pipeline/playback_state_machine.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/media_state.h"
#include "umbra/player/tracks.h"
#include "umbra/source/source_error.h"

namespace umbra::pipeline {
namespace {

class RecordingSink final : public SampleSink {
 public:
  void OnOpened(SourceDescription value) override {
    description = std::move(value);
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    error = std::move(value);
  }
  void OnDurationChanged(penumbra::MediaTime value) override {
    duration = value;
    if (on_duration_changed) {
      on_duration_changed();
    }
  }
  void OnSeekableRangeChanged(std::optional<SeekableRange> range) override {
    seekable_range = range;
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> values) override {
    static_cast<void>(ticket);
    samples += values.size();
    delivered[track_id] += values.size();
    for (const penumbra::EncodedSample& sample : values) {
      if (sample.config_change == nullptr) {
        ++unstated;
      }
      const auto time =
          penumbra::ToMediaTime(sample.pts, penumbra::Rounding::kUp);
      if (sample.key_frame && time.has_value()) {
        key_times[sample.track_id].push_back(*time);
      }
    }
    if (!first_sample.has_value() && !values.empty()) {
      first_sample = std::move(values.front());
    }
    if (on_samples) {
      std::exchange(on_samples, nullptr)();
    }
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    ++eos;
  }
  void OnSourceError(base::ErrorDetail value) override {
    error = std::move(value);
    if (on_source_error) {
      on_source_error();
    }
  }

  std::function<void()> on_source_error;
  std::function<void()> on_duration_changed;
  std::function<void()> on_samples;
  std::optional<SourceDescription> description;
  std::optional<base::ErrorDetail> error;
  std::optional<penumbra::EncodedSample> first_sample;
  penumbra::MediaTime duration = penumbra::MediaTime::Unknown();
  std::optional<SeekableRange> seekable_range;
  std::map<uint32_t, std::vector<penumbra::MediaTime>> key_times;
  std::map<uint32_t, size_t> delivered;
  size_t samples = 0;
  size_t unstated = 0;
  size_t eos = 0;
};

class ProgressiveSourceTest : public ::testing::Test {
 protected:
  ProgressiveSourceTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        redactor_(std::make_shared<const base::UrlRedactor>()) {}

  static std::vector<uint8_t> Fixture(std::string name) {
    const std::string path =
        std::string(LUX_PROGRESSIVE_FIXTURE_DIR) + "/" + std::move(name);
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
  }

  void PlayFixture(std::string name, bool finite_duration,
                   bool expects_range_seek = false) {
    source_data_ = std::make_shared<source::test::FakeDataSource>(
        Fixture(std::move(name)), true, true, runner_);
    auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
    ASSERT_TRUE(created.ok());
    auto source = std::move(*created);
    auto sink = std::make_shared<RecordingSink>();
    ASSERT_TRUE(runner_->PostTask(
        [source = source.get(), sink] { source->Open(sink); }));
    Run();
    ASSERT_TRUE(sink->description.has_value());
    ASSERT_FALSE(sink->description->streams.empty());
    if (finite_duration) {
      EXPECT_TRUE(sink->description->duration.is_finite());
    }
    for (const penumbra::StreamConfig& stream : sink->description->streams) {
      ASSERT_TRUE(
          runner_->PostTask([source = source.get(), id = stream.info.track_id] {
            source->RequestSamples(1, id, 1000);
          }));
      Run();
    }
    EXPECT_GT(sink->samples, 0U);
    EXPECT_EQ(sink->unstated, 0U);
    EXPECT_GT(sink->eos, 0U);
    EXPECT_FALSE(sink->error.has_value());
    if (expects_range_seek) {
      EXPECT_TRUE(std::ranges::any_of(
          source_data_->Log(), [](const source::test::ReadLogEntry& read) {
            return read.offset != 0;
          }));
    }
  }

  void Run(size_t max_passes = 20) {
    for (size_t i = 0; i < max_passes; ++i) {
      source_data_->DeliverAll();
      environment_.RunUntilIdle();
    }
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<source::test::FakeDataSource> source_data_;
};

TEST_F(ProgressiveSourceTest, PlaysProgressiveMp4ToEndOfStream) {
  PlayFixture("progressive_faststart.mp4", true);
}

TEST_F(ProgressiveSourceTest, ReadsTheTailRangeForAnMp4WithTrailingMoov) {
  PlayFixture("progressive_moov_end.mp4", true, true);
}

TEST_F(ProgressiveSourceTest, PlaysWebmToEndOfStream) {
  PlayFixture("webm_vp8_vorbis.webm", false);
}

TEST_F(ProgressiveSourceTest, PlaysTransportStreamToEndOfStream) {
  PlayFixture("h264_aac.ts", false);
}

TEST_F(ProgressiveSourceTest, PlaysFlvToEndOfStream) {
  PlayFixture("h264_aac.flv", true);
}

TEST_F(ProgressiveSourceTest, PlaysAnFlvStreamThatCannotSeekFromTheStart) {
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      Fixture("h264_aac.flv"), false, false, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([source = source.get(), sink] { source->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  EXPECT_EQ(sink->description->streams.size(), 2U);
  EXPECT_FALSE(sink->description->seekable_range.has_value());
  for (const penumbra::StreamConfig& stream : sink->description->streams) {
    ASSERT_TRUE(
        runner_->PostTask([source = source.get(), id = stream.info.track_id] {
          source->RequestSamples(1, id, 1000);
        }));
    Run();
  }
  EXPECT_EQ(sink->samples, 58U);
  EXPECT_EQ(sink->eos, 2U);
  EXPECT_FALSE(sink->error.has_value());
  EXPECT_TRUE(std::ranges::all_of(
      source_data_->Log(),
      [](const source::test::ReadLogEntry& read) { return read.offset == 0; }));
}

TEST_F(ProgressiveSourceTest, PlaysMp3ToEndOfStream) {
  PlayFixture("packed_mp3.mp3", false);
}

TEST_F(ProgressiveSourceTest, OpensRawAudioWithADurationAndASeekableRange) {
  for (const std::string_view name : {std::string_view("packed_mp3.mp3"),
                                      std::string_view("packed_aac.aac")}) {
    SCOPED_TRACE(name);
    source_data_ = std::make_shared<source::test::FakeDataSource>(
        Fixture(std::string(name)), true, true, runner_);
    auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
    ASSERT_TRUE(created.ok());
    auto source = std::move(*created);
    auto sink = std::make_shared<RecordingSink>();
    ASSERT_TRUE(runner_->PostTask(
        [source = source.get(), sink] { source->Open(sink); }));
    Run();
    ASSERT_TRUE(sink->description.has_value());
    ASSERT_TRUE(sink->description->duration.is_finite());
    EXPECT_GT(sink->description->duration, penumbra::MediaTime::Zero());
    ASSERT_TRUE(sink->description->seekable_range.has_value());
    EXPECT_EQ(sink->description->seekable_range->end,
              sink->description->duration);
    EXPECT_TRUE(sink->description->seekable_on_resume);
  }
}

TEST_F(ProgressiveSourceTest, SeeksRawAudioPastAndBehindTheFramesReadSoFar) {
  std::vector<uint8_t> bytes;
  for (size_t index = 0; index < 128; ++index) {
    std::vector<uint8_t> frame(417, 0);
    frame[0] = 0xff;
    frame[1] = 0xfb;
    frame[2] = 0x90;
    frame[3] = 0x64;
    bytes.insert(bytes.end(), frame.begin(), frame.end());
  }
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      std::move(bytes), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([source = source.get(), sink] { source->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  const uint32_t track_id = sink->description->streams.front().info.track_id;
  const auto seek_and_read = [&](penumbra::SeekTicket ticket,
                                 penumbra::MediaTime target) {
    sink->first_sample.reset();
    sink->samples = 0;
    ASSERT_TRUE(
        runner_->PostTask([source = source.get(), ticket, target, track_id] {
          source->Seek(ticket, target);
          source->RequestSamples(ticket, track_id, 1000);
        }));
    Run();
  };

  seek_and_read(2, penumbra::MediaTime::FromMilliseconds(2000));
  ASSERT_TRUE(sink->first_sample.has_value());
  EXPECT_EQ(sink->first_sample->pts.value, 31 * 1152);
  EXPECT_EQ(sink->samples, 97U);

  seek_and_read(3, penumbra::MediaTime::FromMilliseconds(500));
  ASSERT_TRUE(sink->first_sample.has_value());
  EXPECT_EQ(sink->first_sample->pts.value, 19 * 1152);
  EXPECT_EQ(sink->samples, 109U);
  EXPECT_FALSE(sink->error.has_value());
}

TEST_F(ProgressiveSourceTest, ReportsRawAudioDurationRefinementsAfterOpening) {
  std::vector<uint8_t> bytes;
  const auto append_frames = [&bytes](uint8_t rate, size_t size, size_t count) {
    for (size_t index = 0; index < count; ++index) {
      std::vector<uint8_t> frame(size, 0);
      frame[0] = 0xff;
      frame[1] = 0xfb;
      frame[2] = rate;
      frame[3] = 0x64;
      bytes.insert(bytes.end(), frame.begin(), frame.end());
    }
  };
  append_frames(0x90, 417, 32);
  append_frames(0xd0, 835, 96);
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      std::move(bytes), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([source = source.get(), sink] { source->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  const penumbra::MediaTime estimated = sink->description->duration;
  const uint32_t track_id = sink->description->streams.front().info.track_id;
  ASSERT_TRUE(runner_->PostTask([source = source.get(), track_id] {
    source->RequestSamples(1, track_id, 1000);
  }));
  Run();
  const penumbra::MediaTime exact =
      penumbra::MediaTime::FromMicroseconds(3343673);
  EXPECT_GT(estimated, exact);
  EXPECT_EQ(sink->samples, 128U);
  EXPECT_EQ(sink->duration, exact);
  ASSERT_TRUE(sink->seekable_range.has_value());
  EXPECT_EQ(sink->seekable_range->end, exact);
}

TEST_F(ProgressiveSourceTest, KeepsTheRequestsOfASeekMadeDuringADelivery) {
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      Fixture("progressive_faststart.mp4"), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([raw = source.get(), sink] { raw->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  const uint32_t id = sink->description->streams.front().info.track_id;
  size_t before_seek = 0;
  sink->on_samples = [raw = source.get(), recorded = sink.get(), id,
                      &before_seek] {
    before_seek = recorded->samples;
    raw->Seek(2, penumbra::MediaTime::Zero());
    raw->RequestSamples(2, id, 5);
  };

  ASSERT_TRUE(runner_->PostTask(
      [raw = source.get(), id] { raw->RequestSamples(1, id, 3); }));
  Run();

  EXPECT_FALSE(sink->error.has_value());
  EXPECT_GT(before_seek, 0U);
  EXPECT_EQ(sink->samples - before_seek, 5U);
}

TEST_F(ProgressiveSourceTest, ATruncatedFileFailsWithFatalMediaCorruption) {
  std::vector<uint8_t> bytes = Fixture("progressive_faststart.mp4");
  ASSERT_FALSE(bytes.empty());
  bytes.resize(bytes.size() / 2);
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      std::move(bytes), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([source = source.get(), sink] { source->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  ASSERT_FALSE(sink->error.has_value());
  for (const penumbra::StreamConfig& stream : sink->description->streams) {
    ASSERT_TRUE(
        runner_->PostTask([source = source.get(), id = stream.info.track_id] {
          source->RequestSamples(1, id, 1000);
        }));
    Run();
  }
  EXPECT_GT(sink->samples, 0U);
  EXPECT_EQ(sink->eos, 0U);
  ASSERT_TRUE(sink->error.has_value());
  EXPECT_EQ(sink->error->code, base::ErrorCode::kMediaCorrupt);
  EXPECT_EQ(sink->error->severity, base::ErrorSeverity::kFatal);
  EXPECT_TRUE(source_data_->Closed());
}

TEST_F(ProgressiveSourceTest, AReadFailureAfterOpeningIsFatalAndKeepsItsCode) {
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      Fixture("progressive_faststart.mp4"), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  ASSERT_TRUE(
      runner_->PostTask([source = source.get(), sink] { source->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  for (const penumbra::StreamConfig& stream : sink->description->streams) {
    ASSERT_TRUE(
        runner_->PostTask([source = source.get(), id = stream.info.track_id] {
          source->RequestSamples(1, id, 1000);
        }));
    Run();
  }
  ASSERT_GT(sink->eos, 0U);
  ASSERT_FALSE(sink->error.has_value());
  source_data_->FailNext(source::MakeSourceError(
      base::ErrorCode::kNetworkTimeout, absl::StatusCode::kUnavailable,
      "test read timeout", {}, *redactor_));
  ASSERT_TRUE(runner_->PostTask([source = source.get(), sink] {
    source->Seek(2, penumbra::MediaTime::Zero());
    for (const penumbra::StreamConfig& stream : sink->description->streams) {
      source->RequestSamples(2, stream.info.track_id, 1000);
    }
  }));
  Run();
  ASSERT_TRUE(sink->error.has_value());
  EXPECT_EQ(sink->error->code, base::ErrorCode::kNetworkTimeout);
  EXPECT_EQ(sink->error->severity, base::ErrorSeverity::kFatal);
  EXPECT_TRUE(source_data_->Closed());
}

class ProgressiveSeekResolutionTest : public ProgressiveSourceTest {
 protected:
  std::unique_ptr<ProgressiveSource> OpenBytes(std::vector<uint8_t> bytes,
                                               bool seekable = true) {
    source_data_ = std::make_shared<source::test::FakeDataSource>(
        std::move(bytes), seekable, seekable, runner_);
    auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
    EXPECT_TRUE(created.ok());
    if (!created.ok()) {
      return nullptr;
    }
    auto source = std::move(*created);
    sink_ = std::make_shared<RecordingSink>();
    EXPECT_TRUE(runner_->PostTask(
        [raw = source.get(), sink = sink_] { raw->Open(sink); }));
    Run();
    EXPECT_TRUE(sink_->description.has_value());
    if (!sink_->description.has_value()) {
      return nullptr;
    }
    for (const penumbra::StreamConfig& stream : sink_->description->streams) {
      EXPECT_TRUE(
          runner_->PostTask([raw = source.get(), id = stream.info.track_id] {
            raw->RequestSamples(1, id, 1000);
          }));
      Run();
    }
    return source;
  }

  static SeekPoint Resolve(const ProgressiveSource& source, int64_t millis,
                           FastSeekSnap snap = FastSeekSnap::kPrevious) {
    return source.ResolveSeek(penumbra::MediaTime::FromMilliseconds(millis),
                              SeekMode::kFast, snap);
  }

  static penumbra::MediaTime Millis(int64_t millis) {
    return penumbra::MediaTime::FromMilliseconds(millis);
  }

  static demux::test::MkvTrackSpec Video() {
    demux::test::MkvTrackSpec track;
    track.number = 1;
    track.codec = demux::test::MkvTestCodec::kVp9;
    track.default_duration_ns = 200000000;
    return track;
  }

  static demux::test::MkvTrackSpec Opus() {
    demux::test::MkvTrackSpec track;
    track.number = 2;
    track.codec = demux::test::MkvTestCodec::kOpus;
    track.codec_delay_ns = 6500000;
    track.seek_pre_roll_ns = 80000000;
    return track;
  }

  static demux::test::MkvFileSpec Webm(
      std::vector<demux::test::MkvTrackSpec> tracks, bool cues) {
    demux::test::MkvFileSpec spec;
    spec.duration = 3000;
    spec.tracks = std::move(tracks);
    size_t index = 0;
    for (size_t cluster = 0; cluster < 3; ++cluster) {
      demux::test::MkvClusterSpec item;
      item.timestamp = cluster * 1000;
      for (int16_t tick = 0; tick < 1000; tick += 200) {
        demux::test::MkvBlockSpec video;
        video.track = 1;
        video.relative_ticks = tick;
        video.key = tick == 0;
        video.frames = {demux::test::FrameBytes(1, index, 100 + index)};
        item.blocks.push_back(video);
        demux::test::MkvBlockSpec audio;
        audio.track = 2;
        audio.relative_ticks = tick;
        audio.frames = {demux::test::FrameBytes(2, index, 40)};
        audio.frames[0][0] = 0xF8;
        item.blocks.push_back(audio);
        ++index;
      }
      spec.clusters.push_back(item);
    }
    spec.cues = cues;
    return spec;
  }

  std::shared_ptr<RecordingSink> sink_;
};

TEST_F(ProgressiveSeekResolutionTest, ALateStartingFlvCountsFromPositionZero) {
  auto source = OpenBytes(Fixture("h264_aac_rebased.flv"));
  ASSERT_NE(source, nullptr);
  ASSERT_FALSE(sink_->error.has_value());
  const auto duration = sink_->description->duration;
  ASSERT_TRUE(duration.is_finite());
  EXPECT_GT(duration, Millis(1900));
  EXPECT_LT(duration, Millis(2200));
  ASSERT_TRUE(sink_->description->seekable_range.has_value());
  EXPECT_EQ(sink_->description->seekable_range->start,
            penumbra::MediaTime::Zero());
  EXPECT_EQ(sink_->description->seekable_range->end, duration);
  ASSERT_FALSE(sink_->key_times.empty());
  for (const auto& [track, keys] : sink_->key_times) {
    ASSERT_FALSE(keys.empty());
    EXPECT_LT(keys.front(), Millis(200));
    EXPECT_LT(keys.back(), duration);
  }
  const SeekPoint late = Resolve(*source, 1500);
  EXPECT_GT(late.presentation_time, Millis(800));
  EXPECT_LE(late.presentation_time, Millis(1500));
  sink_->first_sample.reset();
  const uint32_t video = sink_->description->streams.front().info.track_id;
  ASSERT_TRUE(runner_->PostTask(
      [raw = source.get(), target = late.presentation_time, video] {
        raw->Seek(2, target);
        raw->RequestSamples(2, video, 1);
      }));
  Run(200);
  ASSERT_TRUE(runner_->PostTask([raw = source.get()] { raw->Close(); }));
  Run();

  ASSERT_FALSE(sink_->error.has_value());
  ASSERT_TRUE(sink_->first_sample.has_value());
  EXPECT_TRUE(sink_->first_sample->key_frame);
  EXPECT_TRUE(sink_->first_sample->discontinuity);
  const auto pts = penumbra::ToMediaTime(sink_->first_sample->pts,
                                         penumbra::Rounding::kDown);
  ASSERT_TRUE(pts.has_value());
  EXPECT_GE(*pts, Millis(800));
  EXPECT_LE(*pts, Millis(1500));
}

TEST_F(ProgressiveSeekResolutionTest, ListsTheTracksAndPlaysTheFirstOfEach) {
  auto second = Opus();
  second.number = 3;
  auto spec = Webm({Video(), Opus(), second}, true);
  for (demux::test::MkvClusterSpec& cluster : spec.clusters) {
    demux::test::MkvBlockSpec block;
    block.track = 3;
    block.frames = {demux::test::FrameBytes(3, 0, 40)};
    block.frames[0][0] = 0xF8;
    cluster.blocks.push_back(block);
  }
  auto source = OpenBytes(demux::test::BuildMkv(spec).bytes);
  ASSERT_NE(source, nullptr);
  ASSERT_FALSE(sink_->error.has_value());

  const SourceDescription& description = *sink_->description;
  ASSERT_EQ(description.streams.size(), 2U);
  EXPECT_EQ(description.streams[0].info.track_id, 1U);
  EXPECT_EQ(description.streams[1].info.track_id, 2U);
  ASSERT_EQ(description.video_tracks.size(), 1U);
  EXPECT_EQ(description.video_tracks[0].id, "1");
  EXPECT_TRUE(description.video_tracks[0].selected);
  EXPECT_EQ(description.video_tracks[0].height, 90);
  EXPECT_FALSE(description.video_tracks[0].codec.empty());
  ASSERT_EQ(description.audio_tracks.size(), 2U);
  EXPECT_EQ(description.audio_tracks[0].id, "2");
  EXPECT_TRUE(description.audio_tracks[0].enabled);
  EXPECT_EQ(description.audio_tracks[0].kind,
            umbra::player::AudioTrackKind::kMain);
  EXPECT_EQ(description.audio_tracks[1].id, "3");
  EXPECT_FALSE(description.audio_tracks[1].enabled);
  EXPECT_EQ(description.audio_tracks[1].kind,
            umbra::player::AudioTrackKind::kAlternative);
  EXPECT_EQ(source->SelectedAudioTrackId(), "2");
  EXPECT_EQ(source->SelectedVideoTrackId(), "1");
  EXPECT_TRUE(source->SelectAudioTrack("2"));
  EXPECT_FALSE(source->SelectAudioTrack("3"));
  EXPECT_TRUE(source->SelectVideoTrack("1"));
  EXPECT_FALSE(source->SelectVideoTrack(""));

  ASSERT_TRUE(runner_->PostTask(
      [raw = source.get()] { raw->RequestSamples(1, 3, 1000); }));
  Run();
  EXPECT_EQ(sink_->delivered[1], 15U);
  EXPECT_EQ(sink_->delivered[2], 15U);
  EXPECT_EQ(sink_->delivered[3], 0U);
}

TEST_F(ProgressiveSeekResolutionTest,
       TransportStreamSeekProbesBeforeDeliveringVideo) {
  demux::test::SyntheticSpec spec;
  spec.frames = 360;
  spec.video_bytes = 19000;
  auto source = OpenBytes(
      demux::test::Flatten(demux::test::BuildSynthetic(spec).packets));
  ASSERT_NE(source, nullptr);
  ASSERT_FALSE(sink_->error.has_value());
  sink_->first_sample.reset();

  const auto target = Millis(9200);
  ASSERT_TRUE(
      runner_->PostTask([raw = source.get(), target, id = spec.video_pid] {
        raw->Seek(2, target);
        raw->RequestSamples(2, id, 1);
      }));
  Run(200);
  ASSERT_TRUE(runner_->PostTask([raw = source.get()] { raw->Close(); }));
  Run();

  ASSERT_FALSE(sink_->error.has_value());
  ASSERT_TRUE(sink_->first_sample.has_value());
  const auto& first = *sink_->first_sample;
  EXPECT_TRUE(first.key_frame);
  EXPECT_TRUE(first.discontinuity);
  EXPECT_NE(first.config_change, nullptr);
  EXPECT_EQ(sink_->unstated, 0U);
  const auto pts = penumbra::ToMediaTime(first.pts, penumbra::Rounding::kDown);
  ASSERT_TRUE(pts.has_value());
  EXPECT_LE(*pts, target);
  EXPECT_GE(*pts, target - penumbra::TimeDelta::FromSeconds(3));
}

TEST_F(ProgressiveSeekResolutionTest,
       ALateStartingTransportStreamStartsAtPositionZero) {
  demux::test::SyntheticSpec spec;
  spec.start = 9000000;
  spec.frames = 100;
  spec.video_bytes = 4000;
  auto source = OpenBytes(
      demux::test::Flatten(demux::test::BuildSynthetic(spec).packets));
  ASSERT_NE(source, nullptr);
  ASSERT_FALSE(sink_->error.has_value());
  const auto duration = sink_->description->duration;
  ASSERT_TRUE(duration.is_finite());
  EXPECT_GT(duration, Millis(3900));
  EXPECT_LT(duration, Millis(4200));
  ASSERT_TRUE(sink_->description->seekable_range.has_value());
  EXPECT_EQ(sink_->description->seekable_range->start,
            penumbra::MediaTime::Zero());
  EXPECT_EQ(sink_->description->seekable_range->end, duration);
  const auto& keys = sink_->key_times[spec.video_pid];
  ASSERT_FALSE(keys.empty());
  EXPECT_LT(keys.front(), Millis(100));
  EXPECT_LT(keys.back(), duration);
  ASSERT_TRUE(runner_->PostTask([raw = source.get()] { raw->Close(); }));
  Run();
}

TEST_F(ProgressiveSeekResolutionTest, ErrorObserverCanReleaseUnindexedSource) {
  auto source = OpenBytes(Fixture("abr_baseline_160x90.mp4"), false);
  ASSERT_NE(source, nullptr);
  sink_->on_source_error = [&source] { source.reset(); };
  ASSERT_TRUE(runner_->PostTask([&source] {
    source->Seek(2, penumbra::MediaTime::FromMilliseconds(200));
  }));
  Run();
  EXPECT_TRUE(sink_->error.has_value());
  EXPECT_EQ(source, nullptr);
}

TEST_F(ProgressiveSeekResolutionTest,
       PublishesTheLastSampleEndAsAnUnstatedDuration) {
  auto source = OpenBytes(Fixture("abr_baseline_160x90.mp4"));
  ASSERT_NE(source, nullptr);
  EXPECT_FALSE(sink_->description->duration.is_finite());
  EXPECT_FALSE(sink_->description->seekable_range.has_value());
  EXPECT_EQ(sink_->duration, Millis(8000));
  ASSERT_TRUE(sink_->seekable_range.has_value());
  EXPECT_EQ(sink_->seekable_range->start, Millis(0));
  EXPECT_EQ(sink_->seekable_range->end, Millis(8000));
}

TEST_F(ProgressiveSeekResolutionTest,
       ASourceThatCannotSeekGetsADurationButNoSeekableRange) {
  auto source = OpenBytes(Fixture("abr_baseline_160x90.mp4"), false);
  ASSERT_NE(source, nullptr);
  EXPECT_EQ(sink_->duration, Millis(8000));
  EXPECT_FALSE(sink_->seekable_range.has_value());
}

TEST_F(ProgressiveSeekResolutionTest,
       ADurationListenerCanCloseTheSourceAtTheEnd) {
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      Fixture("abr_baseline_160x90.mp4"), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  auto sink = std::make_shared<RecordingSink>();
  sink->on_duration_changed = [&source] { source->Close(); };
  ASSERT_TRUE(
      runner_->PostTask([raw = source.get(), sink] { raw->Open(sink); }));
  Run();
  ASSERT_TRUE(sink->description.has_value());
  const uint32_t id = sink->description->streams.front().info.track_id;
  ASSERT_TRUE(runner_->PostTask(
      [raw = source.get(), id] { raw->RequestSamples(1, id, 1000); }));
  Run();
  EXPECT_EQ(sink->duration, Millis(8000));
  EXPECT_EQ(sink->eos, 0U);
  EXPECT_FALSE(sink->seekable_range.has_value());
  EXPECT_FALSE(sink->error.has_value());
}

TEST_F(ProgressiveSeekResolutionTest, LeavesAStatedDurationAlone) {
  auto source = OpenBytes(Fixture("progressive_faststart.mp4"));
  ASSERT_NE(source, nullptr);
  EXPECT_TRUE(sink_->description->duration.is_finite());
  EXPECT_GT(sink_->eos, 0U);
  EXPECT_FALSE(sink_->duration.is_finite());
  EXPECT_FALSE(sink_->seekable_range.has_value());
}

TEST_F(ProgressiveSeekResolutionTest,
       SeeksAFragmentedFileWithoutAnIndexFromAKeyFrame) {
  auto source = OpenBytes(Fixture("abr_baseline_160x90.mp4"));
  ASSERT_NE(source, nullptr);
  const uint32_t id = sink_->description->streams.front().info.track_id;
  sink_->first_sample.reset();
  ASSERT_TRUE(runner_->PostTask([raw = source.get(), id] {
    raw->Seek(2, penumbra::MediaTime::FromMilliseconds(5000));
    raw->RequestSamples(2, id, 1);
  }));
  Run();

  ASSERT_FALSE(sink_->error.has_value());
  ASSERT_TRUE(sink_->first_sample.has_value());
  EXPECT_TRUE(sink_->first_sample->key_frame);
  const auto pts = penumbra::ToMediaTime(sink_->first_sample->pts,
                                         penumbra::Rounding::kDown);
  ASSERT_TRUE(pts.has_value());
  EXPECT_LE(*pts, Millis(5000));
  EXPECT_GE(*pts, Millis(3000));
}

class TransportStreamScanTest : public ProgressiveSeekResolutionTest {
 protected:
  void SetUp() override {
    spec_.start = 0;
    spec_.frames = 360;
    spec_.video_bytes = 19000;
    source_ = OpenBytes(
        demux::test::Flatten(demux::test::BuildSynthetic(spec_).packets));
    ASSERT_NE(source_, nullptr);
    for (size_t attempt = 0; attempt < 8 && sink_->eos < 2; ++attempt) {
      ASSERT_TRUE(runner_->PostTask([this] {
        source_->RequestSamples(1, spec_.video_pid, 1000);
        source_->RequestSamples(1, spec_.audio_pid, 1000);
      }));
      Run(200);
    }
    ASSERT_FALSE(sink_->error.has_value());
    keys_ = sink_->key_times[spec_.video_pid];
    ASSERT_GT(keys_.size(), 8U);
    samples_before_ = sink_->samples;
  }

  void TearDown() override {
    if (source_ != nullptr) {
      ASSERT_TRUE(runner_->PostTask([this] { source_->Close(); }));
      Run();
    }
  }

  void Scan(penumbra::MediaTime target, FastSeekSnap snap) {
    resolved_.reset();
    ASSERT_TRUE(runner_->PostTask([this, target, snap] {
      EXPECT_TRUE(source_->ResolveSeekByScanning(
          target, snap, [this](SeekPoint point) { resolved_ = point; }));
    }));
    Run(200);
  }

  demux::test::SyntheticSpec spec_;
  std::unique_ptr<ProgressiveSource> source_;
  std::vector<penumbra::MediaTime> keys_;
  std::optional<SeekPoint> resolved_;
  size_t samples_before_ = 0;
};

TEST_F(TransportStreamScanTest, ScansToTheLastKeyFrameBeforeTheTarget) {
  for (const size_t index : {size_t{3}, size_t{5}, size_t{8}}) {
    Scan(keys_[index] + penumbra::TimeDelta::FromMilliseconds(370),
         FastSeekSnap::kPrevious);
    ASSERT_TRUE(resolved_.has_value()) << index;
    EXPECT_EQ(resolved_->presentation_time, keys_[index]);
    EXPECT_EQ(resolved_->decode_time, keys_[index]);
  }
  EXPECT_FALSE(sink_->error.has_value());
}

TEST_F(TransportStreamScanTest, ScansToTheNearestKeyFrameOnEitherSide) {
  const int64_t gap = (keys_[5] - keys_[4]).InMicroseconds();
  Scan(keys_[4] + penumbra::TimeDelta::FromMicroseconds(gap / 4),
       FastSeekSnap::kNearest);
  ASSERT_TRUE(resolved_.has_value());
  EXPECT_EQ(resolved_->presentation_time, keys_[4]);
  Scan(keys_[4] + penumbra::TimeDelta::FromMicroseconds(gap * 3 / 4),
       FastSeekSnap::kNearest);
  ASSERT_TRUE(resolved_.has_value());
  EXPECT_EQ(resolved_->presentation_time, keys_[5]);
}

TEST_F(TransportStreamScanTest, ATargetOnAKeyFrameResolvesToThatKeyFrame) {
  for (const FastSeekSnap snap :
       {FastSeekSnap::kPrevious, FastSeekSnap::kNearest}) {
    Scan(keys_[6], snap);
    ASSERT_TRUE(resolved_.has_value());
    EXPECT_EQ(resolved_->presentation_time, keys_[6]);
  }
}

TEST_F(TransportStreamScanTest, ATargetAfterTheLastKeyFrameResolvesToIt) {
  const auto target = keys_.back() + penumbra::TimeDelta::FromMilliseconds(300);
  for (const FastSeekSnap snap :
       {FastSeekSnap::kPrevious, FastSeekSnap::kNearest}) {
    Scan(target, snap);
    ASSERT_TRUE(resolved_.has_value());
    EXPECT_EQ(resolved_->presentation_time, keys_.back());
  }
}

TEST_F(TransportStreamScanTest, ATargetAtTheStartResolvesToTheFirstKeyFrame) {
  Scan(keys_.front() + penumbra::TimeDelta::FromMilliseconds(100),
       FastSeekSnap::kPrevious);
  ASSERT_TRUE(resolved_.has_value());
  EXPECT_EQ(resolved_->presentation_time, keys_.front());
}

TEST_F(TransportStreamScanTest, OnlyNearestCanSnapForwardBeforeTheFirstKey) {
  const auto target = penumbra::MediaTime::Zero();
  ASSERT_GT(keys_.front(), target);
  Scan(target, FastSeekSnap::kPrevious);
  ASSERT_TRUE(resolved_.has_value());
  EXPECT_EQ(resolved_->presentation_time, target);
  Scan(target, FastSeekSnap::kNearest);
  ASSERT_TRUE(resolved_.has_value());
  EXPECT_EQ(resolved_->presentation_time, keys_.front());
}

TEST_F(TransportStreamScanTest, ScanningDeliversNoSamplesAndNoEndOfStream) {
  const size_t eos = sink_->eos;
  ASSERT_TRUE(runner_->PostTask([this] {
    EXPECT_TRUE(source_->ResolveSeekByScanning(
        keys_[7], FastSeekSnap::kPrevious,
        [this](SeekPoint point) { resolved_ = point; }));
    source_->RequestSamples(1, spec_.video_pid, 32);
  }));
  Run(200);
  ASSERT_TRUE(resolved_.has_value());
  ASSERT_TRUE(runner_->PostTask(
      [this] { source_->RequestSamples(1, spec_.video_pid, 32); }));
  Run(200);
  EXPECT_EQ(sink_->samples, samples_before_);
  EXPECT_EQ(sink_->eos, eos);
}

TEST_F(TransportStreamScanTest, AFailedProbeReadReportsASourceError) {
  source_data_->FailNext(absl::UnavailableError("test read failure"));
  Scan(keys_[4], FastSeekSnap::kPrevious);
  EXPECT_FALSE(resolved_.has_value());
  EXPECT_TRUE(sink_->error.has_value());
  EXPECT_TRUE(source_data_->Closed());
  EXPECT_EQ(sink_->samples, samples_before_);
}

TEST_F(TransportStreamScanTest, ASeekAfterAScanStillDeliversFromTheKeyFrame) {
  Scan(keys_[7] + penumbra::TimeDelta::FromMilliseconds(100),
       FastSeekSnap::kPrevious);
  ASSERT_TRUE(resolved_.has_value());
  sink_->first_sample.reset();
  const penumbra::MediaTime key = resolved_->decode_time;
  ASSERT_TRUE(runner_->PostTask([this, key] {
    source_->Seek(2, key);
    source_->RequestSamples(2, spec_.video_pid, 400);
  }));
  Run(200);
  ASSERT_FALSE(sink_->error.has_value());
  ASSERT_TRUE(sink_->first_sample.has_value());
  const auto pts =
      penumbra::ToMediaTime(sink_->first_sample->pts, penumbra::Rounding::kUp);
  ASSERT_TRUE(pts.has_value());
  EXPECT_LE(*pts, key);
  EXPECT_GE(sink_->samples, samples_before_ + 1);
  EXPECT_NE(sink_->first_sample->config_change, nullptr);
  EXPECT_EQ(sink_->unstated, 0U);
}

TEST_F(TransportStreamScanTest, ASeekCancelsAScanInFlight) {
  bool called = false;
  ASSERT_TRUE(runner_->PostTask([this, &called] {
    EXPECT_TRUE(source_->ResolveSeekByScanning(
        keys_[7], FastSeekSnap::kPrevious,
        [&called](SeekPoint) { called = true; }));
    source_->Seek(2, keys_[2]);
  }));
  Run(200);
  EXPECT_FALSE(called);
}

TEST_F(TransportStreamScanTest, ANewScanSupersedesTheEarlierOne) {
  bool first_called = false;
  std::optional<SeekPoint> second;
  ASSERT_TRUE(runner_->PostTask([this, &first_called, &second] {
    EXPECT_TRUE(source_->ResolveSeekByScanning(
        keys_[7], FastSeekSnap::kPrevious,
        [&first_called](SeekPoint) { first_called = true; }));
    EXPECT_TRUE(source_->ResolveSeekByScanning(
        keys_[4], FastSeekSnap::kPrevious,
        [&second](SeekPoint point) { second = point; }));
  }));
  Run(200);
  EXPECT_FALSE(first_called);
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(second->presentation_time, keys_[4]);
}

TEST_F(TransportStreamScanTest, ClosingTheSourceDropsAScanInFlight) {
  bool called = false;
  ASSERT_TRUE(runner_->PostTask([this, &called] {
    EXPECT_TRUE(source_->ResolveSeekByScanning(
        keys_[7], FastSeekSnap::kPrevious,
        [&called](SeekPoint) { called = true; }));
    source_->Close();
  }));
  Run(200);
  EXPECT_FALSE(called);
}

TEST_F(ProgressiveSeekResolutionTest, OnlyAScanningSeekMapIsScanned) {
  auto webm =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, true)).bytes);
  ASSERT_NE(webm, nullptr);
  EXPECT_FALSE(webm->ResolveSeekByScanning(
      Millis(1500), FastSeekSnap::kPrevious, [](SeekPoint) {}));
}

TEST_F(ProgressiveSeekResolutionTest,
       AVideoCueIsTheExactPositionDespitePreRoll) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, true)).bytes);
  ASSERT_NE(source, nullptr);

  const SeekPoint exact = Resolve(*source, 2000);
  EXPECT_EQ(exact.presentation_time, Millis(2000));
  EXPECT_EQ(exact.decode_time, Millis(2000));
  const SeekPoint inside = Resolve(*source, 2600);
  EXPECT_EQ(inside.presentation_time, Millis(2000));
  EXPECT_EQ(inside.decode_time, Millis(2000));
  const SeekPoint nearest = Resolve(*source, 1600, FastSeekSnap::kNearest);
  EXPECT_EQ(nearest.presentation_time, Millis(2000));
  EXPECT_EQ(nearest.decode_time, Millis(2000));
}

TEST_F(ProgressiveSeekResolutionTest, ARestartOfOneTrackIsRefused) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, true)).bytes);
  ASSERT_NE(source, nullptr);
  const size_t samples = sink_->samples;
  EXPECT_FALSE(source->RestartTrack(
      1, 1, {.earliest = Millis(1000), .latest = Millis(2000)}));
  EXPECT_FALSE(source->RestartTrack(
      1, 2, {.earliest = Millis(1000), .latest = Millis(2000)}));
  Run();
  EXPECT_EQ(sink_->samples, samples);
  EXPECT_FALSE(sink_->error.has_value());
}

TEST_F(ProgressiveSeekResolutionTest, AWebmWithoutCuesSeeksExactly) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, false)).bytes);
  ASSERT_NE(source, nullptr);

  for (const FastSeekSnap snap :
       {FastSeekSnap::kPrevious, FastSeekSnap::kNearest}) {
    const SeekPoint point = Resolve(*source, 1500, snap);
    EXPECT_EQ(point.presentation_time, Millis(1500));
    EXPECT_EQ(point.decode_time, Millis(1500));
  }
}

TEST_F(ProgressiveSeekResolutionTest, AWebmWithOnlyAudioCuesSeeksExactly) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Opus(), Video()}, true)).bytes);
  ASSERT_NE(source, nullptr);

  for (const FastSeekSnap snap :
       {FastSeekSnap::kPrevious, FastSeekSnap::kNearest}) {
    const SeekPoint point = Resolve(*source, 1500, snap);
    EXPECT_EQ(point.presentation_time, Millis(1500));
    EXPECT_EQ(point.decode_time, Millis(1500));
  }
}

TEST_F(ProgressiveSeekResolutionTest,
       EverySampleAfterASeekStatesTheConfigurationInEffect) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, true)).bytes);
  ASSERT_NE(source, nullptr);
  ASSERT_GT(sink_->samples, 0U);
  ASSERT_EQ(sink_->unstated, 0U);

  sink_->samples = 0;
  sink_->first_sample.reset();
  ASSERT_TRUE(runner_->PostTask([raw = source.get(), sink = sink_] {
    raw->Seek(2, Millis(2000));
    for (const penumbra::StreamConfig& stream : sink->description->streams) {
      raw->RequestSamples(2, stream.info.track_id, 1000);
    }
  }));
  Run(200);
  ASSERT_TRUE(runner_->PostTask([raw = source.get()] { raw->Close(); }));
  Run();

  ASSERT_FALSE(sink_->error.has_value());
  ASSERT_GT(sink_->samples, 0U);
  EXPECT_EQ(sink_->unstated, 0U);
  ASSERT_TRUE(sink_->first_sample.has_value());
  const auto& first = *sink_->first_sample;
  ASSERT_NE(first.config_change, nullptr);
  EXPECT_EQ(first.config_change->track_id, first.track_id);
  EXPECT_NE(first.config_change->codec, penumbra::CodecId::kUnknown);
}

TEST_F(ProgressiveSeekResolutionTest, AnAccurateSeekIsNeverSnapped) {
  auto source =
      OpenBytes(demux::test::BuildMkv(Webm({Video(), Opus()}, true)).bytes);
  ASSERT_NE(source, nullptr);

  const SeekPoint point = source->ResolveSeek(Millis(2600), SeekMode::kAccurate,
                                              FastSeekSnap::kNearest);
  EXPECT_EQ(point.presentation_time, Millis(2600));
  EXPECT_EQ(point.decode_time, Millis(2600));
}

demux::test::TrackSpec FragmentedVideo(size_t count) {
  demux::test::TrackSpec track;
  track.id = 1;
  track.timescale = 1000;
  track.codec = demux::test::TestCodec::kAvc;
  for (size_t index = 0; index < count; ++index) {
    demux::test::SampleSpec sample;
    sample.size = 200 + static_cast<uint32_t>(index);
    sample.duration = 500;
    sample.sync = index % 4 == 0;
    track.samples.push_back(sample);
  }
  return track;
}

TEST_F(ProgressiveSeekResolutionTest,
       AFragmentWithoutAnAccessPointIsNotSnappedTo) {
  demux::test::FragmentedSpec spec;
  spec.tracks = {FragmentedVideo(12)};
  spec.with_sidx = true;
  spec.fragments_without_sap = {1};
  auto source = OpenBytes(demux::test::BuildFragmented(spec).bytes);
  ASSERT_NE(source, nullptr);

  const SeekPoint previous = Resolve(*source, 2500);
  EXPECT_EQ(previous.presentation_time, Millis(0));
  EXPECT_EQ(previous.decode_time, Millis(0));
  const SeekPoint verified = Resolve(*source, 4500);
  EXPECT_EQ(verified.presentation_time, Millis(4000));
  const SeekPoint nearest = Resolve(*source, 2500, FastSeekSnap::kNearest);
  EXPECT_EQ(nearest.presentation_time, Millis(4000));
}

TEST_F(ProgressiveSeekResolutionTest,
       AFragmentedFileWithNoAccessPointSeeksExactly) {
  demux::test::FragmentedSpec spec;
  spec.tracks = {FragmentedVideo(12)};
  spec.with_sidx = true;
  spec.fragments_without_sap = {0, 1, 2};
  auto source = OpenBytes(demux::test::BuildFragmented(spec).bytes);
  ASSERT_NE(source, nullptr);

  const SeekPoint point = Resolve(*source, 2500, FastSeekSnap::kNearest);
  EXPECT_EQ(point.presentation_time, Millis(2500));
  EXPECT_EQ(point.decode_time, Millis(2500));
}

TEST_F(ProgressiveSeekResolutionTest, APrimingEditNeverMovesASeekBeforeZero) {
  demux::test::ProgressiveSpec spec;
  spec.movie_timescale = 44100;
  demux::test::TrackSpec audio;
  audio.id = 2;
  audio.timescale = 44100;
  audio.codec = demux::test::TestCodec::kAac;
  for (size_t index = 0; index < 40; ++index) {
    demux::test::SampleSpec sample;
    sample.size = 120;
    sample.duration = 1024;
    audio.samples.push_back(sample);
  }
  audio.edits = {demux::test::MakeEdit(8704, 1024)};
  spec.tracks = {audio};
  auto source = OpenBytes(demux::test::BuildProgressive(spec).Flatten());
  ASSERT_NE(source, nullptr);

  for (const FastSeekSnap snap :
       {FastSeekSnap::kPrevious, FastSeekSnap::kNearest}) {
    const SeekPoint start =
        source->ResolveSeek(penumbra::MediaTime::Zero(), SeekMode::kFast, snap);
    EXPECT_EQ(start.presentation_time, penumbra::MediaTime::Zero());
    EXPECT_EQ(start.decode_time, penumbra::MediaTime::Zero());
    const SeekPoint later = Resolve(*source, 100, snap);
    EXPECT_GE(later.presentation_time, penumbra::MediaTime::Zero());
    EXPECT_LE(later.decode_time, later.presentation_time);
  }
}

class ProgressivePortFactory final : public penumbra::PlayerFactory {
 public:
  explicit ProgressivePortFactory(
      std::shared_ptr<penumbra::ControlTaskRunner> runner)
      : port_(std::move(runner)) {}

  absl::StatusOr<penumbra::PortLimits> GetLimits() const override {
    return port_.GetLimits();
  }

  absl::StatusOr<std::unique_ptr<penumbra::Player>> CreatePlayer(
      penumbra::PlayerConfig config,
      std::shared_ptr<penumbra::PlayerCallbacks> callbacks) override {
    for (auto& stream : config.streams) {
      if (stream.info.type() == penumbra::StreamType::kAudio) {
        auto& audio = std::get<penumbra::AudioInfo>(stream.info.format);
        audio.channel_count = 2;
        audio.sample_format = penumbra::SampleFormat::kF32;
      }
    }
    return port_.CreatePlayer(std::move(config), std::move(callbacks));
  }

  penumbra::test::FakePlayer* Player() { return port_.LatestPlayer(); }

 private:
  penumbra::test::FakePort port_;
};

class ProgressivePlaybackTest : public ProgressiveSourceTest {
 protected:
  ProgressivePlaybackTest()
      : control_(std::make_shared<penumbra::test::RunnerAdapter>(runner_)),
        factory_(control_) {}

  void TearDown() override {
    EXPECT_TRUE(
        control_->PostTask([this] { machine_.reset(); }, absl::ZeroDuration())
            .ok());
    environment_.RunUntilIdle();
  }

  void PlayAndCount(std::string name, int video_count, int audio_count,
                    bool seekable = true);

  std::shared_ptr<penumbra::ControlTaskRunner> control_;
  ProgressivePortFactory factory_;
  std::unique_ptr<PlaybackStateMachine> machine_;
};

void ProgressivePlaybackTest::PlayAndCount(std::string name, int video_count,
                                           int audio_count, bool seekable) {
  const auto bytes = Fixture(std::move(name));
  ASSERT_FALSE(bytes.empty());
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      bytes, seekable, seekable, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  ASSERT_TRUE(control_
                  ->PostTask(
                      [this, &source] {
                        machine_ = std::make_unique<PlaybackStateMachine>(
                            factory_, control_, PlaybackStateMachine::Config{});
                        machine_->SetPreload(player::Preload::kAuto);
                        machine_->Load([&source] { return std::move(source); });
                      },
                      absl::ZeroDuration())
                  .ok());
  Run();
  ASSERT_NE(factory_.Player(), nullptr);
  ASSERT_FALSE(machine_->GetError().has_value());
  const auto& streams = machine_->GetSourceDescription().streams;
  const auto video = std::ranges::find_if(streams, [](const auto& stream) {
    return stream.info.type() == penumbra::StreamType::kVideo;
  });
  const auto audio = std::ranges::find_if(streams, [](const auto& stream) {
    return stream.info.type() == penumbra::StreamType::kAudio;
  });
  ASSERT_EQ(video != streams.end(), video_count != 0);
  ASSERT_EQ(audio != streams.end(), audio_count != 0);
  size_t written = 0;
  for (size_t i = 0; i < 200; ++i) {
    ASSERT_TRUE(
        control_
            ->PostTask(
                [this, &streams] {
                  for (const auto& stream : streams) {
                    const size_t count =
                        stream.info.type() == penumbra::StreamType::kVideo ? 8
                                                                           : 16;
                    const auto status = factory_.Player()->RequestData(
                        stream.info.track_id, count);
                    EXPECT_TRUE(status.ok() ||
                                status.code() ==
                                    absl::StatusCode::kFailedPrecondition);
                  }
                },
                absl::ZeroDuration())
            .ok());
    Run();
    ASSERT_NE(factory_.Player(), nullptr);
    ASSERT_FALSE(machine_->GetError().has_value());
    const size_t now = factory_.Player()->Samples().size();
    if (machine_->GetNetworkState() == NetworkState::kIdle && now == written) {
      break;
    }
    written = now;
  }
  const auto& samples = factory_.Player()->Samples();
  if (video != streams.end()) {
    EXPECT_EQ(std::ranges::count_if(samples,
                                    [video](const auto& sample) {
                                      return sample.track_id ==
                                             video->info.track_id;
                                    }),
              video_count);
  }
  if (audio != streams.end()) {
    EXPECT_EQ(std::ranges::count_if(samples,
                                    [audio](const auto& sample) {
                                      return sample.track_id ==
                                             audio->info.track_id;
                                    }),
              audio_count);
  }
  EXPECT_EQ(machine_->GetNetworkState(), NetworkState::kIdle);
}

TEST_F(ProgressivePlaybackTest, ATruncatedSourceEndsInAnErrorAndNeverStalls) {
  std::vector<uint8_t> bytes = Fixture("progressive_faststart.mp4");
  ASSERT_FALSE(bytes.empty());
  bytes.resize(bytes.size() / 2);
  source_data_ = std::make_shared<source::test::FakeDataSource>(
      std::move(bytes), true, true, runner_);
  auto created = ProgressiveSource::Create(source_data_, runner_, redactor_);
  ASSERT_TRUE(created.ok());
  auto source = std::move(*created);
  ASSERT_TRUE(control_
                  ->PostTask(
                      [this, &source] {
                        machine_ = std::make_unique<PlaybackStateMachine>(
                            factory_, control_, PlaybackStateMachine::Config{});
                        machine_->SetPreload(player::Preload::kAuto);
                        machine_->Load([&source] { return std::move(source); });
                      },
                      absl::ZeroDuration())
                  .ok());
  Run();
  for (size_t i = 0; i < 200 && !machine_->GetError().has_value(); ++i) {
    ASSERT_NE(factory_.Player(), nullptr);
    ASSERT_TRUE(control_
                    ->PostTask(
                        [this] {
                          for (const auto& stream :
                               machine_->GetSourceDescription().streams) {
                            static_cast<void>(factory_.Player()->RequestData(
                                stream.info.track_id, 16));
                          }
                        },
                        absl::ZeroDuration())
                    .ok());
    Run();
  }
  ASSERT_TRUE(machine_->GetError().has_value());
  EXPECT_EQ(machine_->GetError()->code, MediaErrorCode::kDecode);
  EXPECT_EQ(machine_->GetError()->detail.code, base::ErrorCode::kMediaCorrupt);
  EXPECT_EQ(machine_->GetError()->detail.severity, base::ErrorSeverity::kFatal);
  EXPECT_EQ(machine_->GetState(), PlaybackState::kError);
}

TEST_F(ProgressivePlaybackTest, DeliversEveryFaststartSampleToPort) {
  PlayAndCount("progressive_faststart.mp4", 50, 88);
}

TEST_F(ProgressivePlaybackTest,
       AnUnindexedFragmentedFileGainsADurationAndSeeksBackToTheStart) {
  PlayAndCount("abr_baseline_160x90.mp4", 200, 0);
  ASSERT_TRUE(control_
                  ->PostTask(
                      [this] {
                        EXPECT_EQ(machine_->GetDuration(),
                                  penumbra::MediaTime::FromMilliseconds(8000));
                        EXPECT_TRUE(
                            machine_->Seek(penumbra::MediaTime::Zero()).ok());
                      },
                      absl::ZeroDuration())
                  .ok());
  Run();
  EXPECT_FALSE(machine_->GetError().has_value());
}

TEST_F(ProgressivePlaybackTest, DeliversEveryTrailingMoovSampleToPort) {
  PlayAndCount("progressive_moov_end.mp4", 50, 88);
}

TEST_F(ProgressivePlaybackTest, DeliversEveryWebmSampleToPort) {
  PlayAndCount("webm_vp8_vorbis.webm", 50, 88);
}

TEST_F(ProgressivePlaybackTest, DeliversEveryTransportStreamSampleToPort) {
  PlayAndCount("h264_aac.ts", 50, 95);
}

TEST_F(ProgressivePlaybackTest, DeliversEveryMp3SampleToPort) {
  PlayAndCount("packed_mp3.mp3", 0, 13);
}

TEST_F(ProgressivePlaybackTest, DeliversEveryFlvSampleToPort) {
  PlayAndCount("h264_aac.flv", 10, 48);
}

TEST_F(ProgressivePlaybackTest,
       DeliversEveryFlvSampleFromAStreamThatCannotSeek) {
  PlayAndCount("h264_aac.flv", 10, 48, false);
}

}
}
