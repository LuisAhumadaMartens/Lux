#ifndef LUX_DESKTOP_UI_ACCESSIBILITY_PUBLISHER_H_
#define LUX_DESKTOP_UI_ACCESSIBILITY_PUBLISHER_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/input.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

class AccessibilityPublisher {
 public:
  explicit AccessibilityPublisher(std::unique_ptr<AccessibilityBridge> bridge);

  bool Publish(const umbra::ui::ViewModel& view_model, const Layout& layout,
               const StringCatalogue& catalogue);

  [[nodiscard]] std::optional<umbra::ui::Intent> Resolve(
      const AccessibilityRequest& request) const;

  [[nodiscard]] const AccessibilityTree* Tree() const {
    return tree_.has_value() ? &*tree_ : nullptr;
  }

 private:
  std::unique_ptr<AccessibilityBridge> bridge_;
  std::optional<AccessibilityTree> tree_;
  std::uint64_t announced_through_ = 0;
};

}

#endif
