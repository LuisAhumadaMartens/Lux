#ifndef PENUMBRA_APPLE_AV_AUDIO_SESSION_BACKEND_H_
#define PENUMBRA_APPLE_AV_AUDIO_SESSION_BACKEND_H_

#include "absl/status/status.h"
#include "penumbra/apple/audio_session_controller.h"

namespace penumbra::apple {

class AvAudioSessionBackend final : public AudioSessionBackend {
 public:
  absl::Status Configure(const AudioSessionConfig& config) override;
  absl::Status SetActive(bool active) override;
};

}

#endif
