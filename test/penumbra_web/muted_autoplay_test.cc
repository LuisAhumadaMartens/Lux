#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "fake_frame_output.h"
#include "gtest/gtest.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/audio_ring.h"
#include "penumbra/reference_player/media_clock.h"
#include "penumbra/web/webcodecs/canvas_video_sink.h"
#include "penumbra/web/webcodecs/frame_output.h"
#include "penumbra/web/webcodecs/web_audio_sink.h"

namespace penumbra::web {
namespace {

constexpr int32_t kRate = 48'000;
constexpr int32_t kChannels = 2;
constexpr int64_t kStartMicros = 1'000'000;
constexpr int64_t kTickMicros = 16'667;
constexpr int64_t kFrameMicros = 40'000;
constexpr int64_t kChunkMicros = 100'000;
constexpr int64_t kMediaMicros = 5'000'000;
constexpr int64_t kAudioSlewMicros = 300'000;
constexpr int64_t kLatencyChangeMicros = 1'000;
constexpr int64_t kLatencyAgreementMicros = 5'000;
constexpr int64_t kMaxStepErrorMicros = 40'000;
constexpr int64_t kTicksPerSecond = 60;
constexpr double kLowWatermarkSeconds = 0.1;
constexpr double kTargetSeconds = 0.2;
constexpr double kBaseLatencySeconds = 0.005;
constexpr double kOutputLatencySeconds = 0.012;
constexpr float kSample = 0.25F;

class DueFrames final : public VideoFrameSource {
 public:
  std::optional<DecodedVideoFrame> TakeDueFrame(
      MediaTime time) noexcept override {
    std::optional<DecodedVideoFrame> due;
    while (!queue.empty() && queue.front().presentation_time <= time) {
      due = std::move(queue.front());
      queue.pop_front();
    }
    return due;
  }

  void OnFrameRefused(const DecodedVideoFrame& frame) noexcept override {
    static_cast<void>(frame);
    ++refused;
  }

  std::deque<DecodedVideoFrame> queue;
  size_t refused = 0;
};

class MutedAutoplayTest : public testing::Test {
 protected:
  void SetUp() override {
    ring_ =
        std::make_shared<AudioRing>(kChannels, static_cast<size_t>(kRate) * 6,
                                    kRate, false, [this] { return now_us_; });
    const std::vector<float> chunk(
        static_cast<size_t>(kRate * kChunkMicros / 1'000'000) * kChannels,
        kSample);
    for (int64_t start = 0; start < kMediaMicros; start += kChunkMicros) {
      ASSERT_EQ(ring_->Push(chunk, MediaTime::FromMicroseconds(start),
                            1'000'000.0 / kRate),
                chunk.size() / kChannels);
    }

    clock_.Reset(MediaTime::Zero(), now_us_);
    clock_.SetRate(1.0, now_us_);
    clock_.SetPaused(false, now_us_);

    auto audio_driver = output_->CreateAudioOutputDriver();
    ASSERT_TRUE(audio_driver.ok());
    audio_ = output_->Audio().back();
    audio_sink_ = std::make_unique<WebAudioSink>(
        std::move(*audio_driver),
        [this](PortError error) { errors_.push_back(std::move(error)); });
    AudioInfo format;
    format.sample_rate = kRate;
    format.channel_count = kChannels;
    format.sample_format = SampleFormat::kF32;
    ASSERT_TRUE(audio_sink_->Start(format, ring_).ok());

    auto canvas_driver = output_->CreateCanvasDriver();
    ASSERT_TRUE(canvas_driver.ok());
    canvas_ = output_->Canvases().back();
    video_sink_ = std::make_unique<CanvasVideoSink>(
        std::move(*canvas_driver),
        [this]() -> std::optional<MediaClockReading> {
          return MediaClockReading{.time = clock_.Now(now_us_),
                                   .rate = clock_.Rate()};
        });
    frames_ = std::make_shared<DueFrames>();
    for (int64_t pts = 0; pts < kMediaMicros; pts += kFrameMicros) {
      DecodedVideoFrame frame;
      frame.format = PixelFormat::kOpaque;
      frame.presentation_time = MediaTime::FromMicroseconds(pts);
      frame.duration = TimeDelta::FromMicroseconds(kFrameMicros);
      frame.width = 320;
      frame.height = 180;
      frame.storage = MakeFrameStorage(output_, output_->AddFrame());
      frames_->queue.push_back(std::move(frame));
    }
    ASSERT_TRUE(video_sink_->Start(frames_).ok());
    previous_media_us_ = clock_.Now(now_us_).InMicroseconds();
  }

  void TearDown() override {
    if (video_sink_ != nullptr) {
      static_cast<void>(video_sink_->Stop());
    }
    if (audio_sink_ != nullptr) {
      static_cast<void>(audio_sink_->Stop());
    }
  }

  void NotifyAudioState() const {
    audio_->sink->OnStateChanged(audio_->state, "");
  }

  void Play() {
    audio_sink_->Resume();
    NotifyAudioState();
  }

  void SetMuted(bool muted) {
    audio_sink_->SetMuted(muted);
    NotifyAudioState();
  }

  void RunWorklet() {
    const double tick_s = static_cast<double>(kTickMicros) / 1'000'000.0;
    audio_->context_time_s += tick_s;
    const double played = std::min(worklet_frames_, tick_s * kRate);
    worklet_frames_ -= played;
    played_frames_ += played;
    if (in_transit_frames_ > 0.0) {
      if (--transit_ticks_left_ > 0) {
        return;
      }
      worklet_frames_ += in_transit_frames_;
      in_transit_frames_ = 0.0;
    }
    if (worklet_frames_ >= kLowWatermarkSeconds * kRate) {
      return;
    }
    const size_t writes = audio_->writes.size();
    audio_->sink->OnDemand(AudioDemand{
        .epoch = audio_->epoch,
        .frames_wanted =
            std::llround((kTargetSeconds * kRate) - worklet_frames_),
        .frames_queued = std::llround(worklet_frames_),
        .context_time_s = audio_->context_time_s,
        .base_latency_s = kBaseLatencySeconds,
        .output_latency_s = kOutputLatencySeconds});
    if (audio_->writes.size() > writes) {
      const double written =
          static_cast<double>(audio_->writes.back().second.size()) / kChannels;
      if (write_transit_ticks_ > 0) {
        in_transit_frames_ = written;
        transit_ticks_left_ = write_transit_ticks_;
      } else {
        worklet_frames_ += written;
      }
    }
  }

  [[nodiscard]] int64_t HeardMicros() const {
    const double latency_s = kBaseLatencySeconds + kOutputLatencySeconds;
    const double tick_s = static_cast<double>(kTickMicros) / 1'000'000.0;
    const double weight = latency_s / tick_s;
    const double frames =
        played_frames_ - ((played_frames_ - played_before_tick_) * weight);
    return std::llround(frames * 1'000'000.0 / kRate);
  }

  void FeedClock() {
    const AudioReadRecord record = ring_->LatestRead();
    if (record.sequence == audio_sequence_ || !record.media_time.is_finite()) {
      return;
    }
    audio_sequence_ = record.sequence;
    TimeDelta latency = TimeDelta::Unknown();
    const absl::StatusOr<TimeDelta> reported = audio_sink_->GetOutputLatency();
    if (reported.ok()) {
      latency = *reported;
    }
    const AudioClockUpdate update{.media_time = record.media_time,
                                  .output_latency = latency,
                                  .audio_offset = TimeDelta::Zero(),
                                  .observed_at_us = record.observed_at_us};
    if (audio_engaged_ && latency.is_finite() && audio_latency_.is_finite() &&
        std::abs((latency - audio_latency_).InMicroseconds()) >
            kLatencyChangeMicros &&
        !clock_.AudioUpdateAgrees(
            update, now_us_, record.media_rate,
            TimeDelta::FromMicroseconds(kLatencyAgreementMicros))) {
      clock_.SlewAudioLatency(update, now_us_, record.media_rate,
                              TimeDelta::FromMicroseconds(kAudioSlewMicros));
    }
    if (latency.is_finite()) {
      audio_latency_ = latency;
    }
    clock_.UpdateAudio(update, now_us_, record.media_rate);
    audio_engaged_ = true;
    ++audio_updates_;
  }

  void Tick() {
    now_us_ += kTickMicros;
    const double timestamp_ms = static_cast<double>(now_us_) / 1'000.0;
    audio_sink_->Drain(timestamp_ms);
    played_before_tick_ = played_frames_;
    if (audio_->state == AudioOutputState::kRunning) {
      RunWorklet();
    }
    FeedClock();
    canvas_->sink->OnTick(AnimationTick{
        .timestamp_ms = timestamp_ms,
        .interval_ms = static_cast<double>(kTickMicros) / 1'000.0});
    const int64_t media_us = clock_.Now(now_us_).InMicroseconds();
    const int64_t step = media_us - previous_media_us_;
    max_step_error_us_ =
        std::max(max_step_error_us_, std::abs(step - kTickMicros));
    went_backwards_ = went_backwards_ || step < 0;
    previous_media_us_ = media_us;
  }

  double RateOverOneSecond() {
    const int64_t wall_start = now_us_;
    const int64_t media_start = clock_.Now(now_us_).InMicroseconds();
    for (int64_t tick = 0; tick < kTicksPerSecond; ++tick) {
      Tick();
    }
    return static_cast<double>(clock_.Now(now_us_).InMicroseconds() -
                               media_start) /
           static_cast<double>(now_us_ - wall_start);
  }

  [[nodiscard]] bool SoundWasWritten() const {
    return std::any_of(
        audio_->writes.begin(), audio_->writes.end(), [](const auto& write) {
          return std::any_of(write.second.begin(), write.second.end(),
                             [](float sample) { return sample != 0.0F; });
        });
  }

  int64_t now_us_ = kStartMicros;
  std::shared_ptr<test::FakeFrameOutput> output_ =
      std::make_shared<test::FakeFrameOutput>();
  std::shared_ptr<AudioRing> ring_;
  penumbra::MediaClock clock_;
  std::shared_ptr<test::FakeAudioState> audio_;
  std::unique_ptr<WebAudioSink> audio_sink_;
  std::shared_ptr<test::FakeCanvasState> canvas_;
  std::unique_ptr<CanvasVideoSink> video_sink_;
  std::shared_ptr<DueFrames> frames_;
  std::vector<PortError> errors_;
  double worklet_frames_ = 0.0;
  double played_frames_ = 0.0;
  double played_before_tick_ = 0.0;
  double in_transit_frames_ = 0.0;
  int write_transit_ticks_ = 0;
  int transit_ticks_left_ = 0;
  uint64_t audio_sequence_ = 0;
  int64_t audio_updates_ = 0;
  TimeDelta audio_latency_ = TimeDelta::Unknown();
  bool audio_engaged_ = false;
  int64_t previous_media_us_ = 0;
  int64_t max_step_error_us_ = 0;
  bool went_backwards_ = false;
};

TEST_F(MutedAutoplayTest, AMutedPlayerAdvancesAndDrawsWithoutAGesture) {
  audio_->allow_resume = false;
  SetMuted(true);
  Play();
  ASSERT_EQ(audio_->state, AudioOutputState::kNotAllowed);

  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.05);
  const int64_t updates_before = audio_updates_;
  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.02);

  EXPECT_GE(audio_updates_ - updates_before, 55);
  EXPECT_EQ(audio_latency_, TimeDelta::Zero());
  EXPECT_TRUE(errors_.empty());
  EXPECT_TRUE(audio_->writes.empty());
  EXPECT_GE(canvas_->draws.size(), 45U);
  EXPECT_EQ(frames_->refused, 0U);
  EXPECT_FALSE(went_backwards_);
  EXPECT_LT(max_step_error_us_, kMaxStepErrorMicros);
  EXPECT_NEAR(static_cast<double>(clock_.Now(now_us_).InMicroseconds()),
              static_cast<double>(now_us_ - kStartMicros), 60'000.0);
}

TEST_F(MutedAutoplayTest, AnUnmutedPlayerWithoutAGestureIsRefused) {
  audio_->allow_resume = false;
  Play();

  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_EQ(errors_[0].status.code(), absl::StatusCode::kPermissionDenied);
  EXPECT_FALSE(audio_sink_->Draining());
}

TEST_F(MutedAutoplayTest, AnUnmuteAndALaterGesturePlaySoundWithoutAJump) {
  audio_->allow_resume = false;
  SetMuted(true);
  Play();
  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.05);

  SetMuted(false);
  EXPECT_EQ(audio_->resumes, 2U);
  EXPECT_EQ(audio_->state, AudioOutputState::kNotAllowed);
  EXPECT_TRUE(audio_sink_->Draining());
  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.02);
  EXPECT_TRUE(audio_->writes.empty());

  audio_->allow_resume = true;
  Play();
  ASSERT_EQ(audio_->state, AudioOutputState::kRunning);
  EXPECT_FALSE(audio_sink_->Draining());
  const size_t draws_before = canvas_->draws.size();

  for (int64_t tick = 0; tick < kTicksPerSecond && audio_->writes.size() < 2;
       ++tick) {
    Tick();
  }
  ASSERT_EQ(audio_->writes.size(), 2U);
  EXPECT_TRUE(SoundWasWritten());
  EXPECT_LT(max_step_error_us_, kMaxStepErrorMicros);

  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.15);
  EXPECT_NEAR(RateOverOneSecond(), 1.0, 0.02);

  EXPECT_TRUE(errors_.empty());
  EXPECT_GE(canvas_->draws.size() - draws_before, 45U);
  EXPECT_FALSE(went_backwards_);
}

TEST_F(MutedAutoplayTest, AnAudibleStartDoesNotJump) {
  audio_->allow_resume = true;
  Play();
  ASSERT_EQ(audio_->state, AudioOutputState::kRunning);
  for (int64_t tick = 0; tick < 2 * kTicksPerSecond; ++tick) {
    Tick();
  }
  EXPECT_LT(max_step_error_us_, kMaxStepErrorMicros);
}

TEST_F(MutedAutoplayTest, AStartThatReachesTheWorkletLateStaysWithTheSound) {
  for (const int transit_ticks : {0, 1, 2, 3}) {
    SCOPED_TRACE(transit_ticks);
    TearDown();
    now_us_ = kStartMicros;
    output_ = std::make_shared<test::FakeFrameOutput>();
    clock_.Reset(MediaTime::Zero(), now_us_);
    worklet_frames_ = 0.0;
    played_frames_ = 0.0;
    in_transit_frames_ = 0.0;
    audio_sequence_ = 0;
    audio_latency_ = TimeDelta::Unknown();
    audio_engaged_ = false;
    went_backwards_ = false;
    SetUp();
    write_transit_ticks_ = transit_ticks;
    audio_->allow_resume = true;
    Play();
    ASSERT_EQ(audio_->state, AudioOutputState::kRunning);
    int64_t worst_us = 0;
    int64_t worst_settled_us = 0;
    for (int64_t tick = 0; tick < 3 * kTicksPerSecond; ++tick) {
      Tick();
      if (played_frames_ == 0.0) {
        continue;
      }
      const int64_t error_us =
          std::abs(clock_.Now(now_us_).InMicroseconds() - HeardMicros());
      worst_us = std::max(worst_us, error_us);
      if (tick >= kTicksPerSecond) {
        worst_settled_us = std::max(worst_settled_us, error_us);
      }
    }
    ASSERT_GT(played_frames_, kRate);
    EXPECT_LE(worst_us, 60'000);
    EXPECT_LE(worst_settled_us, 5'000);
    EXPECT_FALSE(went_backwards_);
  }
}

}
}
