#ifndef UMBRA_UI_ANIMATION_H_
#define UMBRA_UI_ANIMATION_H_

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {

[[nodiscard]] std::string_view AnimationSlotName(AnimationSlot slot);
[[nodiscard]] std::optional<AnimationSlot> AnimationSlotNamed(
    std::string_view name);
[[nodiscard]] std::string_view AnimationDirectionName(
    AnimationDirection direction);

void StartAnimations(UiState& next, const UiState& previous,
                     const UiConfig& config, Micros now_us, const Input& input,
                     const std::vector<ControlView>& before,
                     const std::vector<ControlView>& after);

[[nodiscard]] std::vector<AnimationLoop> RunningAnimationLoops(
    const UiState& state, const UiConfig& config);

}

#endif
