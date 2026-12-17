#include "lux/desktop_ui/motion.h"

#include <cstdint>
#include <functional>
#include <utility>

#include "lux/design_tokens/design_tokens.h"
#include "umbra/settings/settings_keys.h"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace lux::desktop_ui {

#ifdef __APPLE__
bool SystemPrefersReducedMotion() {
  const CFStringRef domain = CFSTR("com.apple.universalaccess");
  CFPreferencesAppSynchronize(domain);
  Boolean valid = 0;
  const Boolean reduced =
      CFPreferencesGetAppBooleanValue(CFSTR("reduceMotion"), domain, &valid);
  return valid != 0 && reduced != 0;
}
#else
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
