#ifndef LUX_DESKTOP_UI_ACCESSIBILITY_BRIDGE_MAC_H_
#define LUX_DESKTOP_UI_ACCESSIBILITY_BRIDGE_MAC_H_

#include <memory>

#include "lux/desktop_ui/accessibility_bridge.h"

#ifdef __OBJC__
@class NSView;

namespace lux::desktop_ui {

[[nodiscard]] std::unique_ptr<AccessibilityBridge> CreateViewAccessibilityBridge(
    NSView* view, AccessibilityRequestSink sink);

}
#endif

#endif
