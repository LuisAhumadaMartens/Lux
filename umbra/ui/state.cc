#include "umbra/ui/state.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <variant>
#include <vector>

#include "umbra/ui/types.h"

namespace umbra::ui {

bool IsPlaying(const UiState& state) {
  return Is<playback::Playing>(state.playback);
}

bool InAdBreak(const UiState& state) { return Is<ad::Break>(state.ad); }

bool PlaybackControlPaused(const UiState& state) {
  if (const auto* ad = std::get_if<ad::Break>(&state.ad)) {
    return ad->phase == AdPhase::kPaused;
  }
  return state.media.paused;
}

bool InPip(const UiState& state) {
  return Is<presentation::PictureInPicture>(state.presentation);
}

bool ChromeVisible(const UiState& state) {
  return !Is<chrome::Hidden>(state.chrome) &&
         !Is<chrome::WaitingForTvInput>(state.chrome) && !InPip(state);
}

bool MenuIsOpen(const UiState& state) { return Is<menu::Open>(state.menu); }

bool HasLiveDvr(const Media& media) {
  constexpr Micros kMinimumDvrWindowUs = 30'000'000;
  return media.live && media.dvr_enabled &&
         media.window_end_us - media.window_start_us >= kMinimumDvrWindowUs;
}

bool LiveEnded(const UiState& state) {
  return Is<playback::Ended>(state.playback) && !InAdBreak(state) &&
         (state.media.live || state.media.was_live);
}

bool ReplayAvailable(const UiState& state) {
  if (!Is<playback::Ended>(state.playback) || InAdBreak(state)) {
    return false;
  }
  if (state.media.live) {
    return HasLiveDvr(state.media);
  }
  return !state.media.was_live || state.media.rewindable;
}

bool LiveOver(const UiState& state) {
  return LiveEnded(state) && !ReplayAvailable(state);
}

bool UpNextShown(const UiState& state) {
  return state.up_next.available && Is<playback::Ended>(state.playback) &&
         !InAdBreak(state) && !LiveEnded(state);
}

bool CanSeek(const UiState& state) {
  const bool ready = Is<playback::Paused>(state.playback) ||
                     Is<playback::Playing>(state.playback) ||
                     Is<playback::Buffering>(state.playback) ||
                     Is<playback::Ended>(state.playback);
  return ready && !InAdBreak(state) &&
         (!LiveEnded(state) || ReplayAvailable(state)) &&
         state.media.window_end_us > state.media.window_start_us &&
         (!state.media.live || HasLiveDvr(state.media));
}

bool PlaybackAvailable(const UiState& state) {
  return (!Is<playback::Idle>(state.playback) || state.media.has_source) &&
         !Is<playback::Error>(state.playback);
}

bool ProviderOwnsInput(const UiState& state) {
  const auto* adbreak = std::get_if<ad::Break>(&state.ad);
  return adbreak != nullptr && adbreak->owner == AdInputOwner::kProvider;
}

TimeMode EffectiveTimeMode(const UiState& state, const UiConfig& config) {
  if (state.time_choice && state.time_choice->configured == config.time_mode) {
    return state.time_choice->mode;
  }
  return config.time_mode;
}

Micros ClampToWindow(const Media& media, Micros position_us) {
  if (media.window_end_us > media.window_start_us) {
    return std::clamp(position_us, media.window_start_us, media.window_end_us);
  }
  return std::max<Micros>(position_us, 0);
}

bool AnimationGivesWay(const UiState& state) {
  const AnimationEnvironment& environment = state.environment;
  return environment.low_memory || environment.power_saving ||
         environment.thermal || state.late_frame_timer != 0;
}

bool MotionReduced(const UiState& state, const UiConfig& config) {
  switch (config.motion) {
    case MotionPreference::kReduced:
      return true;
    case MotionPreference::kFull:
      return false;
    case MotionPreference::kPlatform:
      break;
  }
  return state.system_reduced_motion;
}

bool AnimationVisible(const UiState& state) {
  return state.environment.visible && !InPip(state);
}

Micros ExtrapolatePlayhead(const Media& media, Micros at_us) {
  const Playhead& head = media.playhead;
  const auto elapsed = static_cast<double>(at_us - head.anchor_us);
  const auto moved = static_cast<Micros>(std::llround(head.rate * elapsed));
  return ClampToWindow(media, head.position_us + moved);
}

double NominalPlayheadRate(const Media& media) {
  return media.catch_up_nominal_rate.value_or(media.playhead.rate);
}

double EffectiveRate(const UiState& state) {
  const bool moving = IsPlaying(state) && !state.media.seeking &&
                      !Is<scrub::Scrubbing>(state.scrub);
  return moving ? state.media.rate * state.media.resample_ratio : 0.0;
}

const std::vector<MenuNode>* MenuItems(const UiState& state,
                                       const menu::Open& open) {
  const MenuNode* node =
      (open.plugin_root ? open.plugin_root : state.menu_root).get();
  for (const std::uint32_t index : open.path) {
    if (node == nullptr || index >= node->children.size() ||
        node->children[index].kind != MenuItemKind::kSubmenu) {
      return nullptr;
    }
    node = &node->children[index];
  }
  return node == nullptr ? nullptr : &node->children;
}

}
