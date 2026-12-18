#ifndef LUX_DESKTOP_UI_ACCESSIBILITY_BRIDGE_H_
#define LUX_DESKTOP_UI_ACCESSIBILITY_BRIDGE_H_

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
#include "umbra/ui/input.h"

namespace lux::desktop_ui {

struct AccessibilityRequest {
  std::uint32_t id = 0;
  AccessibleAction action = AccessibleAction::kPress;
  std::optional<double> value;
  friend bool operator==(const AccessibilityRequest&,
                         const AccessibilityRequest&) = default;
};

using AccessibilityRequestSink =
    std::function<void(const AccessibilityRequest&)>;

class AccessibilityBridge {
 public:
  virtual ~AccessibilityBridge() = default;
  virtual void Apply(const AccessibilityTree& tree,
                     const AccessibilityUpdate& update) = 0;
};

[[nodiscard]] std::unique_ptr<AccessibilityBridge>
CreatePlatformAccessibilityBridge(SDL_Window* window,
                                  const AccessibilityRequestSink& sink);

[[nodiscard]] std::optional<umbra::ui::Intent> IntentForRequest(
    const AccessibilityTree& tree, const AccessibilityRequest& request);

}

#endif
