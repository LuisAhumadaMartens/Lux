#ifndef PENUMBRA_ANDROID_JNI_PLATFORM_PROBE_H_
#define PENUMBRA_ANDROID_JNI_PLATFORM_PROBE_H_

#include <jni.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/android/platform_probe.h"

namespace penumbra::android {

class JniPlatformProbe : public PlatformProbe {
 public:
  [[nodiscard]] static absl::StatusOr<std::shared_ptr<JniPlatformProbe>> Create(
      JNIEnv* env, jobject probe);
  JniPlatformProbe(const JniPlatformProbe&) = delete;
  JniPlatformProbe& operator=(const JniPlatformProbe&) = delete;
  ~JniPlatformProbe() override;

  [[nodiscard]] absl::StatusOr<std::vector<DecoderDescription>> ListDecoders()
      const override;
  [[nodiscard]] absl::StatusOr<DeviceProfile> DescribeDevice() const override;
  [[nodiscard]] absl::StatusOr<VideoSupport> QueryVideoSupport(
      const VideoFormatQuery& query) const override;
  [[nodiscard]] absl::StatusOr<DisplayDescription> DescribeDisplay()
      const override;
  [[nodiscard]] absl::StatusOr<AudioOutputDescription> DescribeAudioOutput()
      const override;
  void SetPlatformChangeListener(std::function<void()> listener) override;

  void Dispatch();

 private:
  struct Methods {
    jmethodID describe_decoders = nullptr;
    jmethodID describe_device = nullptr;
    jmethodID video_support = nullptr;
    jmethodID describe_display = nullptr;
    jmethodID describe_audio_output = nullptr;
    jmethodID start_observing = nullptr;
    jmethodID stop_observing = nullptr;
  };

  JniPlatformProbe(JavaVM* vm, jobject probe, const Methods& methods);

  [[nodiscard]] absl::StatusOr<std::string> CallText(jmethodID method) const;
  [[nodiscard]] absl::StatusOr<std::vector<int32_t>> CallIntArray(
      jmethodID method) const;

  JavaVM* const vm_;
  jobject const probe_;
  const Methods methods_;
  int64_t callback_id_ = 0;
  std::mutex listener_mutex_;
  std::function<void()> listener_;
};

}

#endif
