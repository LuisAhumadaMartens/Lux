#include "penumbra/desktop/audio/paced_audio_sink.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/desktop/audio/audio_renderer.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

constexpr int64_t kPeriodsPerSecond = 50;
constexpr int64_t kNanosecondsPerSecond = 1'000'000'000;
constexpr int64_t kMicrosecondsPerSecond = 1'000'000;
constexpr int64_t kMaxLagNanoseconds = kNanosecondsPerSecond / 5;

int64_t FramesToNanoseconds(int64_t frames, int64_t sample_rate) {
  return ((frames / sample_rate) * kNanosecondsPerSecond) +
         ((frames % sample_rate) * kNanosecondsPerSecond / sample_rate);
}

TimeDelta PeriodDuration(int64_t frames, int64_t sample_rate) {
  return TimeDelta::FromMicroseconds(frames * kMicrosecondsPerSecond /
                                     sample_rate);
}

}

PacedAudioSink::PacedAudioSink(PacedAudioSinkOptions options)
    : options_(std::move(options)),
      clock_(options_.clock != nullptr ? options_.clock : &SteadyClock()) {
  if (!options_.wait) {
    options_.wait = [](std::chrono::nanoseconds duration) {
      std::this_thread::sleep_for(duration);
    };
  }
}

PacedAudioSink::~PacedAudioSink() { static_cast<void>(Stop()); }

absl::Status PacedAudioSink::Start(AudioInfo format,
                                   std::shared_ptr<AudioSource> audio) {
  if (started_ || stopped_) {
    return absl::FailedPreconditionError(
        "The audio sink is already started or stopped");
  }
  if (audio == nullptr) {
    return absl::InvalidArgumentError("An audio sink needs an audio source");
  }
  sample_rate_ = format.sample_rate;
  period_frames_ =
      options_.period_frames > 0
          ? options_.period_frames
          : std::max<int64_t>(sample_rate_ / kPeriodsPerSecond, int64_t{1});
  AudioRendererConfig config;
  config.sample_rate = format.sample_rate;
  config.channel_count = format.channel_count;
  config.sample_format = format.sample_format;
  config.max_chunk_frames = static_cast<size_t>(period_frames_);
  absl::StatusOr<std::unique_ptr<AudioRenderer>> renderer =
      AudioRenderer::Create(config, std::move(audio), clock_);
  if (!renderer.ok()) {
    return renderer.status();
  }
  renderer_ = *std::move(renderer);
  period_.assign(static_cast<size_t>(period_frames_) *
                     static_cast<size_t>(format.channel_count),
                 0.0F);
  started_ = true;
  if (options_.log != nullptr) {
    static_cast<void>(options_.log->Log(
        LogLevel::kInfo,
        absl::StrCat(
            "Audio output opened: driver headless, ", format.sample_rate,
            " Hz, ", format.channel_count, " channels, ", period_frames_,
            " frame buffer, output latency ",
            PeriodDuration(period_frames_, sample_rate_).InMicroseconds(),
            " us")));
  }
  worker_ = std::thread([this, format] { Run(format); });
  return absl::OkStatus();
}

absl::StatusOr<TimeDelta> PacedAudioSink::GetOutputLatency() const {
  if (!started_ || stopped_) {
    return TimeDelta::Unknown();
  }
  return PeriodDuration(period_frames_, sample_rate_);
}

absl::Status PacedAudioSink::Stop() {
  stopped_ = true;
  stopping_.store(true, std::memory_order_release);
  if (worker_.joinable()) {
    worker_.join();
  }
  renderer_.reset();
  return absl::OkStatus();
}

void PacedAudioSink::Run(const AudioInfo& format) {
  int64_t anchor = clock_->NowNanoseconds();
  int64_t frames = 0;
  while (!stopping_.load(std::memory_order_acquire)) {
    renderer_->Render(period_);
    if (options_.capture) {
      options_.capture(format, period_);
    }
    frames += period_frames_;
    const int64_t deadline = anchor + FramesToNanoseconds(frames, sample_rate_);
    const int64_t now = clock_->NowNanoseconds();
    if (now - deadline > kMaxLagNanoseconds) {
      anchor = now;
      frames = 0;
    } else if (now < deadline) {
      options_.wait(std::chrono::nanoseconds(deadline - now));
    }
  }
}

}
