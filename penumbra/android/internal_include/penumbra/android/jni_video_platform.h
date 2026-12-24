#ifndef PENUMBRA_ANDROID_JNI_VIDEO_PLATFORM_H_
#define PENUMBRA_ANDROID_JNI_VIDEO_PLATFORM_H_

#include <jni.h>

#include <cstdint>
#include <memory>
#include <optional>

#include "absl/status/statusor.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/video_sink.h"

namespace penumbra::android {

class JniVideoPlatform final : public CodecPlatform {
 public:
  static absl::StatusOr<std::shared_ptr<JniVideoPlatform>> Create(JNIEnv* env);

  JniVideoPlatform(const JniVideoPlatform&) = delete;
  JniVideoPlatform& operator=(const JniVideoPlatform&) = delete;
  ~JniVideoPlatform() override = default;

  absl::StatusOr<std::unique_ptr<VideoCodec>> CreateCodec(
      const CodecSetup& setup, const VideoSurface& surface,
      std::weak_ptr<CodecListener> listener) override;
  absl::StatusOr<std::shared_ptr<const VideoSurface>> WindowSurface(
      void* native_window) override;
  absl::StatusOr<std::shared_ptr<const VideoSurface>> PlaceholderSurface()
      override;
  void RequestFrameRate(const VideoSurface& surface,
                        const FrameRateRequest& request) override;

  absl::StatusOr<std::unique_ptr<VsyncSource>> CreateVsyncSource();

  struct Bindings;

 private:
  explicit JniVideoPlatform(std::shared_ptr<const Bindings> bindings);

  std::shared_ptr<const Bindings> bindings_;
};

}

#endif
