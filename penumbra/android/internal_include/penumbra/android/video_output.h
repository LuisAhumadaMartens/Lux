#ifndef PENUMBRA_ANDROID_VIDEO_OUTPUT_H_
#define PENUMBRA_ANDROID_VIDEO_OUTPUT_H_

#include <memory>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/codec_platform.h"

namespace penumbra::android {

class SurfaceClient {
 public:
  virtual ~SurfaceClient() = default;
  virtual absl::Status MoveTo(const VideoSurface& surface) = 0;
  virtual void Abandon(const absl::Status& cause) = 0;
};

class AndroidVideoOutput {
 public:
  AndroidVideoOutput(std::shared_ptr<CodecPlatform> platform,
                     std::shared_ptr<CodecSequence> sequence);

  absl::Status SetWindow(void* native_window);
  void RequestFrameRate(const FrameRateRequest& request);

  [[nodiscard]] CodecPlatform& Platform() const { return *platform_; }
  [[nodiscard]] const std::shared_ptr<CodecSequence>& Sequence() const {
    return sequence_;
  }

  [[nodiscard]] bool HasWindow() const;
  absl::StatusOr<std::shared_ptr<const VideoSurface>> CurrentSurface();
  void Attach(const std::shared_ptr<SurfaceClient>& client);

 private:
  absl::Status Move(void* native_window);
  void Ask(const std::shared_ptr<const VideoSurface>& surface,
           const FrameRateRequest& request);

  std::shared_ptr<CodecPlatform> platform_;
  std::shared_ptr<CodecSequence> sequence_;
  std::shared_ptr<const VideoSurface> window_;
  std::shared_ptr<const VideoSurface> placeholder_;
  FrameRateRequest frame_rate_;
  std::vector<std::weak_ptr<SurfaceClient>> clients_;
};

}

#endif
