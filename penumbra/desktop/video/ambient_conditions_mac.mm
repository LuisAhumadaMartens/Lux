#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <sys/sysctl.h>

#include <cstddef>

#include "penumbra/desktop/video/ambient_fill.h"

namespace penumbra::desktop {
namespace {

constexpr int kMemoryPressureWarning = 2;

bool UnderMemoryPressure() {
  int level = 0;
  size_t size = sizeof(level);
  return sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &size, nullptr, 0) == 0 &&
         level >= kMemoryPressureWarning;
}

}

AmbientConditions ReadSystemAmbientConditions() {
  @autoreleasepool {
    NSWorkspace* const workspace = NSWorkspace.sharedWorkspace;
    NSProcessInfo* const process = NSProcessInfo.processInfo;
    AmbientConditions conditions;
    conditions.low_memory = UnderMemoryPressure();
    conditions.reduced_motion = workspace.accessibilityDisplayShouldReduceMotion;
    conditions.reduced_transparency = workspace.accessibilityDisplayShouldReduceTransparency;
    conditions.high_contrast = workspace.accessibilityDisplayShouldIncreaseContrast;
    conditions.thermal_pressure = process.thermalState >= NSProcessInfoThermalStateSerious;
    if (@available(macOS 12.0, *)) {
      conditions.power_saving = process.lowPowerModeEnabled;
    }
    return conditions;
  }
}

}
