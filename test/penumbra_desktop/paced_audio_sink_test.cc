#include "penumbra/desktop/audio/paced_audio_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <latch>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "audio_test_support.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

using std::chrono::nanoseconds;
using testing::ManualClock;
using testing::RecordingLog;

constexpr int64_t kMillisecond = 1'000'000;
constexpr int64_t kSecond = 1'000'000'000;
constexpr int64_t kPeriod = 20 * kMillisecond;
constexpr int32_t kChannels = 2;

struct Pull {
  int64_t time = 0;
  int64_t frames = 0;
};

class TimedSource final : public AudioSource {
 public:
  TimedSource(const ManualClock* clock, size_t pulls)
      : clock_(clock), record_(pulls) {}

  size_t Read(std::span<uint8_t> destination) noexcept override {
    if (count_ < record_.size()) {
      record_[count_] = {.time = clock_->NowNanoseconds(),
                         .frames = static_cast<int64_t>(
                             destination.size() / (sizeof(float) * kChannels))};
      ++count_;
      if (count_ == record_.size()) {
        done_.count_down();
      }
    }
    std::ranges::fill(destination, uint8_t{0});
    return destination.size();
  }

  std::vector<Pull> Wait() {
    done_.wait();
    return record_;
  }

 private:
  const ManualClock* clock_;
  std::vector<Pull> record_;
  size_t count_ = 0;
  std::latch done_{1};
};

AudioInfo Format(int32_t sample_rate) {
  AudioInfo format;
  format.sample_rate = sample_rate;
  format.channel_count = kChannels;
  format.sample_format = SampleFormat::kF32;
  return format;
}

class PacedAudioSinkTest : public ::testing::Test {
 protected:
  std::vector<Pull> Run(int32_t sample_rate, size_t pulls,
                        std::function<int64_t(size_t)> lateness) {
    auto source = std::make_shared<TimedSource>(&clock_, pulls);
    PacedAudioSinkOptions options;
    options.clock = &clock_;
    options.wait = [this, lateness = std::move(lateness),
                    index = size_t{0}](nanoseconds duration) mutable {
      clock_.Set(clock_.NowNanoseconds() + duration.count() +
                 lateness(index++));
    };
    PacedAudioSink sink(std::move(options));
    EXPECT_TRUE(sink.Start(Format(sample_rate), source).ok());
    std::vector<Pull> record = source->Wait();
    EXPECT_TRUE(sink.Stop().ok());
    return record;
  }

  ManualClock clock_;
};

TEST_F(PacedAudioSinkTest, LateWakeUpsDoNotAccumulateOverFiveMinutes) {
  constexpr size_t kPulls = 15001;
  const auto lateness = [](size_t index) {
    return static_cast<int64_t>(index % 8) * kMillisecond;
  };
  const std::vector<Pull> record = Run(48000, kPulls, lateness);
  ASSERT_EQ(record.size(), kPulls);
  for (size_t i = 1; i < record.size(); ++i) {
    ASSERT_EQ(record[i].frames, 960);
    ASSERT_EQ(record[i].time,
              (static_cast<int64_t>(i) * kPeriod) + lateness(i - 1))
        << i;
  }
  EXPECT_LT(record.back().time - (300 * kSecond), 8 * kMillisecond);
}

TEST_F(PacedAudioSinkTest, APeriodThatIsNotAWholeNumberOfFramesStaysExact) {
  constexpr size_t kPulls = 3001;
  const std::vector<Pull> record =
      Run(11025, kPulls, [](size_t) { return int64_t{0}; });
  ASSERT_EQ(record.size(), kPulls);
  for (size_t i = 0; i < record.size(); ++i) {
    ASSERT_EQ(record[i].frames, 220);
    ASSERT_EQ(record[i].time, static_cast<int64_t>(i) * 220 * kSecond / 11025)
        << i;
  }
}

TEST_F(PacedAudioSinkTest, CapturesFullBuffersAtFrameDeadlines) {
  constexpr int64_t kFrames = 1024;
  constexpr int32_t kRate = 48000;
  constexpr size_t kPeriods = 24;
  std::vector<Pull> captures;
  std::latch done{1};
  PacedAudioSinkOptions options;
  options.clock = &clock_;
  options.period_frames = kFrames;
  options.wait = [this](nanoseconds delay) {
    clock_.Set(clock_.NowNanoseconds() + delay.count());
  };
  options.capture = [&](const AudioInfo& format,
                        std::span<const float> samples) {
    if (captures.size() < kPeriods) {
      EXPECT_EQ(format.sample_rate, kRate);
      EXPECT_EQ(format.channel_count, kChannels);
      captures.push_back(
          {.time = clock_.NowNanoseconds(),
           .frames = static_cast<int64_t>(samples.size() / kChannels)});
      if (captures.size() == kPeriods) {
        done.count_down();
      }
    }
  };
  PacedAudioSink sink(std::move(options));
  ASSERT_TRUE(sink.Start(Format(kRate),
                         std::make_shared<TimedSource>(&clock_, kPeriods))
                  .ok());
  done.wait();
  ASSERT_TRUE(sink.Stop().ok());
  ASSERT_EQ(captures.size(), kPeriods);
  for (size_t index = 0; index < captures.size(); ++index) {
    EXPECT_EQ(captures[index].time,
              static_cast<int64_t>(index) * kFrames * kSecond / kRate);
    EXPECT_EQ(captures[index].frames, kFrames);
  }
}

TEST_F(PacedAudioSinkTest, AShortStallIsMadeUpSoNoTimeIsLost) {
  const std::vector<Pull> record = Run(48000, 20, [](size_t index) {
    return index == 4 ? 100 * kMillisecond : int64_t{0};
  });
  ASSERT_EQ(record.size(), 20U);
  EXPECT_EQ(record[5].time, 200 * kMillisecond);
  EXPECT_EQ(record[10].time, 200 * kMillisecond);
  EXPECT_EQ(record[11].time, 220 * kMillisecond);
  EXPECT_EQ(record[19].time, 19 * kPeriod);
}

TEST_F(PacedAudioSinkTest, ALongStallRestartsTheScheduleWithoutABurst) {
  const std::vector<Pull> record = Run(48000, 12, [](size_t index) {
    return index == 4 ? kSecond : int64_t{0};
  });
  ASSERT_EQ(record.size(), 12U);
  const int64_t resumed = (5 * kPeriod) + kSecond;
  EXPECT_EQ(record[5].time, resumed);
  EXPECT_EQ(record[6].time, resumed);
  for (size_t i = 7; i < record.size(); ++i) {
    EXPECT_EQ(record[i].time, record[i - 1].time + kPeriod) << i;
  }
}

TEST_F(PacedAudioSinkTest, ReportsOnePeriodOfLatencyWhileStarted) {
  auto log = std::make_shared<RecordingLog>();
  PacedAudioSinkOptions options;
  options.log = log;
  PacedAudioSink sink(std::move(options));
  EXPECT_EQ(sink.GetOutputLatency().value(), TimeDelta::Unknown());
  ASSERT_TRUE(
      sink.Start(Format(48000), std::make_shared<TimedSource>(&clock_, 1))
          .ok());
  EXPECT_EQ(sink.GetOutputLatency().value(), TimeDelta::FromMilliseconds(20));
  EXPECT_TRUE(log->Contains("Audio output opened: driver headless, 48000 Hz"));
  EXPECT_TRUE(sink.Stop().ok());
  EXPECT_EQ(sink.GetOutputLatency().value(), TimeDelta::Unknown());
}

TEST_F(PacedAudioSinkTest, StartValidatesItsArgumentsAndRunsOnce) {
  auto source = std::make_shared<TimedSource>(&clock_, 1);
  PacedAudioSink sink({});
  EXPECT_EQ(sink.Start(Format(48000), nullptr).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(sink.Start(Format(0), source).code(),
            absl::StatusCode::kInvalidArgument);
  ASSERT_TRUE(sink.Start(Format(48000), source).ok());
  EXPECT_EQ(sink.Start(Format(48000), source).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(sink.Stop().ok());
  EXPECT_TRUE(sink.Stop().ok());
  EXPECT_EQ(sink.Start(Format(48000), source).code(),
            absl::StatusCode::kFailedPrecondition);
}

}
}
