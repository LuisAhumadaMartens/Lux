#ifndef PENUMBRA_APPLE_SAMPLE_BUFFER_SESSION_H_
#define PENUMBRA_APPLE_SAMPLE_BUFFER_SESSION_H_

#include <CoreMedia/CoreMedia.h>

#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

class SampleBufferAudioRenderer {
 public:
  SampleBufferAudioRenderer() = default;
  SampleBufferAudioRenderer(const SampleBufferAudioRenderer&) = delete;
  SampleBufferAudioRenderer& operator=(const SampleBufferAudioRenderer&) =
      delete;
  virtual ~SampleBufferAudioRenderer() = default;

  virtual absl::Status Enqueue(CMSampleBufferRef buffer) = 0;
  [[nodiscard]] virtual bool ReadyForMoreMediaData() const = 0;
  [[nodiscard]] virtual absl::Status Status() const = 0;
  virtual void Flush() = 0;
  virtual void SetVolume(double volume) = 0;
  virtual void SetMuted(bool muted) = 0;
};

class SampleBufferSession {
 public:
  SampleBufferSession() = default;
  SampleBufferSession(const SampleBufferSession&) = delete;
  SampleBufferSession& operator=(const SampleBufferSession&) = delete;
  virtual ~SampleBufferSession() = default;

  [[nodiscard]] virtual SampleBufferVideoRenderer* Video() = 0;
  [[nodiscard]] virtual SampleBufferAudioRenderer* Audio() = 0;

  virtual absl::Status Start(MediaTime at, double rate,
                             bool preserve_pitch) = 0;
  virtual absl::Status SetRate(double rate, bool preserve_pitch) = 0;
  virtual void Hold(MediaTime at) = 0;
  [[nodiscard]] virtual MediaTime Now() const = 0;

  virtual void WakeWhenReady(StreamType type, std::function<void()> wake) = 0;
  virtual void WakeAt(MediaTime time, std::function<void()> wake) = 0;
  virtual void CancelWakes() = 0;
  virtual void WatchDecodingResumption(std::function<void()> wake) = 0;

  [[nodiscard]] virtual CFTypeRef DisplayLayer() const = 0;
};

absl::StatusOr<std::unique_ptr<SampleBufferSession>>
CreateSystemSampleBufferSession(bool has_video, bool has_audio);

}

#endif
