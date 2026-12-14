#ifndef PENUMBRA_APPLE_AUDIO_SESSION_CONTROLLER_H_
#define PENUMBRA_APPLE_AUDIO_SESSION_CONTROLLER_H_

#include <cstdint>

#include "absl/status/status.h"

namespace penumbra::apple {

enum class AudioSessionCategory : uint8_t {
  kPlayback,
  kAmbient,
};

enum class AudioSessionMode : uint8_t {
  kMoviePlayback,
  kDefault,
  kSpokenAudio,
};

enum class RouteSharingPolicy : uint8_t {
  kDefault,
  kLongFormVideo,
};

enum class RouteChangeReason : uint8_t {
  kUnknown,
  kNewDeviceAvailable,
  kOldDeviceUnavailable,
  kCategoryChange,
  kOverride,
  kWakeFromSleep,
  kNoSuitableRouteForCategory,
  kRouteConfigurationChange,
};

struct AudioSessionConfig {
  bool manage = true;
  AudioSessionCategory category = AudioSessionCategory::kPlayback;
  AudioSessionMode mode = AudioSessionMode::kMoviePlayback;
  RouteSharingPolicy route_sharing_policy = RouteSharingPolicy::kLongFormVideo;
  bool resume_after_interruption = true;
  bool pause_on_route_loss = true;
};

class AudioSessionBackend {
 public:
  virtual ~AudioSessionBackend() = default;
  virtual absl::Status Configure(const AudioSessionConfig& config) = 0;
  virtual absl::Status SetActive(bool active) = 0;
};

class PlaybackControl {
 public:
  virtual ~PlaybackControl() = default;
  [[nodiscard]] virtual bool IsPlaying() const = 0;
  virtual void Pause() = 0;
  virtual void Resume() = 0;
};

class AudioSessionController {
 public:
  AudioSessionController(const AudioSessionConfig& config,
                         AudioSessionBackend& backend,
                         PlaybackControl& playback);
  AudioSessionController(const AudioSessionController&) = delete;
  AudioSessionController& operator=(const AudioSessionController&) = delete;
  ~AudioSessionController() = default;

  absl::Status Activate();
  void Deactivate();

  void OnInterruptionBegan();
  void OnInterruptionEnded(bool should_resume);
  void OnRouteChange(RouteChangeReason reason);

  [[nodiscard]] bool Interrupted() const { return interrupted_; }
  [[nodiscard]] bool Active() const { return active_; }

 private:
  AudioSessionConfig config_;
  AudioSessionBackend& backend_;
  PlaybackControl& playback_;
  bool active_ = false;
  bool interrupted_ = false;
  bool resume_pending_ = false;
};

}

#endif
