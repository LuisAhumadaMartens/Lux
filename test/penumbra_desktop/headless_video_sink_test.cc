#include "penumbra/desktop/video/headless_video_sink.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/reference_player/video_frame_selector.h"

namespace penumbra::desktop {
namespace {

class ManualControl final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    if (rejecting_) {
      return absl::UnavailableError("runner is shut down");
    }
    tasks_.push_back(
        {.due = now_ + delay, .order = next_order_++, .task = std::move(task)});
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

  void Advance(absl::Duration elapsed) {
    const absl::Duration end = now_ + elapsed;
    while (true) {
      std::optional<size_t> next;
      for (size_t index = 0; index < tasks_.size(); ++index) {
        if (tasks_[index].due > end) {
          continue;
        }
        if (!next.has_value() || tasks_[index].due < tasks_[*next].due ||
            (tasks_[index].due == tasks_[*next].due &&
             tasks_[index].order < tasks_[*next].order)) {
          next = index;
        }
      }
      if (!next.has_value()) {
        break;
      }
      Scheduled pending = std::move(tasks_[*next]);
      tasks_.erase(tasks_.begin() + static_cast<std::ptrdiff_t>(*next));
      now_ = pending.due;
      std::move(pending.task)();
    }
    now_ = end;
  }

  void Reject() { rejecting_ = true; }
  [[nodiscard]] size_t PendingCount() const { return tasks_.size(); }

 private:
  struct Scheduled {
    absl::Duration due;
    uint64_t order = 0;
    Task task;
  };

  absl::Duration now_;
  uint64_t next_order_ = 0;
  bool rejecting_ = false;
  std::vector<Scheduled> tasks_;
};

class RecordingSource final : public VideoFrameSource {
 public:
  std::optional<DecodedVideoFrame> TakeDueFrame(
      MediaTime time) noexcept override {
    try {
      times.push_back(time);
    } catch (...) {
      return std::nullopt;
    }
    return std::nullopt;
  }

  std::vector<MediaTime> times;
};

class CadenceSource final : public VideoFrameSource {
  static constexpr int kLatenessPercent = 100;

 public:
  CadenceSource(int64_t frames_per_second, size_t frame_count)
      : frames_per_second_(frames_per_second), frames_(frame_count) {
    for (size_t index = 0; index < frames_.size(); ++index) {
      frames_.at(index).presentation_time =
          MediaTime::FromMicroseconds(Pts(index));
      frames_.at(index).duration =
          TimeDelta::FromMicroseconds(Pts(index + 1) - Pts(index));
    }
  }

  std::optional<DecodedVideoFrame> TakeDueFrame(
      MediaTime time) noexcept override {
    try {
      return Take(time);
    } catch (...) {
      return std::nullopt;
    }
  }

  void ExpireLate(MediaTime time) {
    while (
        next_ < frames_.size() &&
        VideoFrameSelector::IsLate(frames_.at(next_), time, kLatenessPercent)) {
      expired.push_back(next_++);
    }
  }

  [[nodiscard]] uint64_t DroppedBySelector() const {
    return selector_.DroppedFrames();
  }

  std::vector<size_t> taken;
  std::vector<size_t> passed_over;
  std::vector<size_t> expired;

 private:
  std::optional<DecodedVideoFrame> Take(MediaTime time) {
    const VideoFrameSelection selection =
        selector_.Select(std::span(frames_).subspan(next_), time);
    for (uint64_t dropped = 0; dropped < selection.dropped_frames; ++dropped) {
      passed_over.push_back(next_++);
    }
    if (!selection.frame_index.has_value()) {
      return std::nullopt;
    }
    taken.push_back(next_);
    return frames_.at(next_++);
  }

  [[nodiscard]] int64_t Pts(size_t index) const {
    return static_cast<int64_t>(index) * 1'000'000 / frames_per_second_;
  }

  int64_t frames_per_second_;
  std::vector<DecodedVideoFrame> frames_;
  VideoFrameSelector selector_{kLatenessPercent};
  size_t next_ = 0;
};

std::vector<size_t> FrameIndices(size_t first, size_t last, size_t step) {
  std::vector<size_t> indices;
  for (size_t index = first; index <= last; index += step) {
    indices.push_back(index);
  }
  return indices;
}

class HeadlessVideoSinkTest : public ::testing::Test {
 protected:
  std::unique_ptr<HeadlessVideoSink> MakeSink() {
    return std::make_unique<HeadlessVideoSink>(control_,
                                               [this] { return clock_; });
  }

  void PollForASecond(const std::shared_ptr<CadenceSource>& frames) {
    auto sink = MakeSink();
    ASSERT_TRUE(sink->Start(frames).ok());
    control_->Advance(absl::ZeroDuration());
    frames->ExpireLate(*clock_);
    for (int64_t tick = 1; tick <= 60; ++tick) {
      clock_ = MediaTime::FromMicroseconds(
          absl::ToInt64Microseconds(HeadlessVideoSink::kPollInterval * tick));
      control_->Advance(HeadlessVideoSink::kPollInterval);
      frames->ExpireLate(*clock_);
    }
  }

  std::shared_ptr<ManualControl> control_ = std::make_shared<ManualControl>();
  std::shared_ptr<RecordingSource> source_ =
      std::make_shared<RecordingSource>();
  std::optional<MediaTime> clock_ = MediaTime::Zero();
};

TEST_F(HeadlessVideoSinkTest, ReportsAnUnknownDisplayUnlessGivenOne) {
  EXPECT_EQ(MakeSink()->GetDisplayBox(), DisplayBox{});
}

TEST_F(HeadlessVideoSinkTest, ReportsTheDisplayItWasGiven) {
  const HeadlessVideoSink sink(
      control_, [this] { return clock_; }, nullptr,
      DisplayBox{.width = 640, .height = 360});
  EXPECT_EQ(sink.GetDisplayBox(), (DisplayBox{.width = 640, .height = 360}));
}

TEST_F(HeadlessVideoSinkTest, AHalfKnownDisplayIsReportedAsUnknown) {
  const HeadlessVideoSink sink(
      control_, [this] { return clock_; }, nullptr,
      DisplayBox{.width = 640, .height = 0});
  EXPECT_EQ(sink.GetDisplayBox(), DisplayBox{});
}

TEST_F(HeadlessVideoSinkTest, TakesTheDueFrameAtOnceAfterStart) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  EXPECT_TRUE(source_->times.empty());
  control_->Advance(absl::ZeroDuration());
  ASSERT_EQ(source_->times.size(), 1U);
  EXPECT_EQ(source_->times[0], MediaTime::Zero());
}

TEST_F(HeadlessVideoSinkTest, PollsSixtyTimesASecondAgainstTheClock) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::ZeroDuration());
  for (int step = 1; step <= 60; ++step) {
    clock_ = MediaTime::FromMilliseconds(int64_t{step} * 10);
    control_->Advance(HeadlessVideoSink::kPollInterval);
  }
  EXPECT_EQ(source_->times.size(), 61U);
  EXPECT_EQ(source_->times.back(), MediaTime::FromMilliseconds(600));
}

TEST_F(HeadlessVideoSinkTest, TakesEachThirtyFpsFrameOnceBeforeItExpires) {
  auto frames = std::make_shared<CadenceSource>(30, 30);
  PollForASecond(frames);
  EXPECT_EQ(frames->taken, FrameIndices(0, 29, 1));
  EXPECT_TRUE(frames->passed_over.empty());
  EXPECT_TRUE(frames->expired.empty());
  EXPECT_EQ(frames->DroppedBySelector(), 0U);
}

TEST_F(HeadlessVideoSinkTest, TakesEverySixtyFpsFrameOnceInOrder) {
  auto frames = std::make_shared<CadenceSource>(60, 61);
  PollForASecond(frames);
  EXPECT_EQ(frames->taken, FrameIndices(0, 60, 1));
  EXPECT_TRUE(frames->passed_over.empty());
  EXPECT_TRUE(frames->expired.empty());
  EXPECT_EQ(frames->DroppedBySelector(), 0U);
}

TEST_F(HeadlessVideoSinkTest, PassesOverEverySecondFrameAtOneHundredTwentyFps) {
  auto frames = std::make_shared<CadenceSource>(120, 121);
  PollForASecond(frames);
  EXPECT_EQ(frames->taken, FrameIndices(0, 120, 2));
  EXPECT_EQ(frames->passed_over, FrameIndices(1, 119, 2));
  EXPECT_TRUE(frames->expired.empty());
  EXPECT_EQ(frames->DroppedBySelector(), frames->passed_over.size());
}

TEST_F(HeadlessVideoSinkTest, ALateWakeUpOffersEveryMissedTickToTheSource) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::ZeroDuration());
  ASSERT_EQ(source_->times.size(), 1U);
  clock_ = MediaTime::FromMilliseconds(200);
  control_->Advance(HeadlessVideoSink::kPollInterval);
  ASSERT_EQ(source_->times.size(), 13U);
  for (int64_t tick = 1; tick <= 11; ++tick) {
    EXPECT_EQ(source_->times[static_cast<size_t>(tick)],
              MediaTime::FromMicroseconds(tick * 16'667));
  }
  EXPECT_EQ(source_->times[12], MediaTime::FromMilliseconds(200));
}

TEST_F(HeadlessVideoSinkTest, AnOnTimeWakeUpOffersOnlyTheCurrentTime) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::ZeroDuration());
  clock_ = MediaTime::FromMilliseconds(16);
  control_->Advance(HeadlessVideoSink::kPollInterval);
  ASSERT_EQ(source_->times.size(), 2U);
  EXPECT_EQ(source_->times[1], MediaTime::FromMilliseconds(16));
}

TEST_F(HeadlessVideoSinkTest, AJumpOfTheClockIsNotReplayedTickByTick) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::ZeroDuration());
  clock_ = MediaTime::FromSeconds(30);
  control_->Advance(HeadlessVideoSink::kPollInterval);
  ASSERT_EQ(source_->times.size(), 2U);
  EXPECT_EQ(source_->times[1], MediaTime::FromSeconds(30));
  clock_ = MediaTime::FromSeconds(5);
  control_->Advance(HeadlessVideoSink::kPollInterval);
  ASSERT_EQ(source_->times.size(), 3U);
  EXPECT_EQ(source_->times[2], MediaTime::FromSeconds(5));
}

TEST_F(HeadlessVideoSinkTest, ASecondOfFakeTimeGivesSixtyPolls) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::Seconds(1));
  EXPECT_EQ(source_->times.size(), 60U);
}

TEST_F(HeadlessVideoSinkTest, SkipsPollsWhileTheClockIsUnknown) {
  auto sink = MakeSink();
  clock_ = std::nullopt;
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::Milliseconds(100));
  EXPECT_TRUE(source_->times.empty());
  clock_ = MediaTime::Unknown();
  control_->Advance(absl::Milliseconds(100));
  EXPECT_TRUE(source_->times.empty());
  clock_ = MediaTime::FromSeconds(2);
  control_->Advance(HeadlessVideoSink::kPollInterval);
  ASSERT_FALSE(source_->times.empty());
  EXPECT_EQ(source_->times.back(), MediaTime::FromSeconds(2));
}

TEST_F(HeadlessVideoSinkTest, ARepeatedClockValueIsOfferedAgain) {
  auto sink = MakeSink();
  clock_ = MediaTime::FromMilliseconds(500);
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(HeadlessVideoSink::kPollInterval * 3);
  ASSERT_GE(source_->times.size(), 3U);
  for (const MediaTime time : source_->times) {
    EXPECT_EQ(time, MediaTime::FromMilliseconds(500));
  }
}

TEST_F(HeadlessVideoSinkTest, StopEndsThePollingAndReleasesTheSource) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::Milliseconds(50));
  const size_t before = source_->times.size();
  EXPECT_GT(before, 0U);
  EXPECT_EQ(source_.use_count(), 2);
  ASSERT_TRUE(sink->Stop().ok());
  EXPECT_EQ(source_.use_count(), 1);
  control_->Advance(absl::Seconds(1));
  EXPECT_EQ(source_->times.size(), before);
  EXPECT_EQ(control_->PendingCount(), 0U);
}

TEST_F(HeadlessVideoSinkTest, DestroyingTheSinkEndsThePolling) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::Milliseconds(50));
  const size_t before = source_->times.size();
  sink.reset();
  control_->Advance(absl::Seconds(1));
  EXPECT_EQ(source_->times.size(), before);
}

TEST_F(HeadlessVideoSinkTest, FollowsTheStartAndStopLifecycle) {
  auto sink = MakeSink();
  EXPECT_EQ(sink->Start(nullptr).code(), absl::StatusCode::kInvalidArgument);
  ASSERT_TRUE(sink->Start(source_).ok());
  EXPECT_EQ(sink->Start(source_).code(), absl::StatusCode::kFailedPrecondition);
  ASSERT_TRUE(sink->Stop().ok());
  EXPECT_EQ(sink->Start(source_).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(sink->Stop().ok());
}

TEST_F(HeadlessVideoSinkTest, ValidatesBounds) {
  auto sink = MakeSink();
  EXPECT_TRUE(
      sink->SetBounds({.x = 0, .y = 0, .width = 640, .height = 360}).ok());
  EXPECT_EQ(
      sink->SetBounds({.x = 0, .y = 0, .width = -1, .height = 360}).code(),
      absl::StatusCode::kInvalidArgument);
}

TEST_F(HeadlessVideoSinkTest, WithoutARunnerOrClockTheSinkStaysInert) {
  HeadlessVideoSink no_runner(nullptr, [] { return MediaTime::Zero(); });
  ASSERT_TRUE(no_runner.Start(source_).ok());
  HeadlessVideoSink no_clock(control_, nullptr);
  ASSERT_TRUE(no_clock.Start(source_).ok());
  control_->Advance(absl::Seconds(1));
  EXPECT_TRUE(source_->times.empty());
  EXPECT_EQ(control_->PendingCount(), 0U);
}

TEST_F(HeadlessVideoSinkTest, ARejectedPostEndsThePolling) {
  auto sink = MakeSink();
  ASSERT_TRUE(sink->Start(source_).ok());
  control_->Advance(absl::ZeroDuration());
  control_->Reject();
  control_->Advance(absl::Seconds(1));
  EXPECT_LE(source_->times.size(), 2U);
}

}
}
