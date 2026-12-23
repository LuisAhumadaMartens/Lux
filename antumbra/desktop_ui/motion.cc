#include "lux/desktop_ui/motion.h"

#include <cstdint>
#include <functional>
#include <utility>

#include "umbra/settings/settings_keys.h"

namespace lux::desktop_ui {

#ifndef __APPLE__
bool SystemPrefersReducedMotion() { return false; }
#endif

bool ReducesMotion(umbra::settings::UiMotionReduce preference,
                   bool system_reduced) {
  switch (preference) {
    case umbra::settings::UiMotionReduce::kAlways:
      return true;
    case umbra::settings::UiMotionReduce::kNever:
      return false;
    case umbra::settings::UiMotionReduce::kPlatform:
      break;
  }
  return system_reduced;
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
