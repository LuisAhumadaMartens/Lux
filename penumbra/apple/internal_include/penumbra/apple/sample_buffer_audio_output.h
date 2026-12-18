#ifndef PENUMBRA_APPLE_SAMPLE_BUFFER_AUDIO_OUTPUT_H_
#define PENUMBRA_APPLE_SAMPLE_BUFFER_AUDIO_OUTPUT_H_

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>

#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::apple {

class SampleBufferAudioOutput {
 public:
  SampleBufferAudioOutput();
  SampleBufferAudioOutput(const SampleBufferAudioOutput&) = delete;
  SampleBufferAudioOutput& operator=(const SampleBufferAudioOutput&) = delete;
  ~SampleBufferAudioOutput();

  absl::Status Enqueue(CMSampleBufferRef buffer);
  [[nodiscard]] bool ReadyForMoreMediaData() const;
  [[nodiscard]] absl::Status Status() const;
  void Flush();

  void SetVolume(double volume);
  [[nodiscard]] double Volume() const;
  void SetMuted(bool muted);
  [[nodiscard]] bool Muted() const;

  absl::Status SetRate(double rate, bool preserve_pitch);
  absl::Status Play(MediaTime at, double rate, bool preserve_pitch);
  void Pause();
  void Hold(MediaTime at);
  void NotifyWhenReady(std::function<void()> callback);
  void NotifyWhenReached(MediaTime time, std::function<void()> callback);
  [[nodiscard]] double Rate() const;
  [[nodiscard]] bool PreservesPitch() const;
  [[nodiscard]] MediaTime CurrentTime() const;
  [[nodiscard]] CFTypeRef Synchronizer() const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
