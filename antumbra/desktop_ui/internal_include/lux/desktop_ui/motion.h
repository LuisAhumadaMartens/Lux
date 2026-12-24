#ifndef LUX_DESKTOP_UI_MOTION_H_
#define LUX_DESKTOP_UI_MOTION_H_

#include <cstdint>
#include <functional>
#include <optional>

#include "lux/design_tokens/design_tokens.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/ui/driver.h"

namespace lux::desktop_ui {

inline constexpr std::int64_t kSystemMotionRefreshUs = 1000000;

bool SystemPrefersReducedMotion();

design_tokens::Motion ResolveMotion(umbra::settings::UiMotionReduce preference,
                                    bool system_reduced);

void ReportSystemMotion(umbra::ui::UiDriver& driver,
                        umbra::settings::UiMotionReduce preference,
                        bool system_reduced);

class SystemMotionPreference {
 public:
  explicit SystemMotionPreference(
      std::function<bool()> read = SystemPrefersReducedMotion);

  bool Reduced(std::int64_t now_us);

 private:
  std::function<bool()> read_;
  std::optional<std::int64_t> read_at_us_;
  bool reduced_ = false;
};

}

#endif
