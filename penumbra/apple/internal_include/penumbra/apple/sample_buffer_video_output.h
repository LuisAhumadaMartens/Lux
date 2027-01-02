#ifndef PENUMBRA_APPLE_SAMPLE_BUFFER_VIDEO_OUTPUT_H_
#define PENUMBRA_APPLE_SAMPLE_BUFFER_VIDEO_OUTPUT_H_

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>

#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::apple {

class SampleBufferVideoOutput final : public SampleBufferVideoRenderer {
 public:
  explicit SampleBufferVideoOutput(CFTypeRef synchronizer = nullptr);
  ~SampleBufferVideoOutput() override;

  void Enqueue(CMSampleBufferRef buffer) override;
  void SetRotation(VideoRotation rotation) override;
  [[nodiscard]] bool ReadyForMoreMediaData() const override;
  [[nodiscard]] absl::Status Status() const override;
  [[nodiscard]] bool RequiresFlushToResumeDecoding() const override;
  [[nodiscard]] bool CanResumeDecoding() const override;
  void Flush() override;

  void SetDecodingResumptionCallback(const std::function<void()>& callback);

  void SetReadyCallback(std::function<void()> callback);
  void ClearReadyCallback();
  void NotifyWhenReady(std::function<void()> callback);

  void NotifyWhenReached(MediaTime time, std::function<void()> callback);

  [[nodiscard]] CFTypeRef DisplayLayer() const;

  absl::Status Play(MediaTime at, double rate);
  void Pause();
  void Hold(MediaTime at);
  [[nodiscard]] MediaTime CurrentTime() const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
