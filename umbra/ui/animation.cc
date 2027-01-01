#include "umbra/ui/animation.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

constexpr std::array<std::string_view, kAnimationSlotCount> kSlotNames{
    "controls.show", "controls.hide", "loading",        "buffering",
    "playPause",     "volume",        "captionsToggle", "fullscreenToggle",
    "seek",          "scrub",         "error"};

struct Candidate {
  AnimationSlot slot = AnimationSlot::kControlsShow;
  AnimationDirection direction = AnimationDirection::kForwards;
  bool mirrored = false;
  std::optional<ControlId> control;
  std::string from;
  std::string to;
};

AnimationDirection Direction(bool forwards) {
  return forwards ? AnimationDirection::kForwards
                  : AnimationDirection::kBackwards;
}

const ControlView* Find(const std::vector<ControlView>& controls,
                        ControlId id) {
  return FindControl(controls, id);
}

void AddIconChange(std::vector<Candidate>& found, AnimationSlot slot,
                   ControlId id, const std::vector<ControlView>& before,
                   const std::vector<ControlView>& after, bool forwards) {
  const ControlView* was = Find(before, id);
  const ControlView* now = Find(after, id);
  if (was == nullptr || now == nullptr || was->icon_token == now->icon_token) {
    return;
  }
  if (slot == AnimationSlot::kPlayPause &&
      (was->label_key == "control.replay" ||
       now->label_key == "control.replay")) {
    return;
  }
  found.push_back(Candidate{.slot = slot,
                            .direction = Direction(forwards),
                            .mirrored = false,
                            .control = id,
                            .from = was->icon_token,
                            .to = now->icon_token});
}

void CollectChrome(const UiState& previous, const UiState& next,
                   std::vector<Candidate>& found) {
  const bool was = ChromeVisible(previous);
  const bool now = ChromeVisible(next);
  if (was == now || Is<chrome::WaitingForTvInput>(next.chrome)) {
    return;
  }
  found.push_back(Candidate{
      .slot = now ? AnimationSlot::kControlsShow : AnimationSlot::kControlsHide,
      .direction = AnimationDirection::kForwards,
      .mirrored = false,
      .control = std::nullopt,
      .from = {},
      .to = {}});
}

void CollectControls(const UiState& previous, const UiState& next,
                     const std::vector<ControlView>& before,
                     const std::vector<ControlView>& after,
                     std::vector<Candidate>& found) {
  AddIconChange(found, AnimationSlot::kPlayPause, ControlId::kPlayPause, before,
                after, !PlaybackControlPaused(next));
  AddIconChange(found, AnimationSlot::kVolume, ControlId::kMute, before, after,
                true);
  const bool was_full = Is<presentation::Fullscreen>(previous.presentation);
  const bool is_full = Is<presentation::Fullscreen>(next.presentation);
  if (was_full != is_full) {
    found.push_back(Candidate{.slot = AnimationSlot::kFullscreenToggle,
                              .direction = Direction(is_full),
                              .mirrored = false,
                              .control = ControlId::kFullscreen,
                              .from = {},
                              .to = {}});
  }
}

void CollectScrub(const UiState& previous, const UiState& next,
                  std::vector<Candidate>& found) {
  const bool was = Is<scrub::Scrubbing>(previous.scrub);
  const bool now = Is<scrub::Scrubbing>(next.scrub);
  if (was != now) {
    found.push_back(Candidate{.slot = AnimationSlot::kScrub,
                              .direction = Direction(now),
                              .mirrored = false,
                              .control = ControlId::kSeekBar,
                              .from = {},
                              .to = {}});
  }
}

void CollectInput(const UiState& previous, const Input& input,
                  std::vector<Candidate>& found) {
  if (const auto* intent = std::get_if<Intent>(&input)) {
    if (const auto* steps = std::get_if<SeekSteps>(intent);
        steps != nullptr && steps->steps != 0) {
      found.push_back(Candidate{.slot = AnimationSlot::kSeek,
                                .direction = AnimationDirection::kForwards,
                                .mirrored = steps->steps < 0,
                                .control = std::nullopt,
                                .from = {},
                                .to = {}});
    }
    return;
  }
  const auto* event = std::get_if<EngineEvent>(&input);
  if (event == nullptr) {
    return;
  }
  if (const auto* captions = std::get_if<CaptionsChanged>(event);
      captions != nullptr && captions->animate &&
      captions->showing != previous.captions) {
    found.push_back(Candidate{.slot = AnimationSlot::kCaptionsToggle,
                              .direction = Direction(captions->showing),
                              .mirrored = false,
                              .control = std::nullopt,
                              .from = {},
                              .to = {}});
  }
}

void CollectError(const UiState& previous, const UiState& next,
                  std::vector<Candidate>& found) {
  if (Is<playback::Error>(next.playback) &&
      !Is<playback::Error>(previous.playback)) {
    found.push_back(Candidate{.slot = AnimationSlot::kError,
                              .direction = AnimationDirection::kForwards,
                              .mirrored = false,
                              .control = std::nullopt,
                              .from = {},
                              .to = {}});
  }
}

bool RunsHidden(AnimationSlot slot) {
  return slot == AnimationSlot::kLoading || slot == AnimationSlot::kBuffering ||
         slot == AnimationSlot::kError;
}

bool IsControlsTransition(AnimationSlot slot) {
  return slot == AnimationSlot::kControlsShow ||
         slot == AnimationSlot::kControlsHide;
}

struct Playback {
  bool at_end = false;
  bool reduced = false;
  bool tv = false;
};

Playback PlaybackFor(AnimationSlot slot, const UiState& state,
                     const UiConfig& config) {
  if (AnimationGivesWay(state)) {
    return {.at_end = true, .reduced = false};
  }
  if (!MotionReduced(state, config)) {
    const bool tv = config.layout == Layout::kTv &&
                    (config.tv_animation_slots & AnimationSlotBit(slot)) != 0;
    return {.at_end = false, .reduced = false, .tv = tv};
  }
  const bool variant =
      (config.reduced_animation_slots & AnimationSlotBit(slot)) != 0;
  return {.at_end = !variant, .reduced = variant};
}

bool MayStart(AnimationSlot slot, const UiState& next) {
  if (RunsHidden(slot)) {
    return true;
  }
  if (!AnimationVisible(next)) {
    return false;
  }
  return IsControlsTransition(slot) || ChromeVisible(next);
}

}

std::string_view AnimationSlotName(AnimationSlot slot) {
  return kSlotNames.at(static_cast<std::size_t>(slot));
}

std::optional<AnimationSlot> AnimationSlotNamed(std::string_view name) {
  for (std::size_t index = 0; index < kSlotNames.size(); ++index) {
    if (kSlotNames.at(index) == name) {
      return static_cast<AnimationSlot>(index);
    }
  }
  return std::nullopt;
}

std::string_view AnimationDirectionName(AnimationDirection direction) {
  return direction == AnimationDirection::kForwards ? "forwards" : "backwards";
}

void StartAnimations(UiState& next, const UiState& previous,
                     const UiConfig& config, Micros now_us, const Input& input,
                     const std::vector<ControlView>& before,
                     const std::vector<ControlView>& after) {
  if (config.animated_slots == 0) {
    return;
  }
  std::vector<Candidate> found;
  CollectChrome(previous, next, found);
  CollectControls(previous, next, before, after, found);
  CollectScrub(previous, next, found);
  CollectInput(previous, input, found);
  CollectError(previous, next, found);
  if (AnimationGivesWay(next)) {
    for (AnimationStart& pending : next.animations) {
      pending.at_end = true;
      pending.reduced = false;
      pending.tv = false;
    }
  }
  for (Candidate& candidate : found) {
    if ((config.animated_slots & AnimationSlotBit(candidate.slot)) == 0 ||
        !MayStart(candidate.slot, next) ||
        (candidate.slot == AnimationSlot::kSeek &&
         config.skip_feedback != SkipFeedback::kIcon)) {
      continue;
    }
    if (next.animations.size() >= kMaxPendingAnimations) {
      next.animations.erase(next.animations.begin());
    }
    const Playback playback = PlaybackFor(candidate.slot, next, config);
    next.animations.push_back(AnimationStart{.sequence = next.next_animation++,
                                             .slot = candidate.slot,
                                             .direction = candidate.direction,
                                             .mirrored = candidate.mirrored,
                                             .at_end = playback.at_end,
                                             .reduced = playback.reduced,
                                             .tv = playback.tv,
                                             .at_us = now_us,
                                             .control = candidate.control,
                                             .from = std::move(candidate.from),
                                             .to = std::move(candidate.to)});
  }
}

std::vector<AnimationLoop> RunningAnimationLoops(const UiState& state,
                                                 const UiConfig& config) {
  std::vector<AnimationLoop> loops;
  const auto add = [&](AnimationSlot slot) {
    if ((config.animated_slots & AnimationSlotBit(slot)) != 0) {
      const Playback playback = PlaybackFor(slot, state, config);
      loops.push_back(AnimationLoop{.slot = slot,
                                    .static_icon = playback.at_end,
                                    .reduced = playback.reduced,
                                    .tv = playback.tv});
    }
  };
  if (const auto* loading = std::get_if<playback::Loading>(&state.playback);
      loading != nullptr && loading->spinner) {
    add(AnimationSlot::kLoading);
  } else if (const auto* buffering =
                 std::get_if<playback::Buffering>(&state.playback);
             buffering != nullptr && buffering->spinner) {
    add(AnimationSlot::kBuffering);
  }
  return loops;
}

}
