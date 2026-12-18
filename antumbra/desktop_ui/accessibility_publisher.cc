#include "lux/desktop_ui/accessibility_publisher.h"

#include <SDL3/SDL_video.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/input.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

#ifndef __APPLE__
std::unique_ptr<AccessibilityBridge> CreatePlatformAccessibilityBridge(
    [[maybe_unused]] SDL_Window* window,
    [[maybe_unused]] const AccessibilityRequestSink& sink) {
  return nullptr;
}
#endif

std::optional<umbra::ui::Intent> IntentForRequest(
    const AccessibilityTree& tree, const AccessibilityRequest& request) {
  if (request.action == AccessibleAction::kSetValue) {
    return request.value.has_value()
               ? IntentForValue(tree, request.id, *request.value)
               : std::nullopt;
  }
  return IntentForAction(tree, request.id, request.action);
}

AccessibilityPublisher::AccessibilityPublisher(
    std::unique_ptr<AccessibilityBridge> bridge)
    : bridge_(std::move(bridge)) {}

bool AccessibilityPublisher::Publish(const umbra::ui::ViewModel& view_model,
                                     const Layout& layout,
                                     const StringCatalogue& catalogue) {
  AccessibilityTree next = BuildAccessibilityTree(
      AccessibilityInput{.view_model = &view_model,
                         .layout = &layout,
                         .catalogue = &catalogue,
                         .announced_through = announced_through_});
  const AccessibilityUpdate update = DiffAccessibilityTrees(Tree(), next);
  announced_through_ = std::max(announced_through_, update.announced_through);
  tree_ = std::move(next);
  if (bridge_ == nullptr || update.Empty()) {
    return false;
  }
  bridge_->Apply(*tree_, update);
  return true;
}

std::optional<umbra::ui::Intent> AccessibilityPublisher::Resolve(
    const AccessibilityRequest& request) const {
  if (!tree_.has_value()) {
    return std::nullopt;
  }
  return IntentForRequest(*tree_, request);
}

}
