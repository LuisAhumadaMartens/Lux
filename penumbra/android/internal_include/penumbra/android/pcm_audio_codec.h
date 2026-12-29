#ifndef PENUMBRA_ANDROID_PCM_AUDIO_CODEC_H_
#define PENUMBRA_ANDROID_PCM_AUDIO_CODEC_H_

#include <memory>
#include <string_view>

#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

inline constexpr std::string_view kPcmMimeType = "audio/raw";
inline constexpr std::string_view kPcmDecoderName = "lux.pcm";

[[nodiscard]] bool IsInterleavedPcm(SampleFormat format);

class PcmAudioCodecPlatform final : public AudioCodecPlatform {
 public:
  absl::StatusOr<std::unique_ptr<AudioCodec>> CreateCodec(
      const AudioCodecSetup& setup,
      std::weak_ptr<AudioCodecListener> listener) override;
};

}

#endif
