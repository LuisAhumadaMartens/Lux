#ifndef UMBRA_UI_STATISTICS_REDUCE_H_
#define UMBRA_UI_STATISTICS_REDUCE_H_

#include <cstdint>
#include <functional>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

using ArmTimer = std::function<std::uint64_t(TimerKind, Micros)>;

[[nodiscard]] bool StatisticsAllowed(const UiState& state,
                                     const UiConfig& config);

void ReduceStatistics(UiState& next, const UiConfig& config, Micros now_us,
                      const Input& input, const ArmTimer& arm);

}

#endif
