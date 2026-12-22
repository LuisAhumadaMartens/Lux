#include "penumbra/apple/audio_session_attachment.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>

#include <memory>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/audio_session_controller.h"
#include "penumbra/apple/audio_session_notifications.h"
#if TARGET_OS_IPHONE
#include "penumbra/apple/av_audio_session_backend.h"
#endif

namespace penumbra::apple {
namespace {

#if !TARGET_OS_IPHONE
class UnmanagedBackend final : public AudioSessionBackend {
 public:
  absl::Status Configure(const AudioSessionConfig& config) override {
    static_cast<void>(config);
    return absl::OkStatus();
  }
  absl::Status SetActive(bool active) override {
    static_cast<void>(active);
    return absl::OkStatus();
  }
};

#endif

class SerialQueueAttachment final : public AudioSessionAttachment {
 public:
  SerialQueueAttachment(const AudioSessionConfig& config, PlaybackControl& playback,
                        std::unique_ptr<AudioSessionBackend> backend, NSNotificationCenter* center)
      : backend_(std::move(backend)),
        queue_([[NSOperationQueue alloc] init]),
        controller_(config, *backend_, playback),
        center_(center) {
    queue_.maxConcurrentOperationCount = 1;
    queue_.name = @"lux.penumbra.apple.audio-session";
  }

  SerialQueueAttachment(const SerialQueueAttachment&) = delete;
  SerialQueueAttachment& operator=(const SerialQueueAttachment&) = delete;

  ~SerialQueueAttachment() override {
    bridge_.reset();
    AudioSessionController* const controller = &controller_;
    [queue_ addOperationWithBlock:^{
      controller->Deactivate();
    }];
    [queue_ waitUntilAllOperationsAreFinished];
  }

  absl::Status Start() {
    __block absl::Status status;
    AudioSessionController* const controller = &controller_;
    [queue_ addOperationWithBlock:^{
      status = controller->Activate();
    }];
    [queue_ waitUntilAllOperationsAreFinished];
    if (!status.ok()) {
      return status;
    }
    bridge_ = std::make_unique<AudioSessionNotificationBridge>(center_, queue_, controller_);
    return absl::OkStatus();
  }

  void SetPolicy(bool resume_after_interruption, bool pause_on_route_loss) override {
    AudioSessionController* const controller = &controller_;
    [queue_ addOperationWithBlock:^{
      controller->SetPolicy(resume_after_interruption, pause_on_route_loss);
    }];
  }

 private:
  std::unique_ptr<AudioSessionBackend> backend_;
  NSOperationQueue* queue_;
  AudioSessionController controller_;
  NSNotificationCenter* center_;
  std::unique_ptr<AudioSessionNotificationBridge> bridge_;
};

}

absl::StatusOr<std::unique_ptr<AudioSessionAttachment>> CreateAudioSessionAttachment(
    const AudioSessionConfig& config, PlaybackControl& playback,
    AudioSessionAttachmentOptions options) {
  if (options.backend == nullptr) {
    return absl::InvalidArgumentError("an audio session backend is required");
  }
  NSNotificationCenter* const center =
      options.notification_center != nullptr
          ? (__bridge NSNotificationCenter*)options.notification_center
          : [NSNotificationCenter defaultCenter];
  auto attachment =
      std::make_unique<SerialQueueAttachment>(config, playback, std::move(options.backend), center);
  if (absl::Status status = attachment->Start(); !status.ok()) {
    return status;
  }
  return std::unique_ptr<AudioSessionAttachment>(std::move(attachment));
}

absl::StatusOr<std::unique_ptr<AudioSessionAttachment>> CreateSystemAudioSession(
    const AudioSessionConfig& config, PlaybackControl& playback) {
#if TARGET_OS_IPHONE
  std::unique_ptr<AudioSessionBackend> backend = std::make_unique<AvAudioSessionBackend>();
#else
  std::unique_ptr<AudioSessionBackend> backend = std::make_unique<UnmanagedBackend>();
#endif
  return CreateAudioSessionAttachment(
      config, playback,
      AudioSessionAttachmentOptions{.backend = std::move(backend), .notification_center = nullptr});
}

}
