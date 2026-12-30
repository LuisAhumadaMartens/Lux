#include "penumbra/web/webcodecs/web_audio_sink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "fake_frame_output.h"
#include "gtest/gtest.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/web/webcodecs/frame_output.h"

namespace penumbra::web {
namespace {

constexpr int32_t kRate = 48'000;
constexpr int32_t kChannels = 2;

class QueueSource final : public AudioSource {
 public:
  void Push(size_t frames, float first = 0.0F) {
    for (size_t i = 0; i < frames * kChannels; ++i) {
      samples_.push_back(first + static_cast<float>(i));
    }
  }

  void SetExtraBytes(size_t extra) { extra_bytes_ = extra; }

  size_t Read(std::span<uint8_t> destination) noexcept override {
    ++reads_;
    last_request_ = destination.size();
    const size_t available = (samples_.size() - cursor_) * sizeof(float);
    const size_t bytes = std::min(destination.size(), available);
    if (bytes > 0) {
      std::memcpy(destination.data(), &samples_[cursor_], bytes);
    }
    cursor_ += bytes / sizeof(float);
    return std::min(destination.size(), bytes + extra_bytes_);
  }

  [[nodiscard]] size_t Reads() const { return reads_; }
  [[nodiscard]] size_t LastRequest() const { return last_request_; }
  [[nodiscard]] size_t QueuedFrames() const {
    return (samples_.size() - cursor_) / kChannels;
  }

 private:
  std::vector<float> samples_;
  size_t cursor_ = 0;
  size_t extra_bytes_ = 0;
  size_t reads_ = 0;
  size_t last_request_ = 0;
};

AudioInfo Format() {
  AudioInfo info;
  info.sample_rate = kRate;
  info.channel_count = kChannels;
  info.sample_format = SampleFormat::kF32;
  return info;
}

AudioDemand MakeDemand(uint64_t epoch, int64_t wanted, int64_t queued,
                       double context_time_s, double output_delay_s = 0.017) {
  return AudioDemand{.epoch = epoch,
                     .frames_wanted = wanted,
                     .frames_queued = queued,
                     .context_time_s = context_time_s,
                     .output_delay_s = output_delay_s};
}

class WebAudioSinkTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_NO_FATAL_FAILURE(CreateSink({})); }

  void CreateSink(AudioOutputSettings settings) {
    auto driver = output_.CreateAudioOutputDriver();
    ASSERT_TRUE(driver.ok());
    state_ = output_.Audio().back();
    source_ = std::make_shared<QueueSource>();
    sink_ = std::make_unique<WebAudioSink>(
        std::move(*driver),
        [this](PortError error) { errors_.push_back(std::move(error)); },
        settings);
  }

  void StartSink(const AudioInfo& format = Format()) {
    ASSERT_TRUE(sink_->Start(format, source_).ok());
  }

  void Send(const AudioDemand& demand) { state_->sink->OnDemand(demand); }

  void PlayMutedWithoutAGesture(const AudioInfo& format = Format()) {
    ASSERT_NO_FATAL_FAILURE(StartSink(format));
    sink_->SetMuted(true);
    state_->allow_resume = false;
    sink_->Resume();
    state_->sink->OnStateChanged(AudioOutputState::kNotAllowed,
                                 "NotAllowedError");
  }

  test::FakeFrameOutput output_;
  std::shared_ptr<test::FakeAudioState> state_;
  std::shared_ptr<QueueSource> source_;
  std::unique_ptr<WebAudioSink> sink_;
  std::vector<PortError> errors_;
};

TEST_F(WebAudioSinkTest, StartOpensTheDriverAtTheStreamFormat) {
  StartSink();
  ASSERT_TRUE(state_->format.has_value());
  EXPECT_EQ(state_->format->sample_rate, kRate);
  EXPECT_EQ(state_->format->channel_count, kChannels);
  EXPECT_EQ(state_->state, AudioOutputState::kSuspended);
}

TEST_F(WebAudioSinkTest, StartOpensTheDriverWithTheDefaultOutputSettings) {
  StartSink();
  ASSERT_TRUE(state_->format.has_value());
  EXPECT_EQ(state_->format->latency_hint, AudioLatencyHint::kPlayback);
  EXPECT_EQ(state_->format->queue_ms, 200);
}

TEST_F(WebAudioSinkTest, StartOpensTheDriverWithTheOutputSettingsItWasGiven) {
  ASSERT_NO_FATAL_FAILURE(CreateSink(
      {.latency_hint = AudioLatencyHint::kInteractive, .queue_ms = 80}));
  StartSink();
  ASSERT_TRUE(state_->format.has_value());
  EXPECT_EQ(state_->format->latency_hint, AudioLatencyHint::kInteractive);
  EXPECT_EQ(state_->format->queue_ms, 80);
}

TEST_F(WebAudioSinkTest, StartKeepsTheQueueLengthWithinWhatTheWorkletHolds) {
  ASSERT_NO_FATAL_FAILURE(CreateSink(
      {.latency_hint = AudioLatencyHint::kBalanced, .queue_ms = 10}));
  StartSink();
  ASSERT_TRUE(state_->format.has_value());
  EXPECT_EQ(state_->format->latency_hint, AudioLatencyHint::kBalanced);
  EXPECT_EQ(state_->format->queue_ms, kMinAudioQueueMs);

  ASSERT_NO_FATAL_FAILURE(CreateSink(
      {.latency_hint = AudioLatencyHint::kBalanced, .queue_ms = 60'000}));
  StartSink();
  ASSERT_TRUE(state_->format.has_value());
  EXPECT_EQ(state_->format->queue_ms, kMaxAudioQueueMs);
}

TEST_F(WebAudioSinkTest, StartRefusesWhatItCannotPlay) {
  EXPECT_EQ(sink_->Start(Format(), nullptr).code(),
            absl::StatusCode::kInvalidArgument);
  AudioInfo silent = Format();
  silent.sample_rate = 0;
  EXPECT_EQ(sink_->Start(silent, source_).code(),
            absl::StatusCode::kInvalidArgument);
  AudioInfo none = Format();
  none.channel_count = 0;
  EXPECT_EQ(sink_->Start(none, source_).code(),
            absl::StatusCode::kInvalidArgument);
  AudioInfo planar = Format();
  planar.sample_format = SampleFormat::kF32Planar;
  EXPECT_EQ(sink_->Start(planar, source_).code(),
            absl::StatusCode::kUnimplemented);
  AudioInfo integer = Format();
  integer.sample_format = SampleFormat::kS16;
  EXPECT_EQ(sink_->Start(integer, source_).code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_FALSE(state_->format.has_value());
  StartSink();
}

TEST_F(WebAudioSinkTest, StartsOnlyOnce) {
  StartSink();
  EXPECT_EQ(sink_->Start(Format(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(WebAudioSinkTest, AFailedOpenClosesTheDriverBeforeRetry) {
  state_->open_status = absl::UnavailableError("the context could not open");
  EXPECT_EQ(sink_->Start(Format(), source_).code(),
            absl::StatusCode::kUnavailable);
  EXPECT_EQ(state_->state, AudioOutputState::kClosed);
  EXPECT_EQ(state_->sink, nullptr);

  state_->open_status = absl::OkStatus();
  StartSink();
  EXPECT_EQ(state_->state, AudioOutputState::kSuspended);
}

TEST_F(WebAudioSinkTest, CannotStartAfterStop) {
  ASSERT_TRUE(sink_->Stop().ok());
  EXPECT_EQ(sink_->Start(Format(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(WebAudioSinkTest, LatencyIsUnknownBeforeTheFirstDemand) {
  StartSink();
  const auto latency = sink_->GetOutputLatency();
  ASSERT_TRUE(latency.ok());
  EXPECT_FALSE(latency->is_finite());
}

TEST_F(WebAudioSinkTest, AnswersADemandWithTheQueuedSamplesAndItsEpoch) {
  StartSink();
  source_->Push(2'400);
  state_->context_time_s = 1.02;

  Send(MakeDemand(1, 4'800, 2'400, 1.0));

  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].first, 1U);
  EXPECT_EQ(state_->writes[0].second.size(), 2'400U * kChannels);
  EXPECT_EQ(state_->writes[0].second[0], 0.0F);
  EXPECT_EQ(state_->writes[0].second[4'799], 4'799.0F);
  EXPECT_EQ(source_->LastRequest(), size_t{4'800} * kChannels * sizeof(float));
  EXPECT_EQ(source_->QueuedFrames(), 0U);
}

TEST_F(WebAudioSinkTest, AddsTheSignedDeviceDelayToTheReportedQueue) {
  StartSink();
  source_->Push(2'400);
  state_->context_time_s = 1.02;

  Send(MakeDemand(1, 4'800, 2'400, 1.0, -0.006));

  const auto latency = sink_->GetOutputLatency();
  ASSERT_TRUE(latency.ok());
  EXPECT_EQ(latency->InMicroseconds(), 44'000);
}

TEST_F(WebAudioSinkTest, AReadsLatencyIsTheLatencyOfItsOwnDemand) {
  StartSink();
  source_->Push(4'800);
  state_->context_time_s = 2.0;
  Send(MakeDemand(1, 2'400, 0, 2.0));
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 17'000);

  state_->context_time_s = 2.05;
  Send(MakeDemand(1, 2'400, 4'800, 2.05));
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 100'000 + 17'000);
}

TEST_F(WebAudioSinkTest, AnEmptyRingWritesNothing) {
  StartSink();
  state_->context_time_s = 1.0;

  Send(MakeDemand(1, 4'800, 0, 1.0));

  EXPECT_TRUE(state_->writes.empty());
  EXPECT_EQ(source_->Reads(), 1U);
  EXPECT_TRUE(errors_.empty());
  EXPECT_TRUE(sink_->GetOutputLatency()->is_unknown());
}

TEST_F(WebAudioSinkTest, EmptyDemandsKeepTheLatencyOfTheLastRead) {
  StartSink();
  source_->Push(10);
  state_->context_time_s = 1.02;
  Send(MakeDemand(0, 4'800, 2'400, 1.0, -0.003));

  Send(MakeDemand(0, 4'800, 0, 2.0));
  EXPECT_TRUE(sink_->OutputLatencyIncludesQueue());
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 47'000);
  Send(MakeDemand(0, 0, 4'800, 2.0));
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 47'000);
}

TEST_F(WebAudioSinkTest, ADemandForNoFramesDoesNotTouchTheRing) {
  StartSink();
  source_->Push(100);

  Send(MakeDemand(1, 0, 0, 0.0));
  Send(MakeDemand(1, -5, 0, 0.0));

  EXPECT_TRUE(state_->writes.empty());
  EXPECT_EQ(source_->Reads(), 0U);
}

TEST_F(WebAudioSinkTest, WaitsForAPositiveDemandFromTheCurrentEpoch) {
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  StartSink();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  sink_->Resume();
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  state_->state = AudioOutputState::kSuspended;
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  state_->state = AudioOutputState::kRunning;

  Send(MakeDemand(0, 480, 0, 0.0));
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  sink_->Resume();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());

  sink_->Flush();
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  Send(MakeDemand(0, 480, 0, 0.0));
  Send(MakeDemand(state_->epoch, 0, 0, 0.0));
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  EXPECT_EQ(source_->Reads(), 1U);
  Send(MakeDemand(state_->epoch, 480, 0, 0.0));
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  EXPECT_EQ(source_->Reads(), 2U);
}

TEST_F(WebAudioSinkTest, MutingAndOutputFailureReleaseTheDemandWait) {
  StartSink();
  sink_->SetMuted(true);
  sink_->Resume();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  sink_->SetMuted(false);
  EXPECT_TRUE(sink_->AwaitingFirstDemand());

  state_->state = AudioOutputState::kFailed;
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  EXPECT_TRUE(sink_->Stop().ok());
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
}

TEST_F(WebAudioSinkTest, QueuedPcmCanPlayOnResumeWithoutANewDemand) {
  StartSink();
  sink_->Resume();
  source_->Push(480);
  Send(MakeDemand(0, 480, 0, 0.0));
  state_->has_pending_frames = true;
  sink_->Pause();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  sink_->Resume();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());

  sink_->Pause();
  state_->has_pending_frames = false;
  sink_->Resume();
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  sink_->Pause();
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
}

TEST_F(WebAudioSinkTest, ReadsNoMoreThanTheFramesWanted) {
  StartSink();
  source_->Push(6'000);

  Send(MakeDemand(1, 4'800, 0, 0.0));

  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].second.size(), 4'800U * kChannels);
  EXPECT_EQ(source_->QueuedFrames(), 1'200U);
}

TEST_F(WebAudioSinkTest, CapsADemandAtOneSecond) {
  StartSink();
  source_->Push(100'000);

  Send(MakeDemand(1, int64_t{1} << 40, 0, 0.0));

  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].second.size(),
            static_cast<size_t>(kRate) * kChannels);
}

TEST_F(WebAudioSinkTest, BoundsTheByteCountForWideHighRateOutput) {
  AudioInfo wide = Format();
  wide.sample_rate = 192'000;
  wide.channel_count = 32;
  ASSERT_TRUE(sink_->Start(wide, source_).ok());
  Send(MakeDemand(0, wide.sample_rate, 0, 0.0));
  EXPECT_GT(source_->LastRequest(), 0U);
  EXPECT_LE(source_->LastRequest(), 1024U * 1024U);
  EXPECT_EQ(source_->LastRequest() % (32 * sizeof(float)), 0U);
}

TEST_F(WebAudioSinkTest, WritesOnlyWholeFrames) {
  StartSink();
  source_->Push(3);
  source_->SetExtraBytes(3);
  Send(MakeDemand(0, 8, 0, 0.0));
  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].second.size(), 3U * kChannels);
}

TEST_F(WebAudioSinkTest, FlushDiscardsAndDropsDemandsOfTheOldEpoch) {
  StartSink();
  source_->Push(1'000);
  Send(MakeDemand(0, 100, 0, 0.0));
  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].first, 0U);

  sink_->Flush();
  EXPECT_EQ(state_->epoch, 1U);
  Send(MakeDemand(0, 100, 0, 0.0));
  EXPECT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(source_->QueuedFrames(), 900U);

  Send(MakeDemand(1, 100, 0, 0.0));
  ASSERT_EQ(state_->writes.size(), 2U);
  EXPECT_EQ(state_->writes[1].first, 1U);
}

TEST_F(WebAudioSinkTest, AFlushForgetsTheLatencyOfEarlierReads) {
  StartSink();
  source_->Push(100);
  Send(MakeDemand(1, 100, 0, 0.0));
  ASSERT_TRUE(sink_->GetOutputLatency()->is_finite());

  sink_->Flush();

  EXPECT_FALSE(sink_->GetOutputLatency()->is_finite());
}

TEST_F(WebAudioSinkTest, ClampsAContextTimeThatRunsBackwards) {
  StartSink();
  source_->Push(100);
  state_->context_time_s = 0.5;

  Send(MakeDemand(1, 100, 2'400, 1.0));

  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 50'000 + 17'000);
}

TEST_F(WebAudioSinkTest, ALatencyThatCannotBeComputedIsUnknown) {
  StartSink();
  for (const double delay : {std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()}) {
    source_->Push(200);
    Send(MakeDemand(1, 100, 0, 0.0));
    ASSERT_TRUE(sink_->GetOutputLatency()->is_finite());
    Send(MakeDemand(1, 100, 0, 0.0, delay));
    EXPECT_TRUE(sink_->GetOutputLatency()->is_unknown());
  }
}

TEST_F(WebAudioSinkTest, UnrepresentableLatencyIsUnknown) {
  StartSink();
  source_->Push(10);
  Send(MakeDemand(0, 10, 0, 0.0, std::numeric_limits<double>::max()));
  EXPECT_TRUE(sink_->GetOutputLatency()->is_unknown());
}

TEST_F(WebAudioSinkTest, FloorsTheLatencyAtTheCurrentRenderPosition) {
  StartSink();
  source_->Push(1);
  state_->context_time_s = 1.5;
  Send(MakeDemand(0, 4'800, 960, 1.0, -0.483));
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 17'000);
}

TEST_F(WebAudioSinkTest, FloorsLatencyAtZeroWhenOutputHasAlreadyPassed) {
  StartSink();
  source_->Push(1);
  Send(MakeDemand(0, 4'800, -10, 1.0, -0.001));
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 0);
}

TEST_F(WebAudioSinkTest, ResumeRunsTheDriverOnce) {
  StartSink();
  sink_->Resume();
  EXPECT_EQ(state_->resumes, 1U);
  EXPECT_EQ(state_->state, AudioOutputState::kRunning);

  sink_->Resume();
  EXPECT_EQ(state_->resumes, 1U);
  EXPECT_TRUE(errors_.empty());
}

TEST_F(WebAudioSinkTest, ANotAllowedResumeReachesTheObserverAndALaterOneRuns) {
  StartSink();
  state_->allow_resume = false;
  sink_->Resume();
  ASSERT_EQ(state_->state, AudioOutputState::kNotAllowed);
  EXPECT_FALSE(sink_->AwaitingFirstDemand());
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed,
                               "NotAllowedError");

  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_EQ(errors_[0].status.code(), absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(errors_[0].category, PortErrorCategory::kPlatform);
  EXPECT_EQ(errors_[0].recovery, RecoveryHint::kTransient);
  EXPECT_NE(errors_[0].status.message().find("NotAllowedError"),
            std::string::npos);

  state_->allow_resume = true;
  sink_->Resume();
  EXPECT_EQ(state_->resumes, 2U);
  EXPECT_EQ(state_->state, AudioOutputState::kRunning);
  state_->sink->OnStateChanged(AudioOutputState::kRunning, "");
  EXPECT_TRUE(sink_->AwaitingFirstDemand());
  EXPECT_EQ(errors_.size(), 1U);
}

TEST_F(WebAudioSinkTest, OnlyAnAudibleNotAllowedResumeIsARefusedStart) {
  EXPECT_FALSE(sink_->StartRefused());
  StartSink();
  EXPECT_FALSE(sink_->StartRefused());
  state_->allow_resume = false;
  sink_->Resume();
  EXPECT_TRUE(sink_->StartRefused());
  sink_->Pause();
  EXPECT_FALSE(sink_->StartRefused());
  sink_->Resume();
  EXPECT_TRUE(sink_->StartRefused());
  sink_->SetMuted(true);
  EXPECT_FALSE(sink_->StartRefused());
  sink_->SetMuted(false);
  EXPECT_FALSE(sink_->StartRefused());
  sink_->Pause();
  state_->allow_resume = true;
  sink_->Resume();
  EXPECT_EQ(state_->state, AudioOutputState::kRunning);
  EXPECT_FALSE(sink_->StartRefused());
}

TEST_F(WebAudioSinkTest, ANotAllowedStateWithoutAMessageStillSaysWhy) {
  StartSink();
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed, "");
  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_FALSE(errors_[0].status.message().empty());
}

TEST_F(WebAudioSinkTest, AWorkletSetupFailureRequiresRecreatingTheOutput) {
  StartSink();
  state_->sink->OnStateChanged(AudioOutputState::kFailed, "module unavailable");
  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_EQ(errors_[0].status.code(), absl::StatusCode::kUnavailable);
  EXPECT_EQ(errors_[0].category, PortErrorCategory::kOutput);
  EXPECT_EQ(errors_[0].recovery, RecoveryHint::kRecreate);
  EXPECT_EQ(errors_[0].status.message(), "module unavailable");
}

TEST_F(WebAudioSinkTest, OtherStateChangesAreNotErrors) {
  StartSink();
  state_->sink->OnStateChanged(AudioOutputState::kSuspended, "");
  state_->sink->OnStateChanged(AudioOutputState::kRunning, "");
  state_->sink->OnStateChanged(AudioOutputState::kClosed, "");
  EXPECT_TRUE(errors_.empty());
}

TEST_F(WebAudioSinkTest, ResumeAndFlushBeforeStartDoNothing) {
  sink_->Resume();
  sink_->Flush();
  EXPECT_EQ(state_->resumes, 0U);
  EXPECT_EQ(state_->epoch, 0U);
}

TEST_F(WebAudioSinkTest, AFailedWriteIsReportedAsAnOutputError) {
  StartSink();
  source_->Push(100);
  state_->write_status = absl::InternalError("the worklet is gone");

  Send(MakeDemand(1, 100, 0, 0.0));

  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_EQ(errors_[0].status.code(), absl::StatusCode::kInternal);
  EXPECT_EQ(errors_[0].category, PortErrorCategory::kOutput);
  EXPECT_EQ(errors_[0].recovery, RecoveryHint::kRecreate);
}

TEST_F(WebAudioSinkTest, StopClosesTheDriverAndIgnoresLaterCallbacks) {
  StartSink();
  source_->Push(100);
  const std::shared_ptr<AudioOutputSink> handler = state_->sink;

  ASSERT_TRUE(sink_->Stop().ok());
  EXPECT_EQ(state_->state, AudioOutputState::kClosed);
  handler->OnDemand(MakeDemand(1, 100, 0, 0.0));
  handler->OnStateChanged(AudioOutputState::kNotAllowed, "late");

  EXPECT_TRUE(state_->writes.empty());
  EXPECT_TRUE(errors_.empty());
  EXPECT_EQ(source_->Reads(), 0U);
  EXPECT_FALSE(sink_->GetOutputLatency()->is_finite());
  EXPECT_TRUE(sink_->Stop().ok());
}

TEST_F(WebAudioSinkTest, StopReleasesTheSource) {
  StartSink();
  const std::weak_ptr<QueueSource> weak = source_;
  source_.reset();
  EXPECT_FALSE(weak.expired());

  ASSERT_TRUE(sink_->Stop().ok());

  EXPECT_TRUE(weak.expired());
}

TEST_F(WebAudioSinkTest, DestroyingTheSinkClosesTheDriver) {
  StartSink();
  const std::shared_ptr<AudioOutputSink> handler = state_->sink;

  sink_.reset();

  EXPECT_EQ(state_->state, AudioOutputState::kClosed);
  handler->OnDemand(MakeDemand(1, 100, 0, 0.0));
  EXPECT_TRUE(state_->writes.empty());
}

TEST_F(WebAudioSinkTest, ResumeAfterStopDoesNotReachTheDriver) {
  StartSink();
  ASSERT_TRUE(sink_->Stop().ok());
  sink_->Resume();
  sink_->Flush();
  EXPECT_EQ(state_->resumes, 0U);
  EXPECT_EQ(state_->epoch, 0U);
}

TEST_F(WebAudioSinkTest, AMutedPlayWithoutAGestureIsNotRefused) {
  PlayMutedWithoutAGesture();

  EXPECT_EQ(state_->resumes, 1U);
  EXPECT_EQ(state_->state, AudioOutputState::kNotAllowed);
  EXPECT_TRUE(errors_.empty());
  EXPECT_TRUE(sink_->Draining());
}

TEST_F(WebAudioSinkTest, AnUnmutedPlayWithoutAGestureIsStillRefused) {
  StartSink();
  state_->allow_resume = false;
  sink_->Resume();
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed, "");

  ASSERT_EQ(errors_.size(), 1U);
  EXPECT_EQ(errors_[0].status.code(), absl::StatusCode::kPermissionDenied);
  EXPECT_FALSE(sink_->Draining());
  source_->Push(4'800);
  sink_->Drain(0.0);
  sink_->Drain(50.0);
  EXPECT_EQ(source_->Reads(), 0U);
}

TEST_F(WebAudioSinkTest, AMutedSinkDoesNotDrainBeforePlay) {
  StartSink();
  sink_->SetMuted(true);
  source_->Push(4'800);

  sink_->Drain(0.0);
  sink_->Drain(50.0);

  EXPECT_FALSE(sink_->Draining());
  EXPECT_EQ(source_->Reads(), 0U);
}

TEST_F(WebAudioSinkTest, DrainingReadsTheElapsedFramesAndDiscardsThem) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);

  sink_->Drain(1'000.0);
  EXPECT_EQ(source_->Reads(), 0U);
  EXPECT_FALSE(sink_->GetOutputLatency()->is_finite());

  sink_->Drain(1'020.0);

  EXPECT_EQ(source_->Reads(), 1U);
  EXPECT_EQ(source_->LastRequest(), size_t{960} * kChannels * sizeof(float));
  EXPECT_EQ(source_->QueuedFrames(), static_cast<size_t>(kRate) - 960U);
  EXPECT_TRUE(state_->writes.empty());
  EXPECT_FALSE(sink_->OutputLatencyIncludesQueue());
  EXPECT_EQ(*sink_->GetOutputLatency(), TimeDelta::Zero());
}

TEST_F(WebAudioSinkTest, DrainingCarriesPartialFramesBetweenTicks) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);
  constexpr double kInterval = 1'000.0 / 60.0;

  sink_->Drain(0.0);
  for (int tick = 1; tick <= 60; ++tick) {
    sink_->Drain(kInterval * tick);
  }

  EXPECT_NEAR(static_cast<double>(source_->QueuedFrames()), 0.0, 1.0);
}

TEST_F(WebAudioSinkTest, DrainingCapsALongGapAtAQuarterSecond) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);

  sink_->Drain(0.0);
  sink_->Drain(10'000.0);

  EXPECT_EQ(source_->QueuedFrames(),
            static_cast<size_t>(kRate) - static_cast<size_t>(kRate / 4));
}

TEST_F(WebAudioSinkTest, DrainingReadsALongTickInSeveralTransfers) {
  AudioInfo format = Format();
  format.sample_rate = 192'000;
  format.channel_count = 8;
  ASSERT_NO_FATAL_FAILURE(PlayMutedWithoutAGesture(format));
  source_->Push(size_t{48'000} * 8 / kChannels);

  sink_->Drain(0.0);
  sink_->Drain(250.0);

  EXPECT_EQ(source_->Reads(), 2U);
  EXPECT_EQ(source_->QueuedFrames(), 0U);
  EXPECT_EQ(sink_->GetOutputLatency()->InMicroseconds(), 0);
}

TEST_F(WebAudioSinkTest, DrainingStopsWhenTheRingRunsShort) {
  AudioInfo format = Format();
  format.sample_rate = 192'000;
  format.channel_count = 16;
  ASSERT_NO_FATAL_FAILURE(PlayMutedWithoutAGesture(format));
  source_->Push(size_t{20'000} * 16 / kChannels);

  sink_->Drain(0.0);
  sink_->Drain(250.0);

  EXPECT_EQ(source_->Reads(), 2U);
  EXPECT_EQ(source_->QueuedFrames(), 0U);
}

TEST_F(WebAudioSinkTest, DrainingStartsAgainFromATimestampThatRunsBackwards) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);

  sink_->Drain(500.0);
  sink_->Drain(100.0);
  EXPECT_EQ(source_->Reads(), 0U);
  sink_->Drain(110.0);

  EXPECT_EQ(source_->QueuedFrames(), static_cast<size_t>(kRate) - 480U);
}

TEST_F(WebAudioSinkTest, DrainingIgnoresATimestampThatIsNotFinite) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);

  sink_->Drain(0.0);
  sink_->Drain(std::numeric_limits<double>::quiet_NaN());
  sink_->Drain(std::numeric_limits<double>::infinity());
  sink_->Drain(10.0);

  EXPECT_EQ(source_->Reads(), 1U);
  EXPECT_EQ(source_->QueuedFrames(), static_cast<size_t>(kRate) - 480U);
}

TEST_F(WebAudioSinkTest, AnEmptyRingWhileDrainingKeepsTheLatencyUnknown) {
  PlayMutedWithoutAGesture();

  sink_->Drain(0.0);
  sink_->Drain(20.0);

  EXPECT_EQ(source_->Reads(), 1U);
  EXPECT_FALSE(sink_->GetOutputLatency()->is_finite());
}

TEST_F(WebAudioSinkTest, AFlushWhileDrainingForgetsTheLatencyUntilTheNextTick) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);
  sink_->Drain(0.0);
  sink_->Drain(20.0);
  ASSERT_EQ(*sink_->GetOutputLatency(), TimeDelta::Zero());

  sink_->Flush();
  EXPECT_FALSE(sink_->GetOutputLatency()->is_finite());

  sink_->Drain(40.0);
  EXPECT_EQ(*sink_->GetOutputLatency(), TimeDelta::Zero());
  EXPECT_EQ(source_->QueuedFrames(), static_cast<size_t>(kRate) - 1'920U);
}

TEST_F(WebAudioSinkTest, ARunningContextIsNotDrained) {
  StartSink();
  sink_->SetMuted(true);
  sink_->Resume();
  ASSERT_EQ(state_->state, AudioOutputState::kRunning);
  source_->Push(4'800);

  sink_->Drain(0.0);
  sink_->Drain(50.0);

  EXPECT_FALSE(sink_->Draining());
  EXPECT_EQ(source_->Reads(), 0U);
}

TEST_F(WebAudioSinkTest, UnmutingWhileDrainingTriesTheContextWithoutAnError) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);
  sink_->Drain(0.0);
  sink_->Drain(20.0);

  sink_->SetMuted(false);
  EXPECT_EQ(state_->resumes, 2U);
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed,
                               "NotAllowedError");

  EXPECT_TRUE(errors_.empty());
  EXPECT_TRUE(sink_->Draining());
  sink_->Drain(40.0);
  EXPECT_EQ(source_->QueuedFrames(), static_cast<size_t>(kRate) - 1'920U);

  sink_->Resume();
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed, "");
  EXPECT_EQ(state_->resumes, 3U);
  EXPECT_TRUE(errors_.empty());
}

TEST_F(WebAudioSinkTest, AnAllowedResumeAfterAnUnmuteSwitchesToTheWorklet) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);
  sink_->Drain(0.0);
  sink_->Drain(20.0);
  sink_->SetMuted(false);
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed, "");

  state_->allow_resume = true;
  sink_->Resume();
  ASSERT_EQ(state_->state, AudioOutputState::kRunning);
  state_->sink->OnStateChanged(AudioOutputState::kRunning, "");
  EXPECT_FALSE(sink_->Draining());
  const size_t queued = source_->QueuedFrames();
  sink_->Drain(40.0);
  EXPECT_EQ(source_->QueuedFrames(), queued);

  Send(MakeDemand(1, 480, 0, 1.0));

  ASSERT_EQ(state_->writes.size(), 1U);
  EXPECT_EQ(state_->writes[0].second.size(), 480U * kChannels);
  EXPECT_EQ(state_->writes[0].second.front(),
            static_cast<float>(960 * kChannels));
  EXPECT_EQ(*sink_->GetOutputLatency(), TimeDelta::FromMilliseconds(17));
  EXPECT_TRUE(errors_.empty());
}

TEST_F(WebAudioSinkTest, AnUnmuteThatStartsTheContextStopsTheDrain) {
  PlayMutedWithoutAGesture();
  state_->allow_resume = true;

  sink_->SetMuted(false);

  EXPECT_EQ(state_->resumes, 2U);
  EXPECT_EQ(state_->state, AudioOutputState::kRunning);
  EXPECT_FALSE(sink_->Draining());
}

TEST_F(WebAudioSinkTest, UnmutingBeforePlayDoesNotStartTheContext) {
  StartSink();
  sink_->SetMuted(true);
  sink_->SetMuted(false);
  EXPECT_EQ(state_->resumes, 0U);
}

TEST_F(WebAudioSinkTest, MutingAgainKeepsDrainingAfterARefusedUnmute) {
  PlayMutedWithoutAGesture();
  sink_->SetMuted(false);
  state_->sink->OnStateChanged(AudioOutputState::kNotAllowed, "");
  sink_->SetMuted(true);

  EXPECT_TRUE(sink_->Draining());
  EXPECT_EQ(state_->resumes, 2U);
  EXPECT_TRUE(errors_.empty());
}

TEST_F(WebAudioSinkTest, DrainAndMuteAfterStopDoNothing) {
  PlayMutedWithoutAGesture();
  source_->Push(kRate);
  ASSERT_TRUE(sink_->Stop().ok());

  sink_->Drain(0.0);
  sink_->Drain(20.0);
  sink_->SetMuted(false);

  EXPECT_FALSE(sink_->Draining());
  EXPECT_EQ(source_->Reads(), 0U);
  EXPECT_EQ(state_->resumes, 1U);
}

}
}
