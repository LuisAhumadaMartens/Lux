#ifndef PENUMBRA_ANDROID_JNI_AUDIO_PLATFORM_H_
#define PENUMBRA_ANDROID_JNI_AUDIO_PLATFORM_H_

#include <jni.h>

#include <cstdint>
#include <memory>

#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"

namespace penumbra::android {

class JniAudioPlatform final : public AudioCodecPlatform,
                               public AudioTrackPlatform {
 public:
  static absl::StatusOr<std::shared_ptr<JniAudioPlatform>> Create(JNIEnv* env);

  JniAudioPlatform(const JniAudioPlatform&) = delete;
  JniAudioPlatform& operator=(const JniAudioPlatform&) = delete;
  ~JniAudioPlatform() override = default;

  absl::StatusOr<std::unique_ptr<AudioCodec>> CreateCodec(
      const AudioCodecSetup& setup,
      std::weak_ptr<AudioCodecListener> listener) override;
  absl::StatusOr<std::unique_ptr<AudioOutputTrack>> CreateTrack(
      const AudioTrackConfig& config) override;
  [[nodiscard]] int64_t NowNanoseconds() const override;

  struct Bindings;

 private:
  explicit JniAudioPlatform(std::shared_ptr<const Bindings> bindings);

  std::shared_ptr<const Bindings> bindings_;
};

}

#endif
