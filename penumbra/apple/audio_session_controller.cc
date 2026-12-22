#include "penumbra/apple/audio_session_controller.h"

#include "absl/status/status.h"

namespace penumbra::apple {

AudioSessionController::AudioSessionController(const AudioSessionConfig& config,
                                               AudioSessionBackend& backend,
                                               PlaybackControl& playback)
    : config_(config), backend_(backend), playback_(playback) {}

absl::Status AudioSessionController::Activate() {
  if (active_) {
    return absl::OkStatus();
  }
  if (config_.manage) {
    if (absl::Status status = backend_.Configure(config_); !status.ok()) {
      return status;
    }
    if (absl::Status status = backend_.SetActive(true); !status.ok()) {
      return status;
    }
  }
  active_ = true;
  return absl::OkStatus();
}

void AudioSessionController::Deactivate() {
  if (!active_) {
    return;
  }
  active_ = false;
  interrupted_ = false;
  resume_pending_ = false;
  if (config_.manage) {
    backend_.SetActive(false).IgnoreError();
  }
}

void AudioSessionController::OnInterruptionBegan() {
  if (!active_ || interrupted_) {
    return;
  }
  interrupted_ = true;
  resume_pending_ = playback_.IsPlaying();
  if (resume_pending_) {
    playback_.Pause();
  }
}

void AudioSessionController::OnInterruptionEnded(bool should_resume) {
  if (!interrupted_) {
    return;
  }
  interrupted_ = false;
  const bool was_playing = resume_pending_;
  resume_pending_ = false;
  if (!was_playing || !should_resume || !config_.resume_after_interruption ||
      !active_) {
    return;
  }
  if (config_.manage && !backend_.SetActive(true).ok()) {
    return;
  }
  if (!playback_.IsPlaying()) {
    playback_.Resume();
  }
}

void AudioSessionController::OnRouteChange(RouteChangeReason reason) {
  if (reason != RouteChangeReason::kOldDeviceUnavailable ||
      !config_.pause_on_route_loss || !active_) {
    return;
  }
  resume_pending_ = false;
  if (playback_.IsPlaying()) {
    playback_.Pause();
  }
}

void AudioSessionController::SetPolicy(bool resume_after_interruption,
                                       bool pause_on_route_loss) {
  config_.resume_after_interruption = resume_after_interruption;
  config_.pause_on_route_loss = pause_on_route_loss;
}

}
