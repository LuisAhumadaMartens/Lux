#ifndef LUX_DESKTOP_UI_ACCESSIBILITY_UPDATE_H_
#define LUX_DESKTOP_UI_ACCESSIBILITY_UPDATE_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "lux/desktop_ui/accessibility_tree.h"

namespace lux::desktop_ui {

enum class AccessibleChange : std::uint8_t {
  kName = 1U << 0U,
  kDescription = 1U << 1U,
  kValue = 1U << 2U,
  kState = 1U << 3U,
  kBounds = 1U << 4U,
  kChildren = 1U << 5U,
  kActions = 1U << 6U
};

struct AccessibleNodeChange {
  std::uint32_t id = 0;
  std::uint8_t changes = 0;

  [[nodiscard]] bool Has(AccessibleChange change) const {
    return (changes & static_cast<std::uint8_t>(change)) != 0;
  }
};

struct AccessibilityUpdate {
  std::vector<std::uint32_t> added;
  std::vector<std::uint32_t> removed;
  std::vector<AccessibleNodeChange> changed;
  bool focus_changed = false;
  std::optional<std::uint32_t> focus;
  std::vector<AccessibleAnnouncement> announcements;
  std::uint64_t announced_through = 0;

  [[nodiscard]] bool Empty() const {
    return added.empty() && removed.empty() && changed.empty() &&
           !focus_changed && announcements.empty();
  }
};

[[nodiscard]] AccessibilityUpdate DiffAccessibilityTrees(
    const AccessibilityTree* previous, const AccessibilityTree& next);

}

#endif
