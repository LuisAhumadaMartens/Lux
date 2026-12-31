#include "umbra/ui/statistics.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <variant>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics_reduce.h"
#include "umbra/ui/types.h"

namespace umbra::ui {
namespace {

struct StatisticsContext {
  UiState* next;
  Micros now_us;
  const ArmTimer* arm;

  [[nodiscard]] std::uint64_t Arm(TimerKind kind, Micros delay_us) const {
    return (*arm)(kind, delay_us);
  }
};

void ShowCode(const StatisticsContext& context, bool touch) {
  StatisticsState& statistics = context.next->statistics;
  if (statistics.code) {
    return;
  }
  context.next->menu = menu::Closed{};
  statistics.code = StatisticsCode{.entered = {},
                                   .result = StatisticsCodeResult::kPending,
                                   .touch = touch,
                                   .changed_us = context.now_us,
                                   .timer = 0};
}

bool ClosesShownPanel(UiState& next) {
  if (!next.statistics.panel || MenuIsOpen(next)) {
    return false;
  }
  next.statistics.panel = false;
  return true;
}

void BeginHold(const StatisticsContext& context,
               const BeginStatisticsHold& begin) {
  StatisticsState& statistics = context.next->statistics;
  if (statistics.hold) {
    statistics.hold.reset();
    return;
  }
  statistics.hold = StatisticsHold{
      .touch = begin.touch,
      .key = begin.key,
      .revealed = false,
      .completed = false,
      .started_us = context.now_us,
      .reveal_timer =
          context.Arm(TimerKind::kStatisticsReveal, kStatisticsRevealUs),
      .hold_timer = context.Arm(TimerKind::kStatisticsHold, kStatisticsHoldUs)};
}

void EnterDirection(const StatisticsContext& context,
                    const EnterStatisticsCode& enter) {
  StatisticsState& statistics = context.next->statistics;
  if (!statistics.code) {
    if (ClosesShownPanel(*context.next)) {
      return;
    }
    ShowCode(context, enter.touch);
  }
  if (!statistics.code ||
      statistics.code->result != StatisticsCodeResult::kPending) {
    return;
  }
  StatisticsCode& code = *statistics.code;
  code.touch = code.touch || enter.touch;
  const Direction expected = kStatisticsCode.at(code.entered.size());
  code.entered.push_back(enter.direction);
  code.changed_us = context.now_us;
  Micros delay = kStatisticsIdleUs;
  if (enter.direction != expected) {
    code.result = StatisticsCodeResult::kWrong;
    delay = kStatisticsWrongUs;
  } else if (code.entered.size() == kStatisticsCode.size()) {
    code.result = StatisticsCodeResult::kAccepted;
    delay = kStatisticsAcceptedUs;
  }
  code.timer = context.Arm(TimerKind::kStatisticsCode, delay);
}

void CompleteHold(const StatisticsContext& context, StatisticsHold& hold) {
  hold.completed = true;
  hold.revealed = false;
  if (!ClosesShownPanel(*context.next)) {
    ShowCode(context, hold.touch);
  }
}

void ExpireCode(const StatisticsContext& context, std::uint64_t generation) {
  StatisticsState& statistics = context.next->statistics;
  if (!statistics.code || statistics.code->timer != generation) {
    return;
  }
  if (statistics.code->result == StatisticsCodeResult::kAccepted) {
    statistics.code.reset();
    statistics.panel = true;
    return;
  }
  statistics.code->entered.clear();
  statistics.code->result = StatisticsCodeResult::kPending;
  statistics.code->changed_us = context.now_us;
  statistics.code->timer = 0;
}

void ReduceTimer(const StatisticsContext& context, const TimerFired& timer) {
  if (timer.kind == TimerKind::kStatisticsCode) {
    ExpireCode(context, timer.generation);
    return;
  }
  auto& hold = context.next->statistics.hold;
  if (!hold || hold->completed) {
    return;
  }
  if (timer.kind == TimerKind::kStatisticsReveal &&
      timer.generation == hold->reveal_timer) {
    hold->revealed = true;
  } else if (timer.kind == TimerKind::kStatisticsHold &&
             timer.generation == hold->hold_timer) {
    CompleteHold(context, *hold);
  }
}

void MoveHold(StatisticsState& statistics, double distance_px) {
  const auto& hold = statistics.hold;
  if (hold && !hold->completed && !hold->key &&
      distance_px >
          (hold->touch ? kStatisticsFingerDrift : kStatisticsPointerDrift)) {
    statistics.hold.reset();
  }
}

void Close(StatisticsState& statistics) {
  if (statistics.code) {
    statistics.code.reset();
  } else {
    statistics.panel = false;
  }
}

void ReduceIntent(const StatisticsContext& context, const Intent& intent) {
  StatisticsState& statistics = context.next->statistics;
  if (const auto* begin = std::get_if<BeginStatisticsHold>(&intent)) {
    BeginHold(context, *begin);
  } else if (const auto* move = std::get_if<MoveStatisticsHold>(&intent)) {
    MoveHold(statistics, move->distance_px);
  } else if (std::holds_alternative<EndStatisticsHold>(intent) ||
             std::holds_alternative<CancelStatisticsHold>(intent) ||
             std::holds_alternative<OpenMenu>(intent)) {
    statistics.hold.reset();
  } else if (const auto* show = std::get_if<ShowStatisticsCode>(&intent)) {
    statistics.hold.reset();
    ShowCode(context, show->touch);
  } else if (const auto* enter = std::get_if<EnterStatisticsCode>(&intent)) {
    EnterDirection(context, *enter);
  } else if (std::holds_alternative<CloseStatistics>(intent)) {
    Close(statistics);
  }
}

}

std::optional<Direction> StatisticsSwipe(double dx, double dy) {
  if (std::fmax(std::fabs(dx), std::fabs(dy)) <= kStatisticsSwipeDistance) {
    return std::nullopt;
  }
  if (std::fabs(dx) > std::fabs(dy)) {
    return dx > 0 ? Direction::kRight : Direction::kLeft;
  }
  return dy > 0 ? Direction::kDown : Direction::kUp;
}

bool StatisticsAllowed(const UiState& state, const UiConfig& config) {
  return config.statistics && !InAdBreak(state) &&
         !Is<playback::Error>(state.playback) && !InPip(state) &&
         config.viewport_controls != ViewportControls::kMinimal;
}

void ReduceStatistics(UiState& next, const UiConfig& config, Micros now_us,
                      const Input& input, const ArmTimer& arm) {
  if (!StatisticsAllowed(next, config)) {
    next.statistics.hold.reset();
    next.statistics.code.reset();
    next.statistics.panel = next.statistics.panel && config.statistics;
    return;
  }
  const StatisticsContext context{.next = &next, .now_us = now_us, .arm = &arm};
  if (const auto* event = std::get_if<EngineEvent>(&input);
      event != nullptr && std::holds_alternative<StatisticsRequested>(*event)) {
    next.menu = menu::Closed{};
    next.statistics.hold.reset();
    next.statistics.code.reset();
    next.statistics.panel = true;
    return;
  }
  if (const auto* timer = std::get_if<TimerFired>(&input)) {
    ReduceTimer(context, *timer);
  } else if (const auto* intent = std::get_if<Intent>(&input)) {
    ReduceIntent(context, *intent);
  }
}

}
