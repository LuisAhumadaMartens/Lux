#ifndef PENUMBRA_APPLE_AUDIO_SESSION_ATTACHMENT_H_
#define PENUMBRA_APPLE_AUDIO_SESSION_ATTACHMENT_H_

#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/audio_session_controller.h"

namespace penumbra::apple {

class AudioSessionAttachment {
 public:
  AudioSessionAttachment() = default;
  AudioSessionAttachment(const AudioSessionAttachment&) = delete;
  AudioSessionAttachment& operator=(const AudioSessionAttachment&) = delete;
  virtual ~AudioSessionAttachment() = default;

  virtual void SetPolicy(bool resume_after_interruption,
                         bool pause_on_route_loss) = 0;
};

using AudioSessionFactory =
    std::function<absl::StatusOr<std::unique_ptr<AudioSessionAttachment>>(
        const AudioSessionConfig& config, PlaybackControl& playback)>;

struct AudioSessionAttachmentOptions {
  std::unique_ptr<AudioSessionBackend> backend;
  void* notification_center = nullptr;
};

absl::StatusOr<std::unique_ptr<AudioSessionAttachment>>
CreateAudioSessionAttachment(const AudioSessionConfig& config,
                             PlaybackControl& playback,
                             AudioSessionAttachmentOptions options);

absl::StatusOr<std::unique_ptr<AudioSessionAttachment>>
CreateSystemAudioSession(const AudioSessionConfig& config,
                         PlaybackControl& playback);

}

#endif
