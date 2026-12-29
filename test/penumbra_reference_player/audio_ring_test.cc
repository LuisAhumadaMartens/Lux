#include "penumbra/reference_player/audio_ring.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/evidence.h"
#include "penumbra/interface/media_time.h"

namespace penumbra {
namespace {

constexpr int32_t kRate = 48000;
constexpr size_t kChannels = 2;

class FakeClock {
 public:
  [[nodiscard]] int64_t Now() const { return now_us.load(); }
  std::atomic<int64_t> now_us{0};
};

std::vector<float> Ramp(size_t frames, float first = 1.0F) {
  std::vector<float> samples(frames * kChannels);
  for (size_t index = 0; index < samples.size(); ++index) {
    samples[index] = first + static_cast<float>(index);
  }
  return samples;
}

std::vector<float> ReadFrames(AudioRing& ring, size_t frames,
                              size_t* returned_frames = nullptr) {
  std::vector<float> samples(frames * kChannels, -1.0F);
  std::vector<uint8_t> bytes(samples.size() * sizeof(float));
  const size_t read = ring.Read(bytes);
  EXPECT_EQ(read % (kChannels * sizeof(float)), 0U);
  std::memcpy(samples.data(), bytes.data(), read);
  if (returned_frames != nullptr) {
    *returned_frames = read / (kChannels * sizeof(float));
  }
  return samples;
}

class RingRecorder final : public EvidenceRecorder {
 public:
  void Record(const EvidenceRecord& record) noexcept override {
    const std::scoped_lock lock(mutex_);
    records_.push_back(record);
  }

  [[nodiscard]] int64_t NowNs() const noexcept override { return 0; }

  [[nodiscard]] std::vector<EvidenceRecord> Records() const {
    const std::scoped_lock lock(mutex_);
    return records_;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<EvidenceRecord> records_;
};

class AudioRingTest : public testing::Test {
 protected:
  AudioRing MakeRing(size_t capacity_frames = 48000, bool paused = false) {
    return {kChannels, capacity_frames, kRate, paused,
            [this] { return clock_.Now(); }};
  }

  AudioRing MakeRecordingRing(size_t capacity_frames = 48000,
                              bool paused = false) {
    return {kChannels,
            capacity_frames,
            kRate,
            paused,
            [this] { return clock_.Now(); },
            AudioRecording{.recorder = recorder_, .track_id = kTrack}};
  }

  static constexpr uint32_t kTrack = 8;
  static constexpr double kPerFrame = 1e6 / kRate;

  FakeClock clock_;
  std::shared_ptr<RingRecorder> recorder_ = std::make_shared<RingRecorder>();
};

TEST_F(AudioRingTest, ReturnsPushedSamplesInOrder) {
  AudioRing ring = MakeRing();
  const std::vector<float> first = Ramp(100, 1.0F);
  const std::vector<float> second = Ramp(60, 1000.0F);
  EXPECT_EQ(ring.Push(first, MediaTime::Zero(), 1e6 / kRate), 100U);
  EXPECT_EQ(ring.Push(second, MediaTime::FromSeconds(1), 1e6 / kRate), 60U);
  EXPECT_EQ(ring.BufferedFrames(), 160U);
  size_t frames = 0;
  const std::vector<float> out = ReadFrames(ring, 160, &frames);
  ASSERT_EQ(frames, 160U);
  EXPECT_EQ(std::vector<float>(out.begin(), out.begin() + 200), first);
  EXPECT_EQ(std::vector<float>(out.begin() + 200, out.end()), second);
  EXPECT_EQ(ring.BufferedFrames(), 0U);
}

TEST_F(AudioRingTest, IgnoresTrailingPartialFramesOnPushAndRead) {
  AudioRing ring = MakeRing();
  std::vector<float> samples = Ramp(10);
  samples.push_back(99.0F);
  EXPECT_EQ(ring.Push(samples, MediaTime::Zero(), 20.0), 10U);
  std::vector<uint8_t> bytes((5 * kChannels * sizeof(float)) + 3);
  EXPECT_EQ(ring.Read(bytes), 5 * kChannels * sizeof(float));
  EXPECT_EQ(ring.BufferedFrames(), 5U);
}

TEST_F(AudioRingTest, ReportsTheMediaTimeOfTheFirstFrameHandedOver) {
  AudioRing ring = MakeRing();
  const double per_frame = 1e6 / kRate;
  ring.Push(Ramp(480), MediaTime::FromSeconds(2), per_frame);
  ring.Push(Ramp(480), MediaTime::FromSeconds(10), per_frame);

  clock_.now_us = 5000;
  ReadFrames(ring, 240);
  AudioReadRecord record = ring.LatestRead();
  EXPECT_EQ(record.sequence, 1U);
  EXPECT_EQ(record.media_time, MediaTime::FromSeconds(2));
  EXPECT_EQ(record.frames, 240);
  EXPECT_EQ(record.observed_at_us, 5000);

  clock_.now_us = 15000;
  ReadFrames(ring, 240);
  record = ring.LatestRead();
  EXPECT_EQ(record.sequence, 2U);
  EXPECT_EQ(record.media_time, MediaTime::FromMilliseconds(2005));
  EXPECT_EQ(record.observed_at_us, 15000);

  clock_.now_us = 25000;
  ReadFrames(ring, 480);
  record = ring.LatestRead();
  EXPECT_EQ(record.sequence, 3U);
  EXPECT_EQ(record.media_time, MediaTime::FromSeconds(10));
}

TEST_F(AudioRingTest, MapsFramesWithTheSegmentRate) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(480), MediaTime::Zero(), 2.0 * 1e6 / kRate);
  ReadFrames(ring, 240);
  ReadFrames(ring, 240);
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromMilliseconds(10));
}

TEST_F(AudioRingTest, ReportsTheMediaRateOfTheFramesHandedOver) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(480), MediaTime::Zero(), 2.0 * 1e6 / kRate);
  ring.Push(Ramp(480), MediaTime::FromSeconds(1), 0.5 * 1e6 / kRate);
  ReadFrames(ring, 480);
  EXPECT_NEAR(ring.LatestRead().media_rate, 2.0, 1e-9);
  ReadFrames(ring, 480);
  EXPECT_NEAR(ring.LatestRead().media_rate, 0.5, 1e-9);
}

TEST_F(AudioRingTest, DatesARateChangeInsideOneRead) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(480), MediaTime::Zero(), 1e6 / kRate);
  ring.Push(Ramp(240), MediaTime::FromMilliseconds(10), 0.5 * 1e6 / kRate);
  ring.Push(Ramp(240), MediaTime::FromMicroseconds(12500), 0.5 * 1e6 / kRate);
  clock_.now_us = 40000;
  ReadFrames(ring, 960);
  const AudioReadRecord record = ring.LatestRead();
  EXPECT_NEAR(record.media_rate, 0.5, 1e-9);
  EXPECT_EQ(record.rate_change_at_us, 50000);
  EXPECT_EQ(record.observed_at_us, 40000);
  EXPECT_EQ(record.media_time, MediaTime::FromMilliseconds(5));
  EXPECT_EQ(record.frames, 960);
}

TEST_F(AudioRingTest, DatesARateChangeAtTheReadWhenNoneFallsInside) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(480), MediaTime::Zero(), 1e6 / kRate);
  ring.Push(Ramp(480), MediaTime::FromMilliseconds(10), 1e6 / kRate);
  clock_.now_us = 40000;
  ReadFrames(ring, 960);
  const AudioReadRecord record = ring.LatestRead();
  EXPECT_NEAR(record.media_rate, 1.0, 1e-9);
  EXPECT_EQ(record.rate_change_at_us, 40000);
  EXPECT_EQ(record.media_time, MediaTime::Zero());
}

TEST_F(AudioRingTest, ReportsAnUnknownMediaRateForUnscaledSegments) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(100), MediaTime::Zero(), 0.0);
  ReadFrames(ring, 50);
  EXPECT_EQ(ring.LatestRead().media_rate, 0.0);
}

TEST_F(AudioRingTest, ReportsUnknownMediaTimeForUntimedAudio) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(100), MediaTime::Unknown(), 20.0);
  ReadFrames(ring, 50);
  EXPECT_EQ(ring.LatestRead().sequence, 1U);
  EXPECT_FALSE(ring.LatestRead().media_time.is_finite());
}

TEST_F(AudioRingTest, FlagsStarvationOnlyWhenTheDeviceReadsMoreThanAvailable) {
  AudioRing ring = MakeRing();
  EXPECT_FALSE(ring.Starved());
  EXPECT_EQ(ring.ReadCalls(), 0U);
  size_t frames = 0;
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 0U);
  EXPECT_TRUE(ring.Starved());
  EXPECT_EQ(ring.ReadCalls(), 1U);
  EXPECT_EQ(ring.LatestRead().sequence, 0U);

  ring.Push(Ramp(100), MediaTime::Zero(), 20.0);
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 100U);
  EXPECT_FALSE(ring.Starved());

  ring.Push(Ramp(50), MediaTime::FromSeconds(1), 20.0);
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 50U);
  EXPECT_TRUE(ring.Starved());
  EXPECT_EQ(ring.LatestRead().sequence, 2U);
}

TEST_F(AudioRingTest, ClearDiscardsBufferedAudioAndStartsANewSegment) {
  AudioRing ring = MakeRing();
  ring.Push(Ramp(1000), MediaTime::FromSeconds(5), 20.0);
  ReadFrames(ring, 100);
  ring.Clear();
  EXPECT_EQ(ring.BufferedFrames(), 0U);
  size_t frames = 0;
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 0U);

  ring.Push(Ramp(100), MediaTime::FromSeconds(9), 20.0);
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 100U);
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromSeconds(9));
}

TEST_F(AudioRingTest, AFlushOrdersAFinishedReadBeforeTheReuseOfItsSlots) {
  constexpr size_t kCapacity = 256;
  AudioRing ring = MakeRing(kCapacity);
  ASSERT_EQ(ring.Push(Ramp(kCapacity), MediaTime::Zero(), kPerFrame),
            kCapacity);
  std::atomic<bool> read{false};
  std::thread reader([&] {
    ReadFrames(ring, kCapacity);
    read.store(true, std::memory_order_relaxed);
  });
  while (!read.load(std::memory_order_relaxed)) {
    std::this_thread::yield();
  }
  ring.Clear();
  EXPECT_EQ(ring.Push(Ramp(kCapacity, 1000.0F), MediaTime::Zero(), kPerFrame),
            kCapacity);
  reader.join();
  EXPECT_EQ(ReadFrames(ring, kCapacity), Ramp(kCapacity, 1000.0F));
}

TEST_F(AudioRingTest, AFlushDuringAReadNeverHandsOverReusedSlots) {
  constexpr size_t kBlockFrames = 256;
  constexpr size_t kBlockSamples = kBlockFrames * kChannels;
  constexpr int kFlushes = 2000;
  AudioRing ring = MakeRing(kBlockFrames);
  std::atomic<bool> done{false};
  std::atomic<bool> failed{false};
  std::thread reader([&] {
    std::vector<float> samples(kBlockSamples);
    std::vector<uint8_t> bytes(kBlockSamples * sizeof(float));
    float last = 0.0F;
    while (!done.load(std::memory_order_relaxed)) {
      const size_t read = ring.Read(bytes);
      std::memcpy(samples.data(), bytes.data(), read);
      for (size_t index = 0; index < read / sizeof(float); ++index) {
        const bool follows =
            index == 0 ? samples[index] > last : samples[index] == last + 1.0F;
        if (!follows) {
          failed = true;
        }
        last = samples[index];
      }
      if (read == 0) {
        std::this_thread::yield();
      }
    }
  });
  while (ring.ReadCalls() == 0) {
    std::this_thread::yield();
  }
  float next = 1.0F;
  for (int flush = 0; flush < kFlushes; ++flush) {
    ring.Clear();
    EXPECT_EQ(ring.Push(Ramp(kBlockFrames, next), MediaTime::Zero(), kPerFrame),
              kBlockFrames);
    next += static_cast<float>(kBlockSamples);
  }
  done = true;
  reader.join();
  EXPECT_FALSE(failed.load());
}

TEST_F(AudioRingTest, DropsAndCountsAudioThatDoesNotFit) {
  AudioRing ring = MakeRing(100);
  EXPECT_EQ(ring.Push(Ramp(80), MediaTime::Zero(), 20.0), 80U);
  EXPECT_EQ(ring.Push(Ramp(80), MediaTime::FromSeconds(1), 20.0), 20U);
  EXPECT_EQ(ring.DroppedFrames(), 60U);
  EXPECT_EQ(ring.BufferedFrames(), 100U);
  ReadFrames(ring, 100);
  EXPECT_EQ(ring.Push(Ramp(100), MediaTime::FromSeconds(2), 20.0), 100U);
  size_t frames = 0;
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 100U);
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromSeconds(2));
}

TEST_F(AudioRingTest, WrapsAroundTheStorage) {
  AudioRing ring = MakeRing(100);
  for (int round = 0; round < 7; ++round) {
    const std::vector<float> samples = Ramp(60, static_cast<float>(round));
    ASSERT_EQ(ring.Push(samples, MediaTime::FromSeconds(round), 20.0), 60U);
    size_t frames = 0;
    EXPECT_EQ(ReadFrames(ring, 60, &frames), samples);
    EXPECT_EQ(frames, 60U);
    EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromSeconds(round));
  }
}

TEST_F(AudioRingTest, ReportsUnknownTimeWhenItsSegmentWasOverwritten) {
  AudioRing ring = MakeRing(AudioRing::kSegmentSlots * 4);
  const size_t pushes = AudioRing::kSegmentSlots + 100;
  for (size_t index = 0; index < pushes; ++index) {
    ASSERT_EQ(
        ring.Push(Ramp(2), MediaTime::FromSeconds(static_cast<int64_t>(index)),
                  1000.0),
        2U);
  }
  ReadFrames(ring, 2 * (pushes - 1));
  const AudioReadRecord record = ring.LatestRead();
  EXPECT_EQ(record.frames, 2 * static_cast<int64_t>(pushes - 1));
  EXPECT_FALSE(record.media_time.is_finite());
  ReadFrames(ring, 1);
  EXPECT_EQ(ring.LatestRead().media_time,
            MediaTime::FromSeconds(static_cast<int64_t>(pushes - 1)));
}

TEST_F(AudioRingTest, PauseFadesOutThenStopsConsumingAndResumesWithAFadeIn) {
  AudioRing ring = MakeRing();
  std::vector<float> constant(4800 * kChannels, 1.0F);
  ring.Push(constant, MediaTime::Zero(), 1e6 / kRate);
  size_t frames = 0;
  std::vector<float> out = ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 100U);
  for (const float sample : out) {
    EXPECT_FLOAT_EQ(sample, 1.0F);
  }

  ring.SetPaused(true);
  EXPECT_TRUE(ring.Paused());
  out = ReadFrames(ring, 1000, &frames);
  EXPECT_GT(frames, 1U);
  EXPECT_LE(frames, 250U);
  for (size_t frame = 1; frame < frames; ++frame) {
    EXPECT_LE(out[frame * kChannels], out[(frame - 1) * kChannels]);
  }
  EXPECT_FLOAT_EQ(out[(frames - 1) * kChannels], 0.0F);
  EXPECT_FALSE(ring.Starved());

  const size_t buffered = ring.BufferedFrames();
  ReadFrames(ring, 1000, &frames);
  EXPECT_EQ(frames, 0U);
  EXPECT_EQ(ring.BufferedFrames(), buffered);
  EXPECT_FALSE(ring.Starved());

  ring.SetPaused(false);
  out = ReadFrames(ring, 1000, &frames);
  ASSERT_EQ(frames, 1000U);
  EXPECT_GT(out[0], 0.0F);
  EXPECT_LT(out[0], 0.1F);
  EXPECT_FLOAT_EQ(out[999 * kChannels], 1.0F);
  for (size_t frame = 1; frame < 240; ++frame) {
    EXPECT_GE(out[frame * kChannels], out[(frame - 1) * kChannels]);
  }
}

TEST_F(AudioRingTest, StartsSilentWhenCreatedPaused) {
  AudioRing ring = MakeRing(48000, true);
  ring.Push(Ramp(100), MediaTime::Zero(), 20.0);
  size_t frames = 0;
  ReadFrames(ring, 100, &frames);
  EXPECT_EQ(frames, 0U);
  EXPECT_EQ(ring.BufferedFrames(), 100U);
  EXPECT_EQ(ring.LatestRead().sequence, 0U);
}

TEST_F(AudioRingTest, DeliversEveryFrameToAConcurrentReaderInOrder) {
  constexpr size_t kTotalFrames = 200000;
  AudioRing ring = MakeRing(4096);
  std::atomic<bool> failed{false};
  std::thread reader([&] {
    float expected = 0.0F;
    size_t received = 0;
    std::vector<uint8_t> bytes(64 * kChannels * sizeof(float));
    while (received < kTotalFrames) {
      const size_t read = ring.Read(bytes);
      std::vector<float> samples(64 * kChannels);
      std::memcpy(samples.data(), bytes.data(), read);
      for (size_t index = 0; index < read / (kChannels * sizeof(float));
           ++index) {
        if (samples[index * kChannels] != expected ||
            samples[(index * kChannels) + 1] != -expected) {
          failed = true;
          return;
        }
        expected += 1.0F;
        ++received;
      }
      if (read == 0) {
        std::this_thread::yield();
      }
    }
  });
  size_t pushed = 0;
  while (pushed < kTotalFrames) {
    const size_t chunk = std::min<size_t>(37, kTotalFrames - pushed);
    std::vector<float> samples(chunk * kChannels);
    for (size_t index = 0; index < chunk; ++index) {
      samples[index * kChannels] = static_cast<float>(pushed + index);
      samples[(index * kChannels) + 1] = -static_cast<float>(pushed + index);
    }
    const size_t accepted = ring.Push(
        samples, MediaTime::FromMicroseconds(static_cast<int64_t>(pushed)),
        1.0);
    pushed += accepted;
    if (accepted == 0) {
      std::this_thread::yield();
    }
  }
  reader.join();
  EXPECT_FALSE(failed.load());
}

TEST_F(AudioRingTest, ReadsAreRecordedAsContiguousSpansOfTheirSegments) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(480), MediaTime::Zero(), kPerFrame, 1);
  ring.Push(Ramp(480), MediaTime::FromMilliseconds(10), kPerFrame, 1);
  ring.Push(Ramp(480), MediaTime::FromSeconds(1), kPerFrame, 2);
  for (int read = 0; read < 4; ++read) {
    ReadFrames(ring, 300);
  }
  const std::vector<EvidenceRecord> records = recorder_->Records();
  struct Expected {
    uint64_t ticket;
    int64_t pts_us;
    int64_t duration_us;
    int64_t frames;
  };
  const std::vector<Expected> expected = {
      {1, 0, 6250, 300},     {1, 6250, 3750, 180}, {1, 10000, 2500, 120},
      {1, 12500, 6250, 300}, {1, 18750, 1250, 60}, {2, 1'000'000, 5000, 240}};
  ASSERT_EQ(records.size(), expected.size());
  for (size_t index = 0; index < expected.size(); ++index) {
    const EvidenceRecord& record = records[index];
    EXPECT_EQ(record.kind, EvidenceKind::kAudioRendered) << index;
    EXPECT_EQ(record.track_id, kTrack) << index;
    EXPECT_EQ(record.value, kRate) << index;
    EXPECT_EQ(record.ticket, expected[index].ticket) << index;
    EXPECT_EQ(record.media_time_us, expected[index].pts_us) << index;
    EXPECT_EQ(record.duration_us, expected[index].duration_us) << index;
    EXPECT_EQ(record.count, expected[index].frames) << index;
  }
}

TEST_F(AudioRingTest, ASpanLastsAsLongAsTheMediaItCarries) {
  for (const double stretch : {0.5, 2.0}) {
    recorder_ = std::make_shared<RingRecorder>();
    AudioRing ring = MakeRecordingRing();
    ring.Push(Ramp(960), MediaTime::Zero(), kPerFrame * stretch, 1);
    ReadFrames(ring, 480);
    ReadFrames(ring, 480);
    const std::vector<EvidenceRecord> records = recorder_->Records();
    ASSERT_EQ(records.size(), 2U) << stretch;
    EXPECT_EQ(records[0].duration_us, std::llround(480 * kPerFrame * stretch));
    EXPECT_EQ(records[0].media_time_us + records[0].duration_us,
              records[1].media_time_us)
        << stretch;
  }
}

TEST_F(AudioRingTest, AReadThatDrainsThePlayingRingRecordsAnUnderrun) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(100), MediaTime::FromSeconds(2), kPerFrame, 3);
  ReadFrames(ring, 160);
  std::vector<EvidenceRecord> records = recorder_->Records();
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ(records[0].kind, EvidenceKind::kAudioRendered);
  EXPECT_EQ(records[0].count, 100);
  EXPECT_EQ(records[1].kind, EvidenceKind::kAudioSilence);
  EXPECT_EQ(records[1].detail,
            static_cast<uint8_t>(AudioSilenceReason::kUnderrun));
  EXPECT_EQ(records[1].count, 60);
  EXPECT_EQ(records[1].ticket, 3U);
  EXPECT_EQ(records[1].track_id, kTrack);
  EXPECT_EQ(records[1].value, kRate);
  EXPECT_EQ(records[1].media_time_us, 2'002'083);
  ReadFrames(ring, 160);
  records = recorder_->Records();
  ASSERT_EQ(records.size(), 3U);
  EXPECT_EQ(records[2].kind, EvidenceKind::kAudioSilence);
  EXPECT_EQ(records[2].count, 160);
  EXPECT_EQ(records[2].media_time_us, 2'002'083);
}

TEST_F(AudioRingTest, ARingThatHoldsNoAudioRecordsNothingWhilePaused) {
  AudioRing ring = MakeRecordingRing(48000, true);
  ReadFrames(ring, 160);
  EXPECT_TRUE(recorder_->Records().empty());
}

TEST_F(AudioRingTest, TheFadeOutOfAPauseIsRenderedAudioWithoutSilence) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(2000), MediaTime::Zero(), kPerFrame, 1);
  ReadFrames(ring, 100);
  ring.SetPaused(true);
  ReadFrames(ring, 1000);
  ReadFrames(ring, 1000);
  const std::vector<EvidenceRecord> records = recorder_->Records();
  ASSERT_EQ(records.size(), 2U);
  for (const EvidenceRecord& record : records) {
    EXPECT_EQ(record.kind, EvidenceKind::kAudioRendered);
  }
  EXPECT_EQ(records[0].media_time_us + records[0].duration_us,
            records[1].media_time_us);
}

TEST_F(AudioRingTest, UnderrunsAreNotRecordedWhileTheirRecordingIsOff) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(100), MediaTime::Zero(), kPerFrame, 1);
  ring.SetRecordsUnderruns(false);
  ReadFrames(ring, 160);
  ReadFrames(ring, 160);
  ASSERT_EQ(recorder_->Records().size(), 1U);
  ring.SetRecordsUnderruns(true);
  ReadFrames(ring, 160);
  EXPECT_EQ(recorder_->Records().size(), 2U);
}

TEST_F(AudioRingTest, SilenceTheContinuityPlannerInsertedIsRecordedAsAGap) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(480), MediaTime::Zero(), kPerFrame, 1);
  ring.Push(Ramp(960), MediaTime::FromMilliseconds(10), kPerFrame, 1, true);
  ring.Push(Ramp(480), MediaTime::FromMilliseconds(30), kPerFrame, 1);
  ReadFrames(ring, 1920);
  const std::vector<EvidenceRecord> records = recorder_->Records();
  ASSERT_EQ(records.size(), 3U);
  EXPECT_EQ(records[0].kind, EvidenceKind::kAudioRendered);
  EXPECT_EQ(records[1].kind, EvidenceKind::kAudioSilence);
  EXPECT_EQ(records[1].detail, static_cast<uint8_t>(AudioSilenceReason::kGap));
  EXPECT_EQ(records[1].count, 960);
  EXPECT_EQ(records[1].media_time_us, 10'000);
  EXPECT_EQ(records[2].kind, EvidenceKind::kAudioRendered);
  EXPECT_EQ(records[2].media_time_us, 30'000);
  EXPECT_EQ(records[0].media_time_us + records[0].duration_us,
            records[1].media_time_us);
}

TEST_F(AudioRingTest, UntimedAudioIsRecordedWithAnUnknownTime) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(100), MediaTime::Unknown(), kPerFrame, 1);
  ReadFrames(ring, 100);
  const std::vector<EvidenceRecord> records = recorder_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].media_time_us, kEvidenceUnknown);
  EXPECT_EQ(records[0].count, 100);
}

TEST_F(AudioRingTest, ClearedAudioLeavesNoRecordAndTheNextTicketStartsClean) {
  AudioRing ring = MakeRecordingRing();
  ring.Push(Ramp(480), MediaTime::Zero(), kPerFrame, 1);
  ReadFrames(ring, 100);
  ring.Clear();
  ring.Push(Ramp(480), MediaTime::FromSeconds(30), kPerFrame, 2);
  ReadFrames(ring, 480);
  const std::vector<EvidenceRecord> records = recorder_->Records();
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ(records[0].ticket, 1U);
  EXPECT_EQ(records[0].count, 100);
  EXPECT_EQ(records[1].ticket, 2U);
  EXPECT_EQ(records[1].media_time_us, 30'000'000);
  EXPECT_EQ(records[1].count, 480);
}

TEST_F(AudioRingTest,
       AReaderRacingClearsAndPushesRecordsEveryGenerationInOrder) {
  constexpr uint64_t kGenerations = 200;
  AudioRing ring = MakeRecordingRing(4096);
  std::atomic<bool> done{false};
  std::thread reader([&] {
    std::vector<uint8_t> bytes(64 * kChannels * sizeof(float));
    while (!done.load()) {
      if (ring.Read(bytes) == 0) {
        std::this_thread::yield();
      }
    }
  });
  for (uint64_t ticket = 1; ticket <= kGenerations; ++ticket) {
    int64_t pushed = 0;
    for (int chunk = 0; chunk < 20; ++chunk) {
      const std::vector<float> samples = Ramp(37);
      size_t accepted = 0;
      while (accepted == 0) {
        accepted = ring.Push(samples, MediaTime::FromMicroseconds(pushed), 1.0,
                             ticket);
        if (accepted == 0) {
          std::this_thread::yield();
        }
      }
      pushed += static_cast<int64_t>(accepted);
    }
    ring.Clear();
  }
  const std::vector<float> tail = Ramp(37);
  while (ring.Push(tail, MediaTime::Zero(), 1.0, kGenerations + 1) == 0) {
    std::this_thread::yield();
  }
  while (ring.BufferedFrames() > 0) {
    std::this_thread::yield();
  }
  done = true;
  reader.join();
  uint64_t last_ticket = 0;
  int64_t next_us = 0;
  for (const EvidenceRecord& record : recorder_->Records()) {
    if (record.kind != EvidenceKind::kAudioRendered) {
      continue;
    }
    ASSERT_GE(record.ticket, last_ticket);
    ASSERT_GT(record.count, 0);
    if (record.ticket == last_ticket) {
      ASSERT_EQ(record.media_time_us, next_us);
    }
    last_ticket = record.ticket;
    next_us = record.media_time_us + record.duration_us;
  }
  EXPECT_GT(last_ticket, 0U);
}

TEST_F(AudioRingTest, TruncationDropsFramesFromAMediaTimeOnwards) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  ASSERT_EQ(ring.Push(Ramp(48000), MediaTime::Zero(), kFrameUs), 48000U);
  ASSERT_EQ(ring.Push(Ramp(24000, 7.0F), MediaTime::FromSeconds(1), kFrameUs),
            24000U);
  const std::optional<MediaTime> end =
      ring.TruncateFrom(MediaTime::FromMilliseconds(750));
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, MediaTime::FromMilliseconds(750));
  EXPECT_EQ(ring.BufferedFrames(), 36000U);
  ASSERT_EQ(ring.Push(Ramp(100, 3.0F), *end, kFrameUs), 100U);
  ring.SetPaused(false);
  static_cast<void>(ReadFrames(ring, 36000));
  size_t read = 0;
  static_cast<void>(ReadFrames(ring, 200, &read));
  EXPECT_EQ(read, 100U);
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromMilliseconds(750));
}

TEST_F(AudioRingTest, TruncationCutsUnreadAudioAtTheRequestedTime) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  ASSERT_EQ(ring.Push(Ramp(48000), MediaTime::Zero(), kFrameUs), 48000U);
  const std::optional<MediaTime> end =
      ring.TruncateFrom(MediaTime::FromMilliseconds(100));
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, MediaTime::FromMilliseconds(100));
  EXPECT_EQ(ring.BufferedFrames(), 4800U);
}

TEST_F(AudioRingTest, TruncationDropsTheFrameStartingExactlyAtTheCut) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  ASSERT_EQ(ring.Push(Ramp(480), MediaTime::Zero(), kFrameUs), 480U);
  constexpr MediaTime kCut = MediaTime::FromMicroseconds(2625);
  const std::optional<MediaTime> end = ring.TruncateFrom(kCut);
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, kCut);
  EXPECT_EQ(ring.BufferedFrames(), 126U);
}

TEST_F(AudioRingTest, TruncationBeforeTheMetadataWindowRemovesLaterAudio) {
  AudioRing ring = MakeRing(8192, true);
  constexpr size_t kSegments = AudioRing::kSegmentSlots + 100;
  for (size_t index = 0; index < kSegments; ++index) {
    ASSERT_EQ(
        ring.Push(Ramp(1),
                  MediaTime::FromMilliseconds(static_cast<int64_t>(index)),
                  1000.0),
        1U);
  }
  constexpr MediaTime kCut = MediaTime::FromMilliseconds(10);
  const std::optional<MediaTime> end = ring.TruncateFrom(kCut);
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, kCut);
  EXPECT_EQ(ring.BufferedFrames(), 10U);
}

TEST_F(AudioRingTest, TruncationRestoresTheTimesThatHadBeenOverwritten) {
  AudioRing ring = MakeRing(8192);
  constexpr size_t kSegments = AudioRing::kSegmentSlots + 100;
  for (size_t index = 0; index < kSegments; ++index) {
    ASSERT_EQ(
        ring.Push(Ramp(1),
                  MediaTime::FromMilliseconds(static_cast<int64_t>(index)),
                  1000.0),
        1U);
  }
  ASSERT_TRUE(ring.TruncateFrom(MediaTime::FromMilliseconds(10)).has_value());
  for (int64_t frame = 0; frame < 10; ++frame) {
    static_cast<void>(ReadFrames(ring, 1));
    EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromMilliseconds(frame));
  }
}

TEST_F(AudioRingTest, TruncationCutsInMediaTimeAtAnotherPlaybackRate) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 2'000'000.0 / kRate;
  ASSERT_EQ(ring.Push(Ramp(48000), MediaTime::Zero(), kFrameUs), 48000U);
  const std::optional<MediaTime> end =
      ring.TruncateFrom(MediaTime::FromMilliseconds(100));
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, MediaTime::FromMilliseconds(100));
  EXPECT_EQ(ring.BufferedFrames(), 2400U);
}

TEST_F(AudioRingTest, TruncationKeepsOnlyWhatTheReaderHasTaken) {
  AudioRing ring = MakeRing(96000);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  ASSERT_EQ(ring.Push(Ramp(48000), MediaTime::Zero(), kFrameUs), 48000U);
  static_cast<void>(ReadFrames(ring, 9600));
  const std::optional<MediaTime> end =
      ring.TruncateFrom(MediaTime::FromMilliseconds(100));
  ASSERT_TRUE(end.has_value());
  EXPECT_EQ(*end, MediaTime::FromMilliseconds(200));
  EXPECT_EQ(ring.BufferedFrames(), 0U);
  size_t read = 1;
  static_cast<void>(ReadFrames(ring, 100, &read));
  EXPECT_EQ(read, 0U);
  ASSERT_EQ(ring.Push(Ramp(100, 3.0F), *end, kFrameUs), 100U);
  EXPECT_EQ(ReadFrames(ring, 100, &read), Ramp(100, 3.0F));
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromMilliseconds(200));
}

TEST_F(AudioRingTest, TruncationSurvivesExtremeMediaTimes) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  const MediaTime earliest =
      MediaTime::FromMicroseconds(std::numeric_limits<int64_t>::min() / 2);
  const MediaTime latest =
      MediaTime::FromMicroseconds(std::numeric_limits<int64_t>::max() / 2);
  ASSERT_EQ(ring.Push(Ramp(100), earliest, kFrameUs), 100U);
  EXPECT_FALSE(ring.TruncateFrom(latest).has_value());
  EXPECT_EQ(ring.BufferedFrames(), 100U);
  ring.Clear();
  ASSERT_EQ(ring.Push(Ramp(100), latest, 1e-9), 100U);
  EXPECT_TRUE(ring.TruncateFrom(earliest).has_value());
  EXPECT_EQ(ring.BufferedFrames(), 0U);
}

TEST_F(AudioRingTest, TruncatingToTheReadBoundaryKeepsTheCommittedTime) {
  AudioRing ring = MakeRing(96000);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  constexpr MediaTime kCommitted = MediaTime::FromMilliseconds(100);
  ASSERT_EQ(ring.Push(Ramp(4800), MediaTime::Zero(), kFrameUs), 4800U);
  ASSERT_EQ(ring.Push(Ramp(4800), kCommitted, kFrameUs), 4800U);
  static_cast<void>(ReadFrames(ring, 4800));
  ASSERT_EQ(ring.Push(Ramp(4800), MediaTime::FromMilliseconds(200), kFrameUs),
            4800U);
  EXPECT_EQ(ring.TruncateFrom(MediaTime::FromMilliseconds(50)), kCommitted);
}

TEST_F(AudioRingTest, TruncationLeavesOverwrittenSegmentsBehind) {
  AudioRing ring = MakeRing(8192, true);
  constexpr size_t kSegments = AudioRing::kSegmentSlots + 100;
  for (size_t index = 0; index < kSegments; ++index) {
    ASSERT_EQ(
        ring.Push(Ramp(1),
                  MediaTime::FromMilliseconds(static_cast<int64_t>(index)),
                  1000.0),
        1U);
  }
  ASSERT_TRUE(ring.TruncateFrom(MediaTime::FromMilliseconds(4000)).has_value());
  ring.SetPaused(false);
  static_cast<void>(ReadFrames(ring, 150));
  static_cast<void>(ReadFrames(ring, 1));
  EXPECT_EQ(ring.LatestRead().media_time, MediaTime::FromMilliseconds(150));
}

TEST_F(AudioRingTest, TruncationDuringAReadNeverHandsOverCutAudio) {
  constexpr size_t kReadFrames = 64;
  constexpr int kRounds = 4000;
  constexpr int64_t kBlockFrames = 48;
  AudioRing ring = MakeRing(4096);
  std::atomic<bool> done{false};
  std::atomic<bool> failed{false};
  std::atomic<int64_t> delivered{0};
  std::thread reader([&] {
    std::vector<uint8_t> bytes(kReadFrames * kChannels * sizeof(float));
    std::vector<float> samples(kReadFrames * kChannels);
    int64_t expected = 0;
    while (!done.load()) {
      const size_t read = ring.Read(bytes);
      std::memcpy(samples.data(), bytes.data(), read);
      for (size_t index = 0; index < read / (kChannels * sizeof(float));
           ++index) {
        if (samples[index * kChannels] != static_cast<float>(expected) ||
            samples[(index * kChannels) + 1] != -static_cast<float>(expected)) {
          failed = true;
        }
        ++expected;
      }
      delivered.store(expected);
      if (read == 0) {
        std::this_thread::yield();
      }
    }
  });
  int64_t next = 0;
  const auto push = [&ring, &next] {
    std::vector<float> samples(kBlockFrames * kChannels);
    for (int64_t index = 0; index < kBlockFrames; ++index) {
      const auto frame = static_cast<size_t>(index);
      samples[frame * kChannels] = static_cast<float>(next + index);
      samples[(frame * kChannels) + 1] = -static_cast<float>(next + index);
    }
    next += static_cast<int64_t>(
        ring.Push(samples, MediaTime::FromMicroseconds(next * 1000), 1000.0));
  };
  for (int round = 0; round < kRounds; ++round) {
    for (int block = 0; block < 4; ++block) {
      push();
    }
    const int64_t from = delivered.load() + (round % 97);
    const std::optional<MediaTime> end =
        ring.TruncateFrom(MediaTime::FromMicroseconds(from * 1000));
    if (end.has_value()) {
      const int64_t kept = end->InMicroseconds() / 1000;
      EXPECT_GE(kept, from);
      EXPECT_LE(kept, next);
      next = kept;
    }
  }
  while (ring.BufferedFrames() > 0) {
    std::this_thread::yield();
  }
  done = true;
  reader.join();
  EXPECT_FALSE(failed.load());
  EXPECT_EQ(delivered.load(), next);
}

TEST_F(AudioRingTest, TruncationBeyondTheBufferedMediaDoesNothing) {
  AudioRing ring = MakeRing(96000, true);
  constexpr double kFrameUs = 1'000'000.0 / kRate;
  EXPECT_FALSE(ring.TruncateFrom(MediaTime::Zero()).has_value());
  ASSERT_EQ(ring.Push(Ramp(48000), MediaTime::Zero(), kFrameUs), 48000U);
  EXPECT_FALSE(ring.TruncateFrom(MediaTime::FromSeconds(2)).has_value());
  EXPECT_FALSE(ring.TruncateFrom(MediaTime::Unknown()).has_value());
  EXPECT_EQ(ring.BufferedFrames(), 48000U);
}

}
}
