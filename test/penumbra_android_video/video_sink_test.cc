#include "penumbra/android/video_sink.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "fake_codec.h"
#include "gtest/gtest.h"
#include "penumbra/android/output_lease.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::android {
namespace {

constexpr int64_t kPeriodNs = 20'000'000;
constexpr int64_t kStartNs = 1'000'000'000;

struct VsyncState {
  VsyncSource::Callback callback;
  int64_t now_ns = kStartNs;
  bool running = false;
  absl::Status start_status;
};

class FakeVsync final : public VsyncSource {
 public:
  explicit FakeVsync(std::shared_ptr<VsyncState> state)
      : state_(std::move(state)) {}

  absl::Status Start(Callback callback) override {
    if (state_->start_status.ok()) {
      state_->callback = std::move(callback);
      state_->running = true;
    }
    return state_->start_status;
  }

  void Stop() override { state_->running = false; }

  [[nodiscard]] int64_t NowNanoseconds() const override {
    return state_->now_ns;
  }

 private:
  std::shared_ptr<VsyncState> state_;
};

class Target final : public LeaseTarget {
 public:
  void ReleaseLease(uint64_t epoch, int32_t index,
                    std::optional<int64_t> render_time_ns) override {
    EXPECT_EQ(epoch, 0U);
    EXPECT_EQ(index, 1);
    releases.push_back(render_time_ns);
  }

  std::vector<std::optional<int64_t>> releases;
};

class FrameList final : public VideoFrameSource {
 public:
  std::optional<DecodedVideoFrame> TakeDueFrame(
      MediaTime time) noexcept override {
    static_cast<void>(time);
    return std::nullopt;
  }

  std::optional<DecodedVideoFrame> TakeDueFrameAhead(
      TimeDelta lead, MediaTime fallback) noexcept override {
    static_cast<void>(fallback);
    last_lead = lead;
    ++takes;
    return std::exchange(next, std::nullopt);
  }

  void OnFrameRefused(const DecodedVideoFrame& frame) noexcept override {
    static_cast<void>(frame);
    ++refused;
  }

  std::optional<DecodedVideoFrame> next;
  TimeDelta last_lead = TimeDelta::Unknown();
  int takes = 0;
  int refused = 0;
};

class VideoSinkTest : public ::testing::Test {
 protected:
  VideoSinkTest() : sink_(std::make_unique<FakeVsync>(vsync_)) {}

  DecodedVideoFrame Frame() {
    DecodedVideoFrame frame;
    frame.format = PixelFormat::kOpaque;
    frame.storage =
        std::make_shared<const OutputLease>(sequence_, target_, 0, 1);
    return frame;
  }

  void Vsync(int64_t frame_time_ns, int64_t now_ns) {
    vsync_->now_ns = now_ns;
    vsync_->callback(frame_time_ns);
    sequence_->Drain();
  }

  std::shared_ptr<VsyncState> vsync_ = std::make_shared<VsyncState>();
  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::shared_ptr<Target> target_ = std::make_shared<Target>();
  std::shared_ptr<FrameList> frames_ = std::make_shared<FrameList>();
  AndroidVideoSink sink_;
};

TEST_F(VideoSinkTest, TakesTheFrameForTheNextVsyncAndTimesItsRelease) {
  ASSERT_TRUE(sink_.Start(frames_).ok());
  Vsync(kStartNs, kStartNs);
  frames_->next = Frame();
  Vsync(kStartNs + kPeriodNs, kStartNs + kPeriodNs + 2'000'000);
  EXPECT_EQ(frames_->takes, 2);
  EXPECT_EQ(frames_->last_lead, TimeDelta::FromMicroseconds(18'000));
  const int64_t target = kStartNs + (2 * kPeriodNs);
  EXPECT_EQ(
      target_->releases,
      (std::vector<std::optional<int64_t>>{target - (kPeriodNs * 8 / 10)}));
}

TEST_F(VideoSinkTest, AimsPastAVsyncThatHasAlreadyGone) {
  ASSERT_TRUE(sink_.Start(frames_).ok());
  Vsync(kStartNs, kStartNs);
  Vsync(kStartNs + kPeriodNs, kStartNs + (3 * kPeriodNs) + 5'000'000);
  EXPECT_EQ(frames_->last_lead, TimeDelta::FromMicroseconds(15'000));
}

TEST_F(VideoSinkTest, KeepsTheShortestMeasuredPeriodAcrossSkippedCallbacks) {
  ASSERT_TRUE(sink_.Start(frames_).ok());
  Vsync(kStartNs, kStartNs);
  Vsync(kStartNs + kPeriodNs, kStartNs + kPeriodNs);
  Vsync(kStartNs + (3 * kPeriodNs), kStartNs + (3 * kPeriodNs));
  EXPECT_EQ(frames_->last_lead, TimeDelta::FromMicroseconds(20'000));
}

TEST_F(VideoSinkTest, RefusesAFrameThatIsNotACodecBuffer) {
  ASSERT_TRUE(sink_.Start(frames_).ok());
  DecodedVideoFrame frame;
  frame.format = PixelFormat::kI420;
  frames_->next = frame;
  Vsync(kStartNs, kStartNs);
  EXPECT_EQ(frames_->refused, 1);
}

TEST_F(VideoSinkTest, StopsItsVsyncAndTakesNoMoreFrames) {
  ASSERT_TRUE(sink_.Start(frames_).ok());
  EXPECT_FALSE(sink_.Start(frames_).ok());
  ASSERT_TRUE(sink_.Stop().ok());
  EXPECT_FALSE(vsync_->running);
  Vsync(kStartNs, kStartNs);
  EXPECT_EQ(frames_->takes, 0);
  EXPECT_EQ(frames_.use_count(), 1);
  EXPECT_EQ(sink_.Start(frames_).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_FALSE(vsync_->running);
}

TEST_F(VideoSinkTest, ReportsAVsyncThatCannotStartAndChecksBounds) {
  vsync_->start_status = absl::InternalError("no looper");
  EXPECT_EQ(sink_.Start(frames_).code(), absl::StatusCode::kInternal);
  EXPECT_EQ(frames_.use_count(), 1);
  EXPECT_FALSE(sink_.Start(nullptr).ok());
  EXPECT_TRUE(
      sink_.SetBounds({.x = 0, .y = 0, .width = 1, .height = 1, .z_order = 0})
          .ok());
  EXPECT_FALSE(
      sink_.SetBounds({.x = 0, .y = 0, .width = -1, .height = 1, .z_order = 0})
          .ok());
}

}
}
