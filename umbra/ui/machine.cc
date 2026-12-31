#include "umbra/ui/machine.h"

#include <cassert>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "absl/time/time.h"
#include "umbra/base/lock.h"
#include "umbra/base/tick_clock.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/reduce.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {

UiMachine::UiMachine(const base::TickClock& clock, UiConfig config)
    : clock_(clock), config_(std::move(config)), state_(InitialState()) {
  auto first =
      std::make_shared<const ViewModel>(BuildViewModel(state_, config_, {}));
  const base::AutoLock lock(lock_);
  latest_ = std::move(first);
}

Micros UiMachine::NowMicros() const {
  return absl::ToInt64Microseconds(clock_.NowTicks().SinceOrigin());
}

void UiMachine::SetFrameRequestHook(FrameRequestHook hook) {
  frame_hook_ = std::move(hook);
}

void UiMachine::DropDelivered(std::uint64_t delivered) {
  std::erase_if(state_.announcements, [delivered](const Announcement& item) {
    return item.sequence <= delivered;
  });
}

void UiMachine::DropDeliveredAnimations(std::uint64_t delivered) {
  std::erase_if(state_.animations, [delivered](const AnimationStart& item) {
    return item.sequence <= delivered;
  });
}

std::vector<SequencedEffect> UiMachine::Dispatch(const Input& input) {
  const std::uint64_t delivered = delivered_announcement_.load();
  const std::uint64_t animations = delivered_animation_.load();
  DropDelivered(delivered);
  DropDeliveredAnimations(animations);
  Step step = Reduce(state_, config_, NowMicros(), input);
  state_ = std::move(step.state);
  assert(CheckInvariants(state_, config_).empty());
  std::vector<SequencedEffect> effects;
  effects.reserve(step.effects.size());
  for (Effect& effect : step.effects) {
    effects.push_back(SequencedEffect{.sequence = next_effect_++,
                                      .effect = std::move(effect)});
  }
  Publish(delivered, animations);
  return effects;
}

void UiMachine::SetConfig(UiConfig config) {
  if (config == config_) {
    return;
  }
  const std::uint64_t delivered = delivered_announcement_.load();
  const std::uint64_t animations = delivered_animation_.load();
  DropDelivered(delivered);
  DropDeliveredAnimations(animations);
  if (config.time_mode != config_.time_mode ||
      config.clock_theme_generation != config_.clock_theme_generation) {
    state_.time_choice.reset();
  }
  const bool stayed = config_.HideDelayMs(state_.input) == 0;
  config_ = std::move(config);
  if (!stayed && config_.HideDelayMs(state_.input) == 0 && !InPip(state_) &&
      !std::holds_alternative<chrome::Pinned>(state_.chrome)) {
    state_.chrome = chrome::Shown{};
  }
  std::erase_if(state_.animations, [this](const AnimationStart& item) {
    return (config_.animated_slots & AnimationSlotBit(item.slot)) == 0;
  });
  state_.focus = ReconcileFocus(state_, config_);
  assert(CheckInvariants(state_, config_).empty());
  Publish(delivered, animations);
}

void UiMachine::Publish(std::uint64_t delivered,
                        std::uint64_t delivered_animations) {
  std::shared_ptr<const ViewModel> latest;
  {
    const base::AutoLock lock(lock_);
    latest = latest_;
  }
  ViewModel baseline = *latest;
  std::erase_if(baseline.announcements.queue,
                [delivered](const Announcement& item) {
                  return item.sequence <= delivered;
                });
  std::erase_if(baseline.animations.starts,
                [delivered_animations](const AnimationStart& item) {
                  return item.sequence <= delivered_animations;
                });
  ViewModel next = BuildViewModel(state_, config_, baseline);
  if (!VersionsDiffer(next, baseline)) {
    if (latest->animations.starts.size() != next.animations.starts.size()) {
      const base::AutoLock lock(lock_);
      latest_ = std::make_shared<const ViewModel>(std::move(next));
    }
    return;
  }
  {
    const base::AutoLock lock(lock_);
    latest_ = std::make_shared<const ViewModel>(std::move(next));
  }
  if (!frame_requested_.exchange(true) && frame_hook_) {
    frame_hook_();
  }
}

std::shared_ptr<const ViewModel> UiMachine::TakeSnapshot() {
  frame_requested_.store(false);
  std::shared_ptr<const ViewModel> snapshot;
  {
    const base::AutoLock lock(lock_);
    const std::uint64_t seen = delivered_animation_.load();
    if (!latest_->animations.starts.empty() &&
        latest_->animations.starts.front().sequence <= seen) {
      ViewModel cleaned = *latest_;
      std::erase_if(
          cleaned.animations.starts,
          [seen](const AnimationStart& item) { return item.sequence <= seen; });
      latest_ = std::make_shared<const ViewModel>(std::move(cleaned));
    }
    snapshot = latest_;
  }
  const auto& queue = snapshot->announcements.queue;
  if (!queue.empty()) {
    delivered_announcement_.store(queue.back().sequence);
  }
  const auto& starts = snapshot->animations.starts;
  if (!starts.empty()) {
    delivered_animation_.store(starts.back().sequence);
  }
  return snapshot;
}

}
