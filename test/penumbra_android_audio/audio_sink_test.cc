#include "penumbra/android/audio_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "fake_audio.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/audio_ring.h"

namespace penumbra::android {
namespace {

constexpr int32_t kRate = 48'000;
constexpr int64_t kChunk = 480;
constexpr int64_t kSilenceTarget = 4 * kChunk;

AudioInfo Stereo() {
  return AudioInfo{.sample_rate = kRate,
                   .channel_count = 2,
                   .channel_mask = 0,
                   .sample_format = SampleFormat::kF32};
}

std::vector<float> Audible(const std::vector<float>& samples) {
  std::vector<float> audible;
  std::ranges::copy_if(samples, std::back_inserter(audible),
                       [](float value) { return value != 0.0F; });
  return audible;
}

std::vector<float> Counting(int64_t first, int64_t last) {
  std::vector<float> values;
  for (int64_t value = first; value <= last; ++value) {
    values.push_back(static_cast<float>(value));
  }
  return values;
}

int64_t Microseconds(int64_t frames) { return frames * 1'000'000 / kRate; }

class AudioSinkTest : public testing::Test {
 protected:
  AudioSinkTest()
      : script_(std::make_shared<TrackScript>()),
        pacer_(std::make_shared<PacerState>()),
        source_(std::make_shared<CountingSource>(2)),
        sink_(std::make_shared<FakeTrackPlatform>(script_),
              std::make_unique<ManualPacer>(pacer_)) {}

  TrackRecord& Track() { return *script_->tracks.back(); }

  void Consume(int64_t frames) {
    Track().head += static_cast<uint32_t>(frames);
  }

  int64_t LatencyMicros() {
    const auto latency = sink_.GetOutputLatency();
    EXPECT_TRUE(latency.ok());
    return latency.ok() && latency->is_finite() ? latency->InMicroseconds()
                                                : -1;
  }

  std::shared_ptr<TrackScript> script_;
  std::shared_ptr<PacerState> pacer_;
  std::shared_ptr<CountingSource> source_;
  AndroidAudioSink sink_;
};

TEST_F(AudioSinkTest, RejectsWhatItCannotPlay) {
  AudioInfo format = Stereo();
  format.sample_format = SampleFormat::kS16;
  EXPECT_EQ(sink_.Start(format, source_).code(),
            absl::StatusCode::kUnimplemented);
  format = Stereo();
  format.channel_count = 9;
  EXPECT_EQ(sink_.Start(format, source_).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(sink_.Start(Stereo(), nullptr).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(script_->tracks.empty());
  EXPECT_EQ(sink_.Flush().code(), absl::StatusCode::kFailedPrecondition);
}

TEST_F(AudioSinkTest, ReportsAFailureToOpenTheTrack) {
  script_->refuse_create = true;
  EXPECT_EQ(sink_.Start(Stereo(), source_).code(),
            absl::StatusCode::kUnavailable);
  EXPECT_FALSE(pacer_->running);
}

TEST_F(AudioSinkTest, StartsOnceWithOnlyAShortRunOfSilence) {
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  EXPECT_TRUE(Track().playing);
  EXPECT_EQ(Track().frames_at_play, kSilenceTarget);
  EXPECT_TRUE(Audible(Track().samples).empty());
  EXPECT_EQ(sink_.GetOutputLatency()->is_finite(), false);
  EXPECT_EQ(sink_.Start(Stereo(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(sink_.OutputLatencyIncludesQueue());
}

TEST_F(AudioSinkTest, FillsTheBufferWithSourceFramesInOrder) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  EXPECT_EQ(Track().written, script_->buffer_frames);
  EXPECT_EQ(Track().samples, Counting(1, int64_t{2} * script_->buffer_frames));
  Consume(kChunk);
  pacer_->Run();
  EXPECT_EQ(Track().written, script_->buffer_frames + kChunk);
  EXPECT_EQ(Track().samples,
            Counting(1, 2 * (script_->buffer_frames + kChunk)));
}

TEST_F(AudioSinkTest, KeepsOrderAcrossPartialWrites) {
  script_->max_write_frames = 100;
  source_->Offer(1'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  EXPECT_EQ(Audible(Track().samples), Counting(1, 2'000));
}

TEST_F(AudioSinkTest, ResumesAfterSilenceWithoutAWholeBufferOfDelay) {
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(kSilenceTarget);
  pacer_->Run();
  EXPECT_EQ(Track().written, 2 * kSilenceTarget);
  source_->Offer(kChunk);
  Consume(kChunk);
  pacer_->Run();
  EXPECT_EQ(LatencyMicros(), Microseconds(kSilenceTarget - kChunk));
}

TEST_F(AudioSinkTest, FillsTheBufferSoThatAShortClipStartsTheTrack) {
  script_->buffer_frames = 4'800 + 100;
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  source_->Offer(kChunk);
  for (int tick = 0; tick < 20; ++tick) {
    pacer_->Run();
  }
  EXPECT_EQ(Track().written, kSilenceTarget + kChunk);
  pacer_->Run();
  EXPECT_EQ(Track().written, script_->buffer_frames);
  EXPECT_EQ(Audible(Track().samples), Counting(1, 2 * kChunk));
}

TEST_F(AudioSinkTest, StaysShortOfFullWhileNothingWasEverPlayed) {
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  for (int tick = 0; tick < 40; ++tick) {
    pacer_->Run();
  }
  EXPECT_EQ(Track().written, kSilenceTarget);
}

TEST_F(AudioSinkTest, MeasuresLatencyFromTheHeadBeforeTheFirstTimestamp) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(kChunk);
  pacer_->Run();
  EXPECT_EQ(LatencyMicros(), Microseconds(script_->buffer_frames - kChunk));
}

TEST_F(AudioSinkTest, ExtrapolatesLatencyFromTheTimestamp) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(2'000);
  script_->now_ns = 1'020'000'000;
  Track().stamp =
      AudioTrackTimestamp{.frames = 20, .nanoseconds = 1'000'000'000};
  pacer_->Run();
  const int64_t presented = 20 + 960;
  EXPECT_EQ(Track().written, script_->buffer_frames + 2'000);
  EXPECT_EQ(LatencyMicros(),
            Microseconds(script_->buffer_frames + (4 * kChunk) - presented));
}

TEST_F(AudioSinkTest, KeepsTheLastTimestampWhenNoneIsReported) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(kChunk);
  Track().stamp = AudioTrackTimestamp{.frames = 100, .nanoseconds = 0};
  pacer_->Run();
  const int64_t first = LatencyMicros();
  Track().stamp.reset();
  Consume(kChunk);
  pacer_->Run();
  EXPECT_EQ(LatencyMicros(), first + Microseconds(kChunk));
}

TEST_F(AudioSinkTest, FollowsAHeadThatWraps) {
  script_->initial_head = std::numeric_limits<uint32_t>::max() - 100;
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(kChunk);
  EXPECT_LT(Track().head, kChunk);
  pacer_->Run();
  EXPECT_EQ(Track().written, script_->buffer_frames + kChunk);
  EXPECT_EQ(LatencyMicros(), Microseconds(script_->buffer_frames - kChunk));
}

TEST_F(AudioSinkTest, ReopensOnARouteChangeAndReplaysWhatWasNotPlayed) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(1'000);
  pacer_->Run();
  const std::shared_ptr<TrackRecord> first = script_->tracks.back();
  Track().route_changed = true;
  pacer_->Run();
  pacer_->Run();
  ASSERT_EQ(script_->tracks.size(), 2U);
  EXPECT_TRUE(first->released);
  EXPECT_TRUE(Track().playing);
  EXPECT_EQ(sink_.Reopens(), 1);
  EXPECT_EQ(
      Track().samples,
      Counting((2 * 1'000) + 1, (int64_t{2} * 1'000) + (2 * Track().written)));
}

TEST_F(AudioSinkTest, ReopensADeadTrackWithoutSkippingFrames) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Consume(1'000);
  pacer_->Run();
  Track().dead = true;
  Consume(kChunk);
  pacer_->Run();
  EXPECT_EQ(pacer_->delay, TimeDelta::FromMilliseconds(100));
  pacer_->Run();
  ASSERT_EQ(script_->tracks.size(), 2U);
  EXPECT_EQ(sink_.Reopens(), 1);
  ASSERT_FALSE(Track().samples.empty());
  EXPECT_EQ(Track().samples.front(), (2 * (1'000 + kChunk)) + 1);
  EXPECT_EQ(Track().samples,
            Counting(static_cast<int64_t>(Track().samples.front()),
                     static_cast<int64_t>(Track().samples.back())));
}

TEST_F(AudioSinkTest, KeepsUnplayedFramesWhileNoOutputCanBeOpened) {
  source_->Offer(100'000);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Track().route_changed = true;
  script_->refuse_create = true;
  pacer_->Run();
  pacer_->Run();
  EXPECT_EQ(pacer_->delay, TimeDelta::FromMilliseconds(100));
  EXPECT_FALSE(sink_.GetOutputLatency()->is_finite());
  script_->refuse_create = false;
  pacer_->Run();
  ASSERT_EQ(script_->tracks.size(), 2U);
  EXPECT_EQ(Track().samples, Counting(1, 2 * Track().written));
}

TEST_F(AudioSinkTest, FlushDropsWhatWasQueued) {
  source_->Offer(int64_t{2} * 4'800);
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  const std::shared_ptr<TrackRecord> first = script_->tracks.back();
  ASSERT_TRUE(sink_.Flush().ok());
  EXPECT_TRUE(first->released);
  EXPECT_FALSE(sink_.GetOutputLatency()->is_finite());
  pacer_->Run();
  ASSERT_EQ(script_->tracks.size(), 2U);
  EXPECT_EQ(Track().samples.front(), (2 * 4'800) + 1);
  EXPECT_EQ(sink_.Reopens(), 0);
}

TEST_F(AudioSinkTest, CountsUnderrunsAcrossTracks) {
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  Track().underruns = 2;
  pacer_->Run();
  EXPECT_EQ(sink_.GetUnderrunCount(), std::optional<uint64_t>(2));
  Track().route_changed = true;
  pacer_->Run();
  pacer_->Run();
  Track().underruns = 3;
  pacer_->Run();
  EXPECT_EQ(sink_.GetUnderrunCount(), std::optional<uint64_t>(5));
}

TEST_F(AudioSinkTest, StopReleasesTheTrackAndEndsTheSink) {
  ASSERT_TRUE(sink_.Start(Stereo(), source_).ok());
  ASSERT_TRUE(sink_.Stop().ok());
  EXPECT_TRUE(Track().released);
  EXPECT_FALSE(pacer_->running);
  EXPECT_EQ(source_.use_count(), 1);
  EXPECT_TRUE(sink_.Stop().ok());
  EXPECT_EQ(sink_.Start(Stereo(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(AudioSinkTest, RefusesToStartAfterAnEarlierStop) {
  ASSERT_TRUE(sink_.Stop().ok());
  EXPECT_EQ(sink_.Start(Stereo(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(script_->tracks.empty());
  EXPECT_FALSE(pacer_->running);
}

TEST_F(AudioSinkTest, PlaysTheReferencePlayersAudioRing) {
  auto ring = std::make_shared<AudioRing>(2, kRate, kRate, false,
                                          [] { return int64_t{0}; });
  std::vector<float> samples(size_t{2} * 960, 0.5F);
  ASSERT_EQ(ring->Push(samples, MediaTime::FromMicroseconds(1'000'000),
                       20'000.0 / 960, 0, false),
            960U);
  ring->SetPaused(false);
  ASSERT_TRUE(sink_.Start(Stereo(), ring).ok());
  EXPECT_EQ(Audible(Track().samples).size(), samples.size());
  EXPECT_EQ(ring->BufferedFrames(), 0U);
}

}
}
