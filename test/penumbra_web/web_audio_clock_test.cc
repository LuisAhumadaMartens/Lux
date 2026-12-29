#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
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
    TopUpRing();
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

  [[nodiscard]] virtual int64_t RingLeadFrames() const {
    return kRate * kMediaSeconds;
  }

  void TopUpRing() {
    const std::vector<float> chunk(
        static_cast<size_t>(kChunkFrames) * kChannels, kSample);
    while (pushed_frames_ < kRate * kMediaSeconds &&
           static_cast<int64_t>(ring_->BufferedFrames()) < RingLeadFrames()) {
      const double micros_per_frame = stretch_rate_ * 1'000'000.0 / kRate;
      const auto start_us =
          static_cast<int64_t>(std::llround(pushed_media_us_));
      ASSERT_EQ(ring_->Push(chunk, MediaTime::FromMicroseconds(start_us),
                            micros_per_frame),
                static_cast<size_t>(kChunkFrames));
      segments_.push_back({.output_frame = pushed_frames_,
                           .media_us = static_cast<double>(start_us),
                           .micros_per_frame = micros_per_frame});
      pushed_frames_ += kChunkFrames;
      pushed_media_us_ = static_cast<double>(start_us) +
                         (static_cast<double>(kChunkFrames) * micros_per_frame);
    }
  }

  void ChangeRate(double rate) {
    clock_.SetRate(rate, now_us_);
    stretch_rate_ = rate;
  }

  [[nodiscard]] double MediaMicrosAt(double output_frame) const {
    auto segment = std::ranges::upper_bound(
        segments_, output_frame, std::ranges::less{},
        [](const Segment& candidate) {
          return static_cast<double>(candidate.output_frame);
        });
    if (segment == segments_.begin()) {
      return 0.0;
    }
    --segment;
    return segment->media_us +
           ((output_frame - static_cast<double>(segment->output_frame)) *
            segment->micros_per_frame);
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
    TopUpRing();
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
    const AudioClockUpdate update{
        .media_time = record.media_time,
        .output_latency = latency,
        .audio_offset = TimeDelta::Zero(),
        .observed_at_us = record.observed_at_us,
        .rate_change_at_us = record.rate_change_at_us};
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
    return std::llround(MediaMicrosAt(media_frame));
  }

  void Play() {
    const int64_t audio_start_us = kStartMicros + kFreeRunMicros;
    const int64_t end_us = audio_start_us + (kPlayedSeconds * 1'000'000);
    int64_t next_callback_us = audio_start_us;
    int64_t next_sample_us = audio_start_us;
    auto rate_change = rate_changes_.begin();
    for (now_us_ = kStartMicros; now_us_ < end_us; now_us_ += kStepMicros) {
      if (rate_change != rate_changes_.end() &&
          now_us_ >= audio_start_us + rate_change->at_us) {
        ChangeRate(rate_change->rate);
        ++rate_change;
      }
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
      const int64_t clock_us = clock_.Now(now_us_).InMicroseconds();
      samples_.push_back(
          {.now_us = now_us_, .clock_us = clock_us, .heard_us = *heard});
      const int64_t error_us = clock_us - *heard;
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

  struct Segment {
    int64_t output_frame = 0;
    double media_us = 0.0;
    double micros_per_frame = 0.0;
  };

  struct RateChange {
    int64_t at_us = 0;
    double rate = 1.0;
  };

  struct Sample {
    int64_t now_us = 0;
    int64_t clock_us = 0;
    int64_t heard_us = 0;
  };

  int64_t now_us_ = kStartMicros;
  std::vector<RateChange> rate_changes_;
  std::vector<Segment> segments_;
  std::vector<Sample> samples_;
  double stretch_rate_ = 1.0;
  int64_t pushed_frames_ = 0;
  double pushed_media_us_ = 0.0;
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

class RateChangeTest : public WebAudioClockTest {
 protected:
  static constexpr size_t kWindowSamples = 100;
  static constexpr double kSpeedTolerance = 0.1;

  [[nodiscard]] int64_t RingLeadFrames() const override { return kRate / 4; }
};

TEST_P(RateChangeTest, TheClockFollowsTheSoundAcrossRateChanges) {
  rate_changes_ = {{.at_us = 3'000'000, .rate = 0.5},
                   {.at_us = 6'000'000, .rate = 2.0},
                   {.at_us = 9'000'000, .rate = 1.0}};
  Play();
  EXPECT_TRUE(errors_.empty());
  ASSERT_GT(samples_.size(), kWindowSamples);
  const auto settled = std::ranges::find_if(samples_, [](const Sample& sample) {
    return sample.now_us - kStartMicros - kFreeRunMicros >= kSettleMicros;
  });
  const auto first = static_cast<size_t>(settled - samples_.begin());
  int64_t worst_error_us = 0;
  for (size_t index = first; index < samples_.size(); ++index) {
    worst_error_us =
        std::max(worst_error_us,
                 std::abs(samples_[index].clock_us - samples_[index].heard_us));
  }
  EXPECT_LE(worst_error_us, kSettledBoundMicros);
  for (size_t index = first; index + kWindowSamples < samples_.size();
       ++index) {
    const Sample& from = samples_[index];
    const Sample& to = samples_[index + kWindowSamples];
    const auto wall = static_cast<double>(to.now_us - from.now_us);
    const double clock_speed =
        static_cast<double>(to.clock_us - from.clock_us) / wall;
    const double heard_speed =
        static_cast<double>(to.heard_us - from.heard_us) / wall;
    EXPECT_NEAR(clock_speed, heard_speed, kSpeedTolerance * heard_speed)
        << "at " << from.now_us - kStartMicros << " us";
  }
}

INSTANTIATE_TEST_SUITE_P(Timings, RateChangeTest,
                         testing::Values(Timing{.device_buffer_frames = 480,
                                                .first_write_micros = 500},
                                         Timing{.device_buffer_frames = 128,
                                                .first_write_micros = 500}));

}
}
