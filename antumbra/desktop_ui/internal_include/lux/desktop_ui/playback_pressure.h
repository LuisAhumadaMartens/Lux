#ifndef LUX_DESKTOP_UI_PLAYBACK_PRESSURE_H_
#define LUX_DESKTOP_UI_PLAYBACK_PRESSURE_H_

#include <cstdint>
#include <functional>
#include <optional>

#include "penumbra/desktop/video/ambient_fill.h"
#include "umbra/player/port_access.h"
#include "umbra/ui/driver.h"

namespace lux::desktop_ui {

inline constexpr std::int64_t kMachineConditionsRefreshUs = 1000000;

class PlaybackPressureReporter {
 public:
  using ConditionsReader =
      std::function<penumbra::desktop::AmbientConditions()>;

  explicit PlaybackPressureReporter(
      ConditionsReader read = penumbra::desktop::ReadSystemAmbientConditions);

  void SetConditionsReader(ConditionsReader read);
  void Report(umbra::ui::UiDriver& driver,
              const umbra::player::internal::PlaybackPressure& playback);

 private:
  const penumbra::desktop::AmbientConditions& Conditions(std::int64_t now_us);

  ConditionsReader read_;
  penumbra::desktop::AmbientConditions conditions_;
  std::optional<std::int64_t> read_at_us_;
  std::optional<std::uint64_t> late_video_reports_;
};

}

#endif
