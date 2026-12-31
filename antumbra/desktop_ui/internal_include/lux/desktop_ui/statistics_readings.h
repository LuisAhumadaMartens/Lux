#ifndef LUX_DESKTOP_UI_STATISTICS_READINGS_H_
#define LUX_DESKTOP_UI_STATISTICS_READINGS_H_

#include "lux/desktop_ui/statistics.h"
#include "umbra/player/player.h"

namespace lux::desktop_ui {

[[nodiscard]] StatisticsReadings ReadStatisticsReadings(
    umbra::player::Player& player);

}

#endif
