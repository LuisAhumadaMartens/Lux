#include "lux/desktop_ui/motion.h"

#import <AppKit/AppKit.h>

namespace lux::desktop_ui {

bool SystemPrefersReducedMotion() {
  @autoreleasepool {
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
  }
}

}
