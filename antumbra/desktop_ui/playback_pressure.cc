#include "lux/desktop_ui/playback_pressure.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "penumbra/desktop/video/ambient_fill.h"
#include "umbra/player/port_access.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"

namespace lux::desktop_ui {

PlaybackPressureReporter::PlaybackPressureReporter(ConditionsReader read)
    : read_(std::move(read)) {}

void PlaybackPressureReporter::SetConditionsReader(ConditionsReader read) {
  read_ = std::move(read);
  read_at_us_.reset();
}

const penumbra::desktop::AmbientConditions&
PlaybackPressureReporter::Conditions(std::int64_t now_us) {
  if (!read_at_us_.has_value() || now_us < *read_at_us_ ||
      now_us - *read_at_us_ >= kMachineConditionsRefreshUs) {
    read_at_us_ = now_us;
    conditions_ = read_ ? read_() : penumbra::desktop::AmbientConditions{};
  }
  return conditions_;
}

void PlaybackPressureReporter::Report(
    umbra::ui::UiDriver& driver,
    const umbra::player::internal::PlaybackPressure& playback) {
  const penumbra::desktop::AmbientConditions& machine =
      Conditions(driver.NowMicros());
  const bool low_memory = playback.memory_constrained || machine.low_memory;
  const auto& reported = driver.State().environment;
  if (reported.low_memory != low_memory ||
      reported.power_saving != machine.power_saving ||
      reported.thermal != machine.thermal_pressure) {
    driver.Dispatch(
        umbra::ui::EngineEvent{umbra::ui::AnimationEnvironmentChanged{
            .low_memory = low_memory,
            .power_saving = machine.power_saving,
            .thermal = machine.thermal_pressure,
            .visible = reported.visible}});
  }
  const bool late = late_video_reports_.has_value() &&
                    playback.late_video_reports > *late_video_reports_;
  late_video_reports_ = playback.late_video_reports;
  if (late) {
    driver.Dispatch(umbra::ui::EngineEvent{umbra::ui::FrameLate{}});
  }
}

}
