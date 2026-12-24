#include "lux/desktop_ui/motion.h"

#include <cstdint>
#include <functional>
#include <utility>

#include "lux/design_tokens/design_tokens.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"

namespace lux::desktop_ui {

#ifndef __APPLE__
bool SystemPrefersReducedMotion() { return false; }
#endif

design_tokens::Motion ResolveMotion(umbra::settings::UiMotionReduce preference,
                                    bool system_reduced) {
  switch (preference) {
    case umbra::settings::UiMotionReduce::kAlways:
      return design_tokens::Motion::kReduced;
    case umbra::settings::UiMotionReduce::kNever:
      return design_tokens::Motion::kFull;
    case umbra::settings::UiMotionReduce::kPlatform:
      break;
  }
  return system_reduced ? design_tokens::Motion::kReduced
                        : design_tokens::Motion::kFull;
}

void ReportSystemMotion(umbra::ui::UiDriver& driver,
                        umbra::settings::UiMotionReduce preference,
                        bool system_reduced) {
  if (preference != umbra::settings::UiMotionReduce::kPlatform ||
      driver.State().system_reduced_motion == system_reduced) {
    return;
  }
  driver.Dispatch(umbra::ui::EngineEvent{
      umbra::ui::SystemMotionChanged{.reduced = system_reduced}});
}

SystemMotionPreference::SystemMotionPreference(std::function<bool()> read)
    : read_(std::move(read)) {}

bool SystemMotionPreference::Reduced(std::int64_t now_us) {
  if (!read_at_us_.has_value() || now_us < *read_at_us_ ||
      now_us - *read_at_us_ >= kSystemMotionRefreshUs) {
    read_at_us_ = now_us;
    reduced_ = read_ && read_();
  }
  return reduced_;
}

}
