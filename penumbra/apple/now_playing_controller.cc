#include "penumbra/apple/now_playing_controller.h"

#include <algorithm>
#include <cmath>

namespace penumbra::apple {
namespace {

bool HasDuration(const NowPlayingState& state) {
  return !state.live && std::isfinite(state.duration_seconds) &&
         state.duration_seconds > 0.0;
}

double EffectiveRate(const NowPlayingState& state) {
  return state.playing ? state.playback_rate : 0.0;
}

}  // namespace

NowPlayingController::NowPlayingController(const NowPlayingConfig& config,
                                           NowPlayingBackend& backend,
                                           TransportControl& transport)
    : config_(config), backend_(backend), transport_(transport) {
  if (config_.enabled) {
    backend_.SetCommandSink(this);
    backend_.SetCommandAvailability(availability_);
  }
}

NowPlayingController::~NowPlayingController() {
  if (config_.enabled) {
    backend_.SetCommandSink(nullptr);
    backend_.SetCommandAvailability(RemoteCommandAvailability());
    if (published_) {
      backend_.Clear();
    }
  }
}

void NowPlayingController::SetMetadata(const NowPlayingMetadata& metadata) {
  metadata_ = metadata;
  metadata_dirty_ = true;
  if (HasItem()) {
    Update(state_);
  }
}

void NowPlayingController::Update(const NowPlayingState& state) {
  if (!config_.enabled) {
    return;
  }
  state_ = state;
  has_state_ = true;
  ApplyAvailability();
  if (NeedsPublish(state)) {
    backend_.Publish(BuildInfo());
    published_state_ = state;
    published_ = true;
    metadata_dirty_ = false;
  }
}

void NowPlayingController::Clear() {
  has_state_ = false;
  state_ = NowPlayingState();
  published_state_ = NowPlayingState();
  metadata_dirty_ = false;
  if (!config_.enabled) {
    return;
  }
  if (published_) {
    backend_.Clear();
    published_ = false;
  }
  ApplyAvailability();
}

bool NowPlayingController::CanSeek() const {
  return has_state_ && state_.seekable && !state_.seek_locked;
}

RemoteCommandAvailability NowPlayingController::Availability() const {
  RemoteCommandAvailability availability;
  if (!HasItem()) {
    return availability;
  }
  availability.play = true;
  availability.pause = true;
  availability.toggle_play_pause = true;
  const bool seek = CanSeek();
  availability.skip_forward = seek;
  availability.skip_backward = seek;
  availability.change_position = seek && HasDuration(state_);
  availability.skip_interval_seconds = config_.skip_interval_seconds;
  return availability;
}

void NowPlayingController::ApplyAvailability() {
  const RemoteCommandAvailability next = Availability();
  if (next == availability_) {
    return;
  }
  availability_ = next;
  backend_.SetCommandAvailability(availability_);
}

NowPlayingInfo NowPlayingController::BuildInfo() const {
  NowPlayingInfo info;
  info.metadata = metadata_;
  info.elapsed_seconds = std::max(0.0, state_.elapsed_seconds);
  info.has_duration = HasDuration(state_);
  info.duration_seconds = info.has_duration ? state_.duration_seconds : 0.0;
  info.playback_rate = EffectiveRate(state_);
  info.live = state_.live;
  return info;
}

bool NowPlayingController::NeedsPublish(const NowPlayingState& state) const {
  if (!published_ || metadata_dirty_) {
    return true;
  }
  if (EffectiveRate(state) != EffectiveRate(published_state_) ||
      state.live != published_state_.live ||
      HasDuration(state) != HasDuration(published_state_) ||
      (HasDuration(state) &&
       state.duration_seconds != published_state_.duration_seconds)) {
    return true;
  }
  const double expected =
      published_state_.elapsed_seconds +
      (EffectiveRate(published_state_) *
       (state.wall_seconds - published_state_.wall_seconds));
  return std::fabs(state.elapsed_seconds - expected) >
         config_.position_tolerance_seconds;
}

RemoteCommandResult NowPlayingController::SeekClamped(double target_seconds) {
  if (!std::isfinite(target_seconds)) {
    return RemoteCommandResult::kCommandFailed;
  }
  double target = std::max(0.0, target_seconds);
  if (HasDuration(state_)) {
    target = std::min(target, state_.duration_seconds);
  }
  transport_.SeekTo(target);
  return RemoteCommandResult::kSuccess;
}

RemoteCommandResult NowPlayingController::OnPlay() {
  if (!HasItem()) {
    return RemoteCommandResult::kNoActionableItem;
  }
  transport_.Play();
  return RemoteCommandResult::kSuccess;
}

RemoteCommandResult NowPlayingController::OnPause() {
  if (!HasItem()) {
    return RemoteCommandResult::kNoActionableItem;
  }
  transport_.Pause();
  return RemoteCommandResult::kSuccess;
}

RemoteCommandResult NowPlayingController::OnTogglePlayPause() {
  if (!HasItem()) {
    return RemoteCommandResult::kNoActionableItem;
  }
  if (state_.playing) {
    transport_.Pause();
  } else {
    transport_.Play();
  }
  return RemoteCommandResult::kSuccess;
}

RemoteCommandResult NowPlayingController::OnSkip(double delta_seconds) {
  if (!HasItem()) {
    return RemoteCommandResult::kNoActionableItem;
  }
  if (!CanSeek() || !std::isfinite(delta_seconds)) {
    return RemoteCommandResult::kCommandFailed;
  }
  return SeekClamped(transport_.CurrentTimeSeconds() + delta_seconds);
}

RemoteCommandResult NowPlayingController::OnChangePosition(
    double position_seconds) {
  if (!HasItem()) {
    return RemoteCommandResult::kNoActionableItem;
  }
  if (!CanSeek() || !HasDuration(state_)) {
    return RemoteCommandResult::kCommandFailed;
  }
  return SeekClamped(position_seconds);
}

}
