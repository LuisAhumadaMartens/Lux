#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "penumbra/desktop/video/ambient_fill.h"

namespace penumbra::desktop {

AmbientConditions ReadSystemAmbientConditions() {
  @autoreleasepool {
    NSWorkspace* const workspace = NSWorkspace.sharedWorkspace;
    NSProcessInfo* const process = NSProcessInfo.processInfo;
    AmbientConditions conditions;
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
