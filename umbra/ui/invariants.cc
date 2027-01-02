#include <cmath>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "umbra/ui/reduce.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

void CheckModes(const UiState& state, std::vector<std::string>& violations) {
  if (InAdBreak(state) && MenuIsOpen(state)) {
    violations.emplace_back("a menu is open during an ad break");
  }
  if (InAdBreak(state) && Is<scrub::Scrubbing>(state.scrub)) {
    violations.emplace_back("a scrub is active during an ad break");
  }
  if (MenuIsOpen(state) && !ChromeVisible(state)) {
    violations.emplace_back("the chrome is hidden while a menu is open");
  }
  if (const auto* open = std::get_if<menu::Open>(&state.menu)) {
    const std::vector<MenuNode>* items = MenuItems(state, *open);
    if (items == nullptr || open->highlighted >= items->size()) {
      violations.emplace_back("the open menu path or highlight is invalid");
    }
  }
  if (const auto* pinned = std::get_if<chrome::Pinned>(&state.chrome)) {
    if (pinned->menu != MenuIsOpen(state) ||
        pinned->scrub != Is<scrub::Scrubbing>(state.scrub)) {
      violations.emplace_back("the chrome pins disagree with the regions");
    }
    if (!pinned->menu && !pinned->pointer && !pinned->scrub &&
        !pinned->statistics) {
      violations.emplace_back("the chrome is pinned for no reason");
    }
  }
  if (state.track_distance_px && (*state.track_distance_px < 0 ||
                                  !std::isfinite(*state.track_distance_px))) {
    violations.emplace_back("the track distance is negative or not finite");
  }
  if (NominalPlayheadRate(state.media) != EffectiveRate(state)) {
    violations.emplace_back("the playhead rate is not the effective rate");
  }
  const double rate = state.media.playhead.rate;
  if (state.media.catch_up_nominal_rate &&
      (!std::isgreater(rate, 0.0) ||
       !std::isless(rate, *state.media.catch_up_nominal_rate))) {
    violations.emplace_back("the catching-up playhead is not slower");
  }
}

void CheckWarning(const UiState& state, std::vector<std::string>& violations) {
  if (state.warning && (Is<playback::Idle>(state.playback) ||
                        Is<playback::Error>(state.playback))) {
    violations.emplace_back("a warning stands without a playing source");
  }
}

void CheckAnimations(const UiState& state,
                     std::vector<std::string>& violations) {
  std::uint64_t last = 0;
  for (const AnimationStart& start : state.animations) {
    if (start.sequence <= last || start.sequence >= state.next_animation) {
      violations.emplace_back("the animation starts are out of sequence");
    }
    last = start.sequence;
  }
  if (state.animations.size() > kMaxPendingAnimations) {
    violations.emplace_back("too many animation starts are pending");
  }
  if (state.late_frame_timer >= state.next_timer) {
    violations.emplace_back("the late frame timer was never armed");
  }
  if (state.notice_timer >= state.next_timer) {
    violations.emplace_back("the notice timer was never armed");
  }
  if (state.notice.has_value() != (state.notice_timer != 0)) {
    violations.emplace_back("a notice and its timer do not match");
  }
}

void CheckPip(const UiState& state, const UiConfig& config,
              std::vector<std::string>& violations) {
  if (InPip(state)) {
    if (!Is<chrome::Hidden>(state.chrome)) {
      violations.emplace_back("the chrome is not hidden in picture-in-picture");
    }
    if (MenuIsOpen(state) || Is<scrub::Scrubbing>(state.scrub) ||
        Is<focus::On>(state.focus)) {
      violations.emplace_back(
          "a menu, scrub or focus is active in picture-in-picture");
    }
  }
  if (Is<pip_request::Held>(state.pip_request) &&
      (!InAdBreak(state) || InPip(state) || !PlaybackAvailable(state))) {
    violations.emplace_back("a held picture-in-picture request is invalid");
  }
  if (InPip(state)) {
    for (const ControlView& control : DeriveControls(state, config)) {
      if (control.visible || control.focusable) {
        violations.emplace_back("a control is visible in picture-in-picture");
      }
    }
  }
}

void CheckControls(const UiState& state, const UiConfig& config,
                   std::vector<std::string>& violations) {
  const std::vector<ControlView> controls = DeriveControls(state, config);
  if (const auto* on = std::get_if<focus::On>(&state.focus)) {
    const ControlView* target = FindControl(controls, on->target);
    if (target == nullptr || !target->visible || !target->enabled ||
        !target->focusable) {
      violations.emplace_back(
          "the focus target is not a visible, enabled, focusable control");
    }
  }
  for (const FocusEdges& edges : BuildFocusEdges(controls, state, config)) {
    for (const auto& edge : {edges.up, edges.down, edges.left, edges.right}) {
      if (edge && FindControl(controls, *edge) == nullptr) {
        violations.emplace_back("a focus edge names a missing control");
      }
    }
  }
  if (InAdBreak(state)) {
    for (const ControlView& control : controls) {
      const bool hidden_by_ads = control.id == ControlId::kSeekBar ||
                                 control.id == ControlId::kSettings ||
                                 control.kind == ControlKind::kCustom;
      if (hidden_by_ads && (control.visible || control.focusable)) {
        violations.emplace_back("ad mode shows a control it hides");
      }
    }
  }
}

}

std::vector<std::string> CheckInvariants(const UiState& state,
                                         const UiConfig& config) {
  std::vector<std::string> violations;
  CheckModes(state, violations);
  CheckWarning(state, violations);
  CheckAnimations(state, violations);
  CheckControls(state, config, violations);
  CheckPip(state, config, violations);
  return violations;
}

}
