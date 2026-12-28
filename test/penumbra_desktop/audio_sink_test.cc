#include "penumbra/desktop/audio/audio_sink.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "audio_test_support.h"
#include "penumbra/desktop/audio/audio_renderer.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

using testing::ManualClock;
using testing::RecordingLog;
using testing::RecordingObserver;
using testing::ScriptedSource;
using testing::WaitUntil;

constexpr int32_t kRate = 48000;
constexpr int32_t kChannels = 2;
constexpr int32_t kBufferFrames = 480;
constexpr size_t kChannelCount = 2;
constexpr size_t kSkipFrames = 2000;
constexpr size_t kPlateauOffset = 400;
constexpr size_t kPlateauFrames = 1000;
constexpr float kTransitionSignal = 0.5F;
constexpr int32_t kRampFrames =
    kRate * AudioRendererConfig{}.ramp_milliseconds / 1000;
static_assert(kRampFrames > 1);
constexpr float kMaxTransitionStep =
    (kTransitionSignal / static_cast<float>(kRampFrames)) + 1e-6F;

AudioInfo StereoFloat() {
  AudioInfo info;
  info.sample_rate = kRate;
  info.channel_count = kChannels;
  info.sample_format = SampleFormat::kF32;
  return info;
}

std::vector<float> ReadCapture(const std::string& path) {
  std::vector<float> samples;
  std::ifstream file(path, std::ios::binary);
  float value = 0.0F;
  while (file.read(reinterpret_cast<char*>(&value), sizeof(value))) {
    samples.push_back(value);
  }
  return samples;
}

::testing::AssertionResult HasBoundedTransition(
    std::span<const float> samples) {
  for (size_t index = kChannelCount; index < samples.size(); ++index) {
    const float step =
        std::abs(samples[index] - samples[index - kChannelCount]);
    if (std::isfinite(step) && step <= kMaxTransitionStep) {
      continue;
    }
    return ::testing::AssertionFailure()
           << "frame " << index / kChannelCount << ", channel "
           << index % kChannelCount << ": step " << step << " exceeds "
           << kMaxTransitionStep;
  }
  return ::testing::AssertionSuccess();
}

class DesktopAudioSinkTest : public ::testing::Test {
 protected:
  void SetUp() override {
    capture_path_ =
        (std::filesystem::path(::testing::TempDir()) /
         ("lux_audio_capture_" +
          std::to_string(
              std::chrono::steady_clock::now().time_since_epoch().count()) +
          ".raw"))
            .string();
    SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, capture_path_.c_str());
    SDL_SetHint(SDL_HINT_AUDIO_DISK_TIMESCALE, "0.2");
    source_ = std::make_shared<ScriptedSource>(kChannels, 4);
    log_ = std::make_shared<RecordingLog>();
    observer_ = std::make_shared<RecordingObserver>();
  }

  void TearDown() override {
    sink_.reset();
    std::error_code ignored;
    std::filesystem::remove(capture_path_, ignored);
    SDL_ResetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE);
    SDL_ResetHint(SDL_HINT_AUDIO_DISK_TIMESCALE);
    SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
  }

  [[nodiscard]] AudioSinkOptions Options(
      const std::string& driver = "disk") const {
    AudioSinkOptions options;
    options.driver = driver;
    options.buffer_frames = kBufferFrames;
    options.log = log_;
    options.observer = observer_;
    return options;
  }

  void StartSink(AudioSinkOptions options) {
    sink_ = std::make_unique<DesktopAudioSink>(std::move(options));
    ASSERT_TRUE(sink_->Start(StereoFloat(), source_).ok());
  }

  std::string capture_path_;
  std::shared_ptr<ScriptedSource> source_;
  std::shared_ptr<RecordingLog> log_;
  std::shared_ptr<RecordingObserver> observer_;
  ManualClock clock_;
  std::unique_ptr<DesktopAudioSink> sink_;
};

TEST_F(DesktopAudioSinkTest, StartValidatesItsArguments) {
  DesktopAudioSink sink(Options());
  EXPECT_EQ(sink.Start(StereoFloat(), nullptr).code(),
            absl::StatusCode::kInvalidArgument);
  AudioInfo bad = StereoFloat();
  bad.sample_rate = 0;
  EXPECT_EQ(sink.Start(bad, source_).code(),
            absl::StatusCode::kInvalidArgument);
  bad = StereoFloat();
  bad.channel_count = 0;
  EXPECT_EQ(sink.Start(bad, source_).code(),
            absl::StatusCode::kInvalidArgument);
  bad = StereoFloat();
  bad.sample_format = SampleFormat::kU8;
  EXPECT_EQ(sink.Start(bad, source_).code(), absl::StatusCode::kUnimplemented);
  bad.sample_format = SampleFormat::kF32Planar;
  EXPECT_EQ(sink.Start(bad, source_).code(), absl::StatusCode::kUnimplemented);
  bad = StereoFloat();
  bad.channel_count = 12;
  EXPECT_EQ(sink.Start(bad, source_).code(), absl::StatusCode::kUnimplemented);
  EXPECT_EQ(sink.Pause().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(sink.GetPosition().status().code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(sink.GetOutputLatency()->is_unknown());
}

TEST_F(DesktopAudioSinkTest, StartTwiceOrAfterStopIsAPreconditionFailure) {
  StartSink(Options());
  EXPECT_EQ(sink_->Start(StereoFloat(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(sink_->Stop().ok());
  EXPECT_TRUE(sink_->Stop().ok());
  EXPECT_EQ(sink_->Start(StereoFloat(), source_).code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(DesktopAudioSinkTest, UnknownDeviceNameFailsToStart) {
  AudioSinkOptions options = Options();
  options.device_name = "no such device";
  DesktopAudioSink sink(std::move(options));
  EXPECT_EQ(sink.Start(StereoFloat(), source_).code(),
            absl::StatusCode::kNotFound);
}

TEST_F(DesktopAudioSinkTest, ReportsAndLogsOutputLatencyAtOpen) {
  StartSink(Options());
  const absl::StatusOr<TimeDelta> latency = sink_->GetOutputLatency();
  ASSERT_TRUE(latency.ok()) << latency.status();
  ASSERT_TRUE(latency->is_finite());
  EXPECT_GE(latency->InMicroseconds(), kBufferFrames * 1'000'000LL / kRate);
  const absl::StatusOr<AudioRoute> route = sink_->GetRoute();
  ASSERT_TRUE(route.ok()) << route.status();
  EXPECT_EQ(route->driver, "disk");
  EXPECT_EQ(route->buffer_frames, kBufferFrames);
  EXPECT_TRUE(log_->Contains("Audio output opened"));
  EXPECT_TRUE(log_->Contains("output latency"));
}

TEST_F(DesktopAudioSinkTest, CapturesTheSourceContiguouslyAndTracksPosition) {
  struct Observation {
    int64_t completed_media_frames;
    int64_t played_media_frames;
  };
  AudioSinkOptions options = Options();
  options.clock = &clock_;
  source_->SetMode(ScriptedSource::Mode::kCounter);
  StartSink(std::move(options));
  const absl::StatusOr<AudioRoute> route = sink_->GetRoute();
  ASSERT_TRUE(route.ok()) << route.status();
  ASSERT_EQ(route->driver, "disk");
  ASSERT_EQ(route->sample_rate, kRate);
  ASSERT_EQ(route->channel_count, kChannels);
  ASSERT_GT(route->buffer_frames, 0);

  std::vector<Observation> observations;
  int64_t previous_played = 0;
  for (int round = 0; round < 40; ++round) {
    const int64_t target =
        std::max(source_->FramesRead() + route->buffer_frames,
                 static_cast<int64_t>(kSkipFrames) + 1);
    int64_t completed_media_frames = 0;
    absl::StatusOr<AudioPosition> position;
    ASSERT_TRUE(WaitUntil([&] {
      completed_media_frames = source_->FramesRead();
      if (completed_media_frames < target) {
        return false;
      }
      position = sink_->GetPosition();
      return completed_media_frames == source_->FramesRead();
    }));
    ASSERT_TRUE(position.ok()) << position.status();
    EXPECT_GE(position->media_frames_played, previous_played);
    EXPECT_LE(position->media_frames_played, position->media_frames_delivered);
    observations.push_back(
        {completed_media_frames, position->media_frames_played});
    previous_played = position->media_frames_played;
  }
  ASSERT_TRUE(sink_->Stop().ok());

  const std::vector<float> capture = ReadCapture(capture_path_);
  ASSERT_EQ(capture.size() % kChannelCount, 0U);
  const size_t total_frames = capture.size() / kChannelCount;
  size_t first_nonzero = 0;
  while (first_nonzero < total_frames &&
         capture[first_nonzero * kChannelCount] == 0.0F) {
    ++first_nonzero;
  }
  ASSERT_GT(first_nonzero, 0U);
  ASSERT_LT(first_nonzero, total_frames);
  const size_t first_media_frame = first_nonzero - 1;
  const size_t first_steady_frame = first_media_frame + kSkipFrames;
  ASSERT_LT(first_steady_frame, total_frames);

  size_t end_media_frame = total_frames;
  while (end_media_frame > first_steady_frame &&
         capture[(end_media_frame - 1) * kChannelCount] == 0.0F) {
    --end_media_frame;
  }
  for (size_t frame = first_steady_frame; frame < end_media_frame; ++frame) {
    const size_t sample = frame * kChannelCount;
    ASSERT_EQ(capture[sample], capture[sample + 1]);
    ASSERT_EQ(capture[sample], static_cast<float>(frame - first_media_frame))
        << "at captured frame " << frame;
  }

  const auto captured_media_frames =
      static_cast<int64_t>(end_media_frame - first_media_frame);
  for (const Observation& observation : observations) {
    ASSERT_LE(observation.completed_media_frames, captured_media_frames);
    const size_t boundary_frame =
        first_media_frame +
        static_cast<size_t>(observation.completed_media_frames - 1);
    const int64_t captured_at_observation =
        static_cast<int64_t>(capture[boundary_frame * kChannelCount]) + 1;
    SCOPED_TRACE(captured_at_observation);
    EXPECT_GE(observation.played_media_frames,
              captured_at_observation - route->buffer_frames);
    EXPECT_LE(observation.played_media_frames,
              captured_at_observation + route->buffer_frames);
  }
}

TEST_F(DesktopAudioSinkTest, PauseSilencesAndResumeContinuesFromTheSameFrame) {
  source_->SetMode(ScriptedSource::Mode::kCounter);
  StartSink(Options());
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 5000; }));
  ASSERT_TRUE(sink_->Pause().ok());
  int64_t frozen = -1;
  ASSERT_TRUE(WaitUntil([&] {
    const int64_t now = source_->FramesRead();
    const bool stable = now == frozen;
    frozen = now;
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    return stable;
  }));
  const int64_t paused_at = source_->FramesRead();
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  ASSERT_EQ(source_->FramesRead(), paused_at);
  ASSERT_TRUE(sink_->Resume().ok());
  ASSERT_TRUE(
      WaitUntil([&] { return source_->FramesRead() > paused_at + 5000; }));
  ASSERT_TRUE(sink_->Stop().ok());

  const std::vector<float> capture = ReadCapture(capture_path_);
  ASSERT_GT(capture.size(), 20000U);
  size_t last_silence = 0;
  bool saw_audio = false;
  bool saw_silence_after_audio = false;
  for (size_t index = kSkipFrames * kChannelCount; index < capture.size();
       index += kChannelCount) {
    if (capture[index] != 0.0F) {
      saw_audio = true;
    } else if (saw_audio) {
      saw_silence_after_audio = true;
      last_silence = index;
    }
  }
  EXPECT_TRUE(saw_silence_after_audio);
  const size_t plateau = last_silence + (kChannelCount * kPlateauOffset);
  ASSERT_LT(plateau + (kChannelCount * kPlateauFrames), capture.size());
  EXPECT_GE(capture[plateau], static_cast<float>(paused_at));
  EXPECT_LE(capture[plateau], static_cast<float>(paused_at + 1500));
  for (size_t index = plateau;
       index < plateau + (kChannelCount * kPlateauFrames);
       index += kChannelCount) {
    ASSERT_EQ(capture[index + kChannelCount] - capture[index], 1.0F);
  }
}

TEST_F(DesktopAudioSinkTest, CapturedPauseAndResumeHaveBoundedSampleSteps) {
  source_->SetConstant(kTransitionSignal);
  StartSink(Options());
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 5000; }));
  ASSERT_TRUE(sink_->Pause().ok());

  std::error_code error;
  const auto pause_size = std::filesystem::file_size(capture_path_, error);
  ASSERT_FALSE(error) << error.message();
  constexpr size_t kPauseBytes =
      4 * static_cast<size_t>(kBufferFrames) * kChannelCount * sizeof(float);
  ASSERT_TRUE(WaitUntil([&] {
    const auto size = std::filesystem::file_size(capture_path_, error);
    return !error && size >= pause_size + kPauseBytes;
  }));

  const int64_t paused_at = source_->FramesRead();
  ASSERT_TRUE(sink_->Resume().ok());
  ASSERT_TRUE(
      WaitUntil([&] { return source_->FramesRead() > paused_at + 5000; }));
  ASSERT_TRUE(sink_->Stop().ok());

  const std::vector<float> capture = ReadCapture(capture_path_);
  ASSERT_EQ(capture.size() % kChannelCount, 0U);
  const auto first = std::ranges::find(capture, kTransitionSignal);
  ASSERT_NE(first, capture.end());
  const auto silence =
      std::search_n(first, capture.end(), kBufferFrames * kChannels, 0.0F);
  ASSERT_NE(silence, capture.end());
  const auto resumed = std::find(silence, capture.end(), kTransitionSignal);
  ASSERT_NE(resumed, capture.end());
  ASSERT_EQ((first - capture.begin()) % kChannels, 0);
  ASSERT_EQ((resumed - capture.begin()) % kChannels, 0);

  const std::span<const float> playing_to_resumed(first, resumed + kChannels);
  EXPECT_TRUE(HasBoundedTransition(playing_to_resumed));
}

TEST(DesktopAudioTransitionTest, RejectsAnAbruptGainStepInEitherDirection) {
  constexpr std::array<float, 4> kPause = {kTransitionSignal, kTransitionSignal,
                                           0.0F, 0.0F};
  constexpr std::array<float, 4> kResume = {0.0F, 0.0F, kTransitionSignal,
                                            kTransitionSignal};
  EXPECT_FALSE(HasBoundedTransition(kPause));
  EXPECT_FALSE(HasBoundedTransition(kResume));
}

TEST_F(DesktopAudioSinkTest, FlushDiscardsPreSeekAudio) {
  source_->SetConstant(0.9F);
  StartSink(Options());
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 5000; }));
  source_->SetMode(ScriptedSource::Mode::kSilentGate);
  ASSERT_TRUE(sink_->Flush().ok());
  const absl::StatusOr<AudioPosition> flushed = sink_->GetPosition();
  ASSERT_TRUE(flushed.ok());
  EXPECT_EQ(flushed->media_frames_delivered, 0);
  EXPECT_EQ(flushed->media_frames_played, 0);
  EXPECT_EQ(flushed->flush_generation, 1U);
  source_->SetConstant(0.5F);
  source_->SetMode(ScriptedSource::Mode::kConstant);
  const int64_t resumed_at = source_->FramesRead();
  ASSERT_TRUE(
      WaitUntil([&] { return source_->FramesRead() > resumed_at + 5000; }));
  ASSERT_TRUE(sink_->Stop().ok());

  const std::vector<float> capture = ReadCapture(capture_path_);
  size_t first_post_seek = capture.size();
  for (size_t index = 0; index < capture.size(); ++index) {
    if (capture[index] == 0.5F) {
      first_post_seek = index;
      break;
    }
  }
  ASSERT_LT(first_post_seek, capture.size());
  for (size_t index = first_post_seek; index < capture.size(); ++index) {
    ASSERT_LE(capture[index], 0.5F) << "pre-seek sample at " << index;
  }
  bool had_pre_seek_audio = false;
  for (size_t index = 0; index < first_post_seek; ++index) {
    had_pre_seek_audio = had_pre_seek_audio || capture[index] > 0.6F;
  }
  EXPECT_TRUE(had_pre_seek_audio);
}

TEST_F(DesktopAudioSinkTest, VolumeMuteAndArgumentChecks) {
  StartSink(Options());
  EXPECT_EQ(sink_->SetVolume(-0.1F).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(sink_->SetVolume(1.5F).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(sink_->SetVolume(0.5F).ok());
  EXPECT_TRUE(sink_->SetMuted(true).ok());
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 20000; }));
  EXPECT_TRUE(sink_->SetMuted(false).ok());
  ASSERT_TRUE(sink_->Stop().ok());
  const std::vector<float> capture = ReadCapture(capture_path_);
  ASSERT_GT(capture.size(), 2000U);
  float peak = 0.0F;
  for (size_t index = 4000; index < 4000 + 8000 && index < capture.size();
       ++index) {
    peak = std::max(peak, capture[index]);
  }
  EXPECT_LT(peak, 0.01F);
}

TEST_F(DesktopAudioSinkTest, DummyDriverRunsWithoutADevice) {
  StartSink(Options("dummy"));
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 10000; }));
  const absl::StatusOr<AudioPosition> position = sink_->GetPosition();
  ASSERT_TRUE(position.ok()) << position.status();
  EXPECT_GT(position->media_frames_delivered, 0);
  EXPECT_EQ(sink_->GetRoute()->driver, "dummy");
  EXPECT_TRUE(sink_->Stop().ok());
}

TEST_F(DesktopAudioSinkTest, DummyDriverUsesAWholeMillisecondPeriod) {
  AudioSinkOptions options = Options("dummy");
  options.buffer_frames = 0;
  StartSink(std::move(options));
  const absl::StatusOr<AudioRoute> route = sink_->GetRoute();
  ASSERT_TRUE(route.ok()) << route.status();
  EXPECT_EQ(route->buffer_frames, StereoFloat().sample_rate / 50);
  EXPECT_EQ(route->buffer_frames * 1000 % route->sample_rate, 0);
  EXPECT_TRUE(sink_->Stop().ok());
}

std::vector<SDL_AudioDeviceID> PlaybackDevices() {
  int count = 0;
  SDL_AudioDeviceID* devices = SDL_GetAudioPlaybackDevices(&count);
  std::vector<SDL_AudioDeviceID> result;
  if (devices != nullptr) {
    const std::span<const SDL_AudioDeviceID> listed(devices,
                                                    static_cast<size_t>(count));
    result.assign(listed.begin(), listed.end());
  }
  SDL_free(devices);
  return result;
}

SDL_AudioDeviceID FindDevice(const std::string& name) {
  SDL_AudioDeviceID found = 0;
  for (const SDL_AudioDeviceID device : PlaybackDevices()) {
    const char* candidate = SDL_GetAudioDeviceName(device);
    if (candidate != nullptr && name == candidate) {
      found = device;
    }
  }
  return found;
}

std::string FirstDeviceName() {
  const std::vector<SDL_AudioDeviceID> devices = PlaybackDevices();
  if (devices.empty()) {
    return "";
  }
  const char* candidate = SDL_GetAudioDeviceName(devices.front());
  return candidate != nullptr ? candidate : "";
}

void PushDeviceEvent(SDL_EventType type, SDL_AudioDeviceID device) {
  SDL_Event event;
  SDL_zero(event);
  event.type = type;
  event.adevice.type = type;
  event.adevice.which = device;
  event.adevice.recording = false;
  ASSERT_TRUE(SDL_PushEvent(&event));
}

TEST_F(DesktopAudioSinkTest, RemovedDeviceIsReopenedOnTheDefaultDevice) {
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
  ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_AUDIO));
  const std::string name = FirstDeviceName();
  ASSERT_FALSE(name.empty());
  SDL_QuitSubSystem(SDL_INIT_AUDIO);

  AudioSinkOptions options = Options();
  options.device_name = name;
  source_->SetMode(ScriptedSource::Mode::kCounter);
  StartSink(std::move(options));
  const SDL_AudioDeviceID id = FindDevice(name);
  ASSERT_NE(id, 0U);
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 5000; }));
  PushDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, id);
  ASSERT_TRUE(sink_->ProcessDeviceEvents().ok());
  ASSERT_EQ(observer_->changes.size(), 1U);
  EXPECT_EQ(observer_->changes[0].first, AudioRouteChange::kDeviceChanged);
  EXPECT_TRUE(observer_->changes[0].second.output_latency.is_finite());
  EXPECT_TRUE(observer_->errors.empty());
  EXPECT_TRUE(log_->Contains("device removed"));
  const int64_t reopened_at = source_->FramesRead();
  ASSERT_TRUE(
      WaitUntil([&] { return source_->FramesRead() > reopened_at + 3000; }));
  EXPECT_TRUE(sink_->GetPosition().ok());
  EXPECT_TRUE(sink_->ProcessDeviceEvents().ok());
  EXPECT_TRUE(sink_->Stop().ok());
}

TEST_F(DesktopAudioSinkTest,
       RemovalWithoutAReplacementReportsCapabilityChanged) {
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
  ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_AUDIO));
  const std::string name = FirstDeviceName();
  SDL_QuitSubSystem(SDL_INIT_AUDIO);

  AudioSinkOptions options = Options();
  options.device_name = name;
  StartSink(std::move(options));
  const SDL_AudioDeviceID id = FindDevice(name);
  ASSERT_NE(id, 0U);
  ASSERT_TRUE(WaitUntil([&] { return source_->FramesRead() > 2000; }));
  const std::string unwritable =
      ::testing::TempDir() + "no_such_directory/x.raw";
  SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, unwritable.c_str());
  PushDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, id);
  const absl::Status status = sink_->ProcessDeviceEvents();
  EXPECT_EQ(status.code(), absl::StatusCode::kUnavailable);
  EXPECT_NE(std::string(status.message()).find("capability changed"),
            std::string::npos);
  ASSERT_EQ(observer_->errors.size(), 1U);
  EXPECT_EQ(observer_->errors[0].category, PortErrorCategory::kCapability);
  EXPECT_EQ(observer_->errors[0].recovery, RecoveryHint::kRecreate);
  EXPECT_TRUE(sink_->GetOutputLatency()->is_unknown());
  EXPECT_TRUE(sink_->Pause().ok());
  EXPECT_TRUE(sink_->Flush().ok());
  EXPECT_TRUE(sink_->GetPosition().ok());
  EXPECT_TRUE(sink_->Stop().ok());
}

TEST_F(DesktopAudioSinkTest, FormatChangeReportsTheNewLatency) {
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
  ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_AUDIO));
  const std::string name = FirstDeviceName();
  SDL_QuitSubSystem(SDL_INIT_AUDIO);

  AudioSinkOptions options = Options();
  options.device_name = name;
  StartSink(std::move(options));
  const SDL_AudioDeviceID id = FindDevice(name);
  ASSERT_NE(id, 0U);
  PushDeviceEvent(SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED, id);
  EXPECT_TRUE(sink_->ProcessDeviceEvents().ok());
  ASSERT_EQ(observer_->changes.size(), 1U);
  EXPECT_EQ(observer_->changes[0].first, AudioRouteChange::kFormatChanged);
  EXPECT_TRUE(observer_->changes[0].second.output_latency.is_finite());
  EXPECT_TRUE(log_->Contains("format changed"));
  EXPECT_TRUE(sink_->ProcessDeviceEvents().ok());
  EXPECT_EQ(observer_->changes.size(), 1U);
  EXPECT_TRUE(sink_->Stop().ok());
}

}
}
