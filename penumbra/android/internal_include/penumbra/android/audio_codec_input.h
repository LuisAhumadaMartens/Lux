#ifndef PENUMBRA_ANDROID_AUDIO_CODEC_INPUT_H_
#define PENUMBRA_ANDROID_AUDIO_CODEC_INPUT_H_

#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

absl::StatusOr<AudioCodecSetup> DescribeAudioInput(const StreamInfo& info);

}

#endif
