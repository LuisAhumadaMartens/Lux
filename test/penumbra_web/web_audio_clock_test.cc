#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <ostream>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "fake_frame_output.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/audio_ring.h"
#include "penumbra/reference_player/media_clock.h"
#include "penumbra/web/webcodecs/frame_output.h"
#include "penumbra/web/webcodecs/web_audio_sink.h"

namespace penumbra::web {
namespace {

constexpr int32_t kRate = 48'000;
constexpr int32_t kChannels = 2;
constexpr int64_t kQuantumFrames = 128;
constexpr int64_t kLowWatermarkFrames = kRate / 10;
constexpr int64_t kTargetFrames = kRate / 5;
constexpr int64_t kStartMicros = 1'000'000;
constexpr int64_t kStepMicros = 100;
constexpr int64_t kFreeRunMicros = 44'000;
constexpr int64_t kMessageMicros = 500;
constexpr int64_t kDeviceDelayMicros = 32'000;
constexpr int64_t kPlayedSeconds = 12;
constexpr int64_t kMediaSeconds = 14;
constexpr int64_t kChunkFrames = kRate / 10;
constexpr int64_t kSampleEveryMicros = 1'000;
constexpr int64_t kSettleMicros = 1'000'000;
constexpr int64_t kSettledBoundMicros = 5'000;
constexpr float kSample = 0.25F;

struct Timing {
  int64_t device_buffer_frames = 0;
  int64_t first_write_micros = 0;
  int64_t stalled_demand = 0;
  int64_t stall_micros = 0;
  int64_t stall_count = 1;
  int64_t demand_phase_step_us = 0;

  friend std::ostream& operator<<(std::ostream& stream, const Timing& timing) {
    return stream << "device buffer of " << timing.device_buffer_frames
                  << " frames, first write after " << timing.first_write_micros
                  << " us, stall count " << timing.stall_count
                  << " from demand " << timing.stalled_demand << ", "
                  << timing.stall_micros << " us late, demand phase step "
                  << timing.demand_phase_step_us << " us";
  }
};

struct PendingDemand {
  int64_t due_us = 0;
  AudioDemand demand;
};

struct PendingWrite {
  int64_t due_us = 0;
  int64_t media_frame = 0;
  int64_t frames = 0;
};

struct Queued {
  int64_t media_frame = 0;
  int64_t frames = 0;
};

struct Rendered {
  int64_t context_frame = 0;
  int64_t media_frame = 0;
  bool silent = false;
};

class WebAudioClockTest : public testing::TestWithParam<Timing> {
 protected:
  void SetUp() override {
    ring_ = std::make_shared<AudioRing>(
        kChannels, static_cast<size_t>(kRate) * kMediaSeconds, kRate, false,
        [this] { return now_us_; });
    const std::vector<float> chunk(
        static_cast<size_t>(kChunkFrames) * kChannels, kSample);
    for (int64_t frame = 0; frame < kRate * kMediaSeconds;
         frame += kChunkFrames) {
      ASSERT_EQ(
          ring_->Push(chunk,
                      MediaTime::FromMicroseconds(frame * 1'000'000 / kRate),
                      1'000'000.0 / kRate),
          static_cast<size_t>(kChunkFrames));
    }
    clock_.Reset(MediaTime::Zero(), now_us_);
    clock_.SetRate(1.0, now_us_);
    clock_.SetPaused(false, now_us_);
    auto driver = output_->CreateAudioOutputDriver();
    ASSERT_TRUE(driver.ok());
    audio_ = output_->Audio().back();
    sink_ = std::make_unique<WebAudioSink>(
        std::move(*driver),
        [this](PortError error) { errors_.push_back(std::move(error)); });
    AudioInfo format;
    format.sample_rate = kRate;
    format.channel_count = kChannels;
    format.sample_format = SampleFormat::kF32;
    ASSERT_TRUE(sink_->Start(format, ring_).ok());
    sink_->Resume();
    audio_->sink->OnStateChanged(audio_->state, "");
    ASSERT_EQ(audio_->state, AudioOutputState::kRunning);
  }

  void TearDown() override {
    if (sink_ != nullptr) {
      static_cast<void>(sink_->Stop());
    }
  }

  [[nodiscard]] static int64_t BufferMicros() {
    return GetParam().device_buffer_frames * 1'000'000 / kRate;
  }

  [[nodiscard]] bool DemandIsStalled() const {
    const int64_t since_stall = demands_sent_ - GetParam().stalled_demand;
    return GetParam().stalled_demand > 0 && since_stall >= 0 &&
           since_stall < GetParam().stall_count;
  }

  void RenderQuantum() {
    while (!writes_.empty() && writes_.front().due_us <= now_us_) {
      const PendingWrite write = writes_.front();
      writes_.pop_front();
      const int64_t frames = std::min(write.frames, wanted_frames_);
      if (frames > 0) {
        queue_.push_back({.media_frame = write.media_frame, .frames = frames});
        queued_frames_ += frames;
      }
      wanted_frames_ = 0;
    }
    const int64_t played = std::min(kQuantumFrames, queued_frames_);
    rendered_.push_back(
        {.context_frame = rendered_frames_,
         .media_frame = played > 0 ? queue_.front().media_frame : 0,
         .silent = played == 0});
    int64_t left = played;
    while (left > 0) {
      Queued& front = queue_.front();
      const int64_t used = std::min(left, front.frames);
      front.media_frame += used;
      front.frames -= used;
      left -= used;
      if (front.frames == 0) {
        queue_.pop_front();
      }
    }
    queued_frames_ -= played;
    rendered_frames_ += kQuantumFrames;
    audio_->context_time_s = static_cast<double>(rendered_frames_) / kRate;
    if (wanted_frames_ != 0 || queued_frames_ >= kLowWatermarkFrames) {
      return;
    }
    wanted_frames_ = kTargetFrames - queued_frames_;
    ++demands_sent_;
    const int64_t stall = DemandIsStalled() ? GetParam().stall_micros : 0;
    const int64_t phase_us =
        (demands_sent_ * GetParam().demand_phase_step_us) % BufferMicros();
    demands_.push_back(
        {.due_us = now_us_ + kMessageMicros + stall + phase_us,
         .demand = {
             .epoch = audio_->epoch,
             .frames_wanted = wanted_frames_,
             .frames_queued = queued_frames_,
             .context_time_s = audio_->context_time_s,
             .output_delay_s =
                 (static_cast<double>(GetParam().device_buffer_frames) /
                  kRate) +
                 (static_cast<double>(kDeviceDelayMicros) / 1'000'000.0)}});
  }

  void RunDeviceCallback() {
    delivered_frames_ += GetParam().device_buffer_frames;
    while (rendered_frames_ < delivered_frames_) {
      RenderQuantum();
    }
  }

  void AnswerDemand(AudioDemand demand) {
    const size_t writes = audio_->writes.size();
    demand.output_delay_s -=
        std::max(audio_->context_time_s - demand.context_time_s, 0.0);
    audio_->sink->OnDemand(demand);
    if (audio_->writes.size() == writes) {
      return;
    }
    const auto frames =
        static_cast<int64_t>(audio_->writes.back().second.size()) / kChannels;
    const int64_t transit =
        written_frames_ == 0 ? GetParam().first_write_micros : kMessageMicros;
    writes_.push_back({.due_us = now_us_ + transit,
                       .media_frame = written_frames_,
                       .frames = frames});
    written_frames_ += frames;
    FeedClock();
    if (DemandIsStalled()) {
      stalled_latencies_.push_back(latency_);
      settle_from_us_ = now_us_;
      settled_samples_ = 0;
      worst_settled_us_ = 0;
    }
  }

  void FeedClock() {
    const AudioReadRecord record = ring_->LatestRead();
    if (record.sequence == sequence_ || !record.media_time.is_finite()) {
      return;
    }
    sequence_ = record.sequence;
    TimeDelta latency = TimeDelta::Unknown();
    const absl::StatusOr<TimeDelta> reported = sink_->GetOutputLatency();
    if (reported.ok()) {
      latency = *reported;
    }
    const AudioClockUpdate update{.media_time = record.media_time,
                                  .output_latency = latency,
                                  .audio_offset = TimeDelta::Zero(),
                                  .observed_at_us = record.observed_at_us};
    if (engaged_ &&
        clock_.SlewForAudioRead(update, now_us_, record.media_rate, latency_,
                                sink_->OutputLatencyIncludesQueue())) {
      ++slews_;
    }
    latency_ = latency;
    clock_.UpdateAudio(update, now_us_, record.media_rate);
    engaged_ = true;
  }

  [[nodiscard]] std::optional<int64_t> HeardMicros() const {
    const double context_frame =
        static_cast<double>(now_us_ - kStartMicros - kFreeRunMicros -
                            kDeviceDelayMicros) *
        kRate / 1'000'000.0;
    if (context_frame < 0.0) {
      return std::nullopt;
    }
    const auto index = static_cast<size_t>(context_frame / kQuantumFrames);
    if (index >= rendered_.size() || rendered_[index].silent) {
      return std::nullopt;
    }
    const Rendered& quantum = rendered_[index];
    const double media_frame =
        static_cast<double>(quantum.media_frame) +
        (context_frame - static_cast<double>(quantum.context_frame));
    return std::llround(media_frame * 1'000'000.0 / kRate);
  }

  void Play() {
    const int64_t audio_start_us = kStartMicros + kFreeRunMicros;
    const int64_t end_us = audio_start_us + (kPlayedSeconds * 1'000'000);
    int64_t next_callback_us = audio_start_us;
    int64_t next_sample_us = audio_start_us;
    for (now_us_ = kStartMicros; now_us_ < end_us; now_us_ += kStepMicros) {
      if (now_us_ >= next_callback_us) {
        RunDeviceCallback();
        const int64_t delivered_us = delivered_frames_ * 1'000'000 / kRate;
        next_callback_us = audio_start_us + delivered_us;
      }
      while (!demands_.empty() && demands_.front().due_us <= now_us_) {
        const AudioDemand demand = demands_.front().demand;
        demands_.pop_front();
        AnswerDemand(demand);
      }
      if (now_us_ < next_sample_us) {
        continue;
      }
      next_sample_us += kSampleEveryMicros;
      const std::optional<int64_t> heard = HeardMicros();
      if (!heard.has_value()) {
        continue;
      }
      const int64_t error_us = clock_.Now(now_us_).InMicroseconds() - *heard;
      if (now_us_ - settle_from_us_ >= kSettleMicros) {
        if (settled_samples_ == 0) {
          EXPECT_LT(now_us_ - settle_from_us_ - kSettleMicros,
                    kSampleEveryMicros);
        }
        ++settled_samples_;
        worst_settled_us_ = std::max(worst_settled_us_, std::abs(error_us));
      }
      last_error_us_ = error_us;
    }
  }

  int64_t now_us_ = kStartMicros;
  std::shared_ptr<test::FakeFrameOutput> output_ =
      std::make_shared<test::FakeFrameOutput>();
  std::shared_ptr<test::FakeAudioState> audio_;
  std::shared_ptr<AudioRing> ring_;
  MediaClock clock_;
  std::unique_ptr<WebAudioSink> sink_;
  std::vector<PortError> errors_;
  std::deque<PendingDemand> demands_;
  std::deque<PendingWrite> writes_;
  std::deque<Queued> queue_;
  std::vector<Rendered> rendered_;
  int64_t rendered_frames_ = 0;
  int64_t delivered_frames_ = 0;
  int64_t queued_frames_ = 0;
  int64_t wanted_frames_ = 0;
  int64_t written_frames_ = 0;
  int64_t demands_sent_ = 0;
  uint64_t sequence_ = 0;
  TimeDelta latency_ = TimeDelta::Unknown();
  bool engaged_ = false;
  int slews_ = 0;
  int64_t settle_from_us_ = kStartMicros + kFreeRunMicros;
  std::vector<TimeDelta> stalled_latencies_;
  int64_t settled_samples_ = 0;
  int64_t worst_settled_us_ = 0;
  int64_t last_error_us_ = 0;
};

TEST_P(WebAudioClockTest, TheClockStaysWithTheSoundTheWorkletPlays) {
  Play();
  ASSERT_EQ(stalled_latencies_.size(),
            GetParam().stalled_demand > 0 ? GetParam().stall_count : 0);
  if (stalled_latencies_.size() == 2) {
    EXPECT_TRUE(stalled_latencies_.front().is_finite());
    EXPECT_EQ(stalled_latencies_.front(), stalled_latencies_.back());
  }
  EXPECT_GT(settled_samples_, 0);
  EXPECT_TRUE(errors_.empty());
  EXPECT_GT(written_frames_, kRate * (kPlayedSeconds - 1));
  EXPECT_LE(worst_settled_us_, kSettledBoundMicros);
  EXPECT_LE(std::abs(last_error_us_), kSettledBoundMicros);
  EXPECT_LE(slews_, 1 + GetParam().stall_count);
}

INSTANTIATE_TEST_SUITE_P(Timings, WebAudioClockTest,
                         testing::Values(Timing{.device_buffer_frames = 128,
                                                .first_write_micros = 500,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 128,
                                                .first_write_micros = 40'000,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 500,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 10'000,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 40'000,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 80'000,
                                                .stalled_demand = 0,
                                                .stall_micros = 0},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 500,
                                                .stalled_demand = 20,
                                                .stall_micros = 120'000},
                                         Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 500,
                                                .stalled_demand = 20,
                                                .stall_micros = 120'000,
                                                .stall_count = 2},
                                         Timing{.device_buffer_frames = 1'024,
                                                .first_write_micros = 40'000,
                                                .stalled_demand = 0,
                                                .stall_micros = 0}));

class VariableDemandPhaseTest : public WebAudioClockTest {};

TEST_P(VariableDemandPhaseTest, ReadTimingErrorStaysWithinOneDeviceBuffer) {
  Play();
  EXPECT_TRUE(errors_.empty());
  EXPECT_GT(written_frames_, kRate * (kPlayedSeconds - 1));
  EXPECT_GE(
      settled_samples_,
      ((kPlayedSeconds - 1) * 1'000'000 - kSettleMicros) / kSampleEveryMicros);
  EXPECT_LE(worst_settled_us_, BufferMicros());
}

INSTANTIATE_TEST_SUITE_P(Timings, VariableDemandPhaseTest,
                         testing::Values(Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 500,
                                                .stalled_demand = 0,
                                                .stall_micros = 0,
                                                .demand_phase_step_us = 2'300},
                                         Timing{
                                             .device_buffer_frames = 480,
                                             .first_write_micros = 500,
                                             .stalled_demand = 0,
                                             .stall_micros = 0,
                                             .demand_phase_step_us = 7'700}));

}
}
