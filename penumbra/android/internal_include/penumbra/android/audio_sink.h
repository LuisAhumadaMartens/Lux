#ifndef PENUMBRA_ANDROID_AUDIO_SINK_H_
#define PENUMBRA_ANDROID_AUDIO_SINK_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

class AndroidAudioSink final : public AudioSink {
 public:
  static constexpr int32_t kChunksPerSecond = 100;
  static constexpr int32_t kMaxChannels = 8;

  AndroidAudioSink(std::shared_ptr<AudioTrackPlatform> platform,
                   std::unique_ptr<AudioPacer> pacer);
  AndroidAudioSink(const AndroidAudioSink&) = delete;
  AndroidAudioSink& operator=(const AndroidAudioSink&) = delete;
  ~AndroidAudioSink() override;

  absl::Status Start(AudioInfo format,
                     std::shared_ptr<AudioSource> audio) override;
  [[nodiscard]] absl::StatusOr<TimeDelta> GetOutputLatency() const override;
  [[nodiscard]] bool OutputLatencyIncludesQueue() const override {
    return true;
  }
  [[nodiscard]] std::optional<uint64_t> GetUnderrunCount() const override;
  absl::Status Stop() override;

  absl::Status Flush();
  [[nodiscard]] int64_t Reopens() const;

 private:
  TimeDelta Pump();
  absl::Status Open();
  void Retire(bool replay);
  void Recover();
  void UpdatePosition();
  bool Fill();
  bool ReadChunk(int64_t frames);
  [[nodiscard]] size_t Channels() const {
    return static_cast<size_t>(format_.channel_count);
  }

  const std::shared_ptr<AudioTrackPlatform> platform_;
  const std::unique_ptr<AudioPacer> pacer_;

  mutable std::mutex mutex_;
  AudioInfo format_;
  std::shared_ptr<AudioSource> source_;
  std::unique_ptr<AudioOutputTrack> track_;
  bool started_ = false;
  bool stopped_ = false;

  std::vector<float> pending_;
  size_t pending_offset_ = 0;
  std::vector<float> history_;
  int64_t history_start_ = 0;
  int64_t written_ = 0;
  int64_t head_ = 0;
  uint32_t last_head_ = 0;
  int64_t presented_ = 0;
  std::optional<AudioTrackTimestamp> stamp_;
  int32_t idle_ticks_ = 0;
  bool has_audio_ = false;
  TimeDelta latency_ = TimeDelta::Unknown();
  uint64_t retired_underruns_ = 0;
  uint64_t track_underruns_ = 0;
  int64_t reopens_ = 0;
};

}

#endif
