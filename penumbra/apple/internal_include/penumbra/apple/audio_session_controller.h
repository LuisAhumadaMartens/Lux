#ifndef PENUMBRA_APPLE_AUDIO_SESSION_CONTROLLER_H_
#define PENUMBRA_APPLE_AUDIO_SESSION_CONTROLLER_H_

#include <cstdint>

#include "absl/status/status.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {

using AudioSessionCategory = penumbra::AudioSessionCategory;
using AudioSessionMode = penumbra::AudioSessionMode;
using RouteSharingPolicy = penumbra::AudioRouteSharingPolicy;
using AudioSessionConfig = penumbra::AudioSessionSettings;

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
  void SetPolicy(bool resume_after_interruption, bool pause_on_route_loss);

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
