#ifndef UMBRA_UI_STATISTICS_H_
#define UMBRA_UI_STATISTICS_H_

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "umbra/ui/types.h"

namespace umbra::ui {

inline constexpr std::array<Direction, 5> kStatisticsCode{
    Direction::kUp, Direction::kRight, Direction::kDown, Direction::kLeft,
    Direction::kUp};
inline constexpr Micros kStatisticsRevealUs = 600'000;
inline constexpr Micros kStatisticsHoldUs = 5'000'000;
inline constexpr Micros kStatisticsWrongUs = 420'000;
inline constexpr Micros kStatisticsAcceptedUs = 560'000;
inline constexpr Micros kStatisticsIdleUs = 4'000'000;
inline constexpr double kStatisticsFingerDrift = 44;
inline constexpr double kStatisticsPointerDrift = 24;
inline constexpr double kStatisticsSwipeDistance = 26;

struct StatisticsHold {
  bool touch = false;
  bool key = false;
  bool revealed = false;
  bool completed = false;
  Micros started_us = 0;
  std::uint64_t reveal_timer = 0;
  std::uint64_t hold_timer = 0;
  friend bool operator==(const StatisticsHold&,
                         const StatisticsHold&) = default;
};

enum class StatisticsCodeResult : std::uint8_t { kPending, kWrong, kAccepted };

struct StatisticsCode {
  std::vector<Direction> entered;
  StatisticsCodeResult result = StatisticsCodeResult::kPending;
  bool touch = false;
  Micros changed_us = 0;
  std::uint64_t timer = 0;
  friend bool operator==(const StatisticsCode&,
                         const StatisticsCode&) = default;
};

struct StatisticsState {
  std::optional<StatisticsHold> hold;
  std::optional<StatisticsCode> code;
  bool panel = false;
  friend bool operator==(const StatisticsState&,
                         const StatisticsState&) = default;
};

[[nodiscard]] std::optional<Direction> StatisticsSwipe(double dx, double dy);

}

#endif
