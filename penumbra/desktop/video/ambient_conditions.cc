#include "penumbra/desktop/video/ambient_fill.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace penumbra::desktop {
#ifdef _WIN32
namespace {

bool UnderMemoryPressure() {
  static const HANDLE notification =
      CreateMemoryResourceNotification(LowMemoryResourceNotification);
  BOOL low = FALSE;
  return notification != nullptr &&
         QueryMemoryResourceNotification(notification, &low) != 0 &&
         low != FALSE;
}

}
#endif

AmbientConditions ReadSystemAmbientConditions() {
  AmbientConditions conditions;
#ifdef _WIN32
  SYSTEM_POWER_STATUS power{};
  conditions.power_saving =
      GetSystemPowerStatus(&power) != 0 && power.SystemStatusFlag == 1;
  conditions.low_memory = UnderMemoryPressure();
#elif defined(__linux__) && !defined(__ANDROID__)
  conditions.power_saving =
      PlatformProfileSavesPower("/sys/firmware/acpi/platform_profile");
#endif
  return conditions;
}

}
