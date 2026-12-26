#ifndef PENUMBRA_ANDROID_JNI_CAPTION_SETTINGS_SOURCE_H_
#define PENUMBRA_ANDROID_JNI_CAPTION_SETTINGS_SOURCE_H_

#include <jni.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

#include "absl/status/statusor.h"
#include "penumbra/android/caption_settings.h"

namespace penumbra::android {

class JniCaptionSettingsSource final : public CaptionSettingsSource {
 public:
  [[nodiscard]] static absl::StatusOr<std::shared_ptr<JniCaptionSettingsSource>>
  Create(JNIEnv* env, jobject probe);
  JniCaptionSettingsSource(const JniCaptionSettingsSource&) = delete;
  JniCaptionSettingsSource& operator=(const JniCaptionSettingsSource&) = delete;
  ~JniCaptionSettingsSource() override;

  [[nodiscard]] absl::StatusOr<CaptionSettings> Read() const override;
  void SetChangeListener(std::function<void()> listener) override;

  void Dispatch();

 private:
  struct Methods {
    jmethodID describe_captions = nullptr;
    jmethodID start_observing = nullptr;
    jmethodID stop_observing = nullptr;
  };

  JniCaptionSettingsSource(JavaVM* vm, jobject probe, const Methods& methods);

  JavaVM* const vm_;
  jobject const probe_;
  const Methods methods_;
  int64_t callback_id_ = 0;
  std::mutex listener_mutex_;
  std::function<void()> listener_;
};

}

#endif
