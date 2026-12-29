#ifndef PENUMBRA_DESKTOP_AUDIO_PACED_AUDIO_SINK_H_
#define PENUMBRA_DESKTOP_AUDIO_PACED_AUDIO_SINK_H_

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <thread>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/desktop/audio/audio_renderer.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/log_sink.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {

struct PacedAudioSinkOptions {
  std::shared_ptr<LogSink> log;
  const MonotonicClock* clock = nullptr;
  std::function<void(std::chrono::nanoseconds)> wait;
  int64_t period_frames = 0;
  std::function<void(const AudioInfo&, std::span<const float>)> capture;
};

class PacedAudioSink final : public AudioSink {
 public:
  explicit PacedAudioSink(PacedAudioSinkOptions options);
  ~PacedAudioSink() override;
  PacedAudioSink(const PacedAudioSink&) = delete;
  PacedAudioSink& operator=(const PacedAudioSink&) = delete;

  absl::Status Start(AudioInfo format,
                     std::shared_ptr<AudioSource> audio) override;
  [[nodiscard]] absl::StatusOr<TimeDelta> GetOutputLatency() const override;
  absl::Status Stop() override;

 private:
  void Run(const AudioInfo& format);

  PacedAudioSinkOptions options_;
  const MonotonicClock* clock_;
  std::unique_ptr<AudioRenderer> renderer_;
  std::vector<float> period_;
  int64_t period_frames_ = 0;
  int64_t sample_rate_ = 0;
  std::atomic<bool> stopping_{false};
  std::thread worker_;
  bool started_ = false;
  bool stopped_ = false;
};

}

#endif
