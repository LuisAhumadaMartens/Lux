#ifndef LUX_DESKTOP_UI_ACCESSIBILITY_TREE_H_
#define LUX_DESKTOP_UI_ACCESSIBILITY_TREE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

enum class AccessibleRole : std::uint8_t {
  kGroup,
  kButton,
  kToggleButton,
  kSlider,
  kMenuButton,
  kMenu,
  kMenuItem,
  kMenuItemRadio,
  kMenuItemCheckbox,
  kAlert,
  kStatus
};

enum class AccessibleAction : std::uint8_t {
  kFocus = 1U << 0U,
  kPress = 1U << 1U,
  kIncrement = 1U << 2U,
  kDecrement = 1U << 3U,
  kSetValue = 1U << 4U
};

inline constexpr std::uint32_t kAccessibleRootId = 1;
inline constexpr std::uint32_t kAccessibleErrorId = 2;
inline constexpr std::uint32_t kAccessibleMenuId = 3;
inline constexpr std::uint32_t kAccessibleAdStatusId = 4;
inline constexpr std::uint32_t kAccessibleErrorActionBase = 8;
inline constexpr std::uint32_t kAccessibleMenuCloseId = 5;
inline constexpr std::uint32_t kAccessibleNoticeId = 6;
inline constexpr std::uint32_t kAccessibleNoticeCloseId = 7;
inline constexpr std::uint32_t kAccessibleUpNextId = 9;
inline constexpr std::uint32_t kAccessibleStatisticsId = 16;
inline constexpr std::uint32_t kAccessibleStatisticsCloseId = 17;
inline constexpr std::uint32_t kAccessibleStatisticsCodeId = 18;
inline constexpr std::uint32_t kAccessibleStatisticsCopyId = 19;
inline constexpr std::uint32_t kAccessibleLiveEndedId = 20;
inline constexpr std::uint32_t kAccessibleReconnectingId = 21;
inline constexpr std::uint32_t kAccessibleControlBase = 0x100;
inline constexpr std::uint32_t kAccessibleMenuHeaderId = 0x10000;
inline constexpr std::uint32_t kAccessibleMenuItemBase = 0x10001;
inline constexpr std::uint32_t kMenuSectionStride = 0x1000;
inline constexpr std::uint32_t kAccessibleMenuCategoryBase = 0x20000;

struct AccessibleNode {
  std::uint32_t id = 0;
  AccessibleRole role = AccessibleRole::kGroup;
  std::string name;
  std::string description;
  std::string value_text;
  std::optional<double> value_min;
  std::optional<double> value_max;
  std::optional<double> value_now;
  Rect bounds;
  bool enabled = true;
  bool focusable = false;
  bool focused = false;
  bool offscreen = false;
  bool busy = false;
  std::optional<bool> pressed;
  std::optional<bool> expanded;
  std::optional<bool> checked;
  std::optional<std::uint32_t> position;
  std::optional<std::uint32_t> set_size;
  std::uint8_t actions = 0;
  std::vector<std::uint32_t> children;
  std::shared_ptr<const umbra::ui::MenuNode> menu_target;

  [[nodiscard]] bool Supports(AccessibleAction action) const {
    return (actions & static_cast<std::uint8_t>(action)) != 0;
  }
};

struct AccessibleAnnouncement {
  std::uint64_t sequence = 0;
  std::string text;
  umbra::ui::Politeness politeness = umbra::ui::Politeness::kPolite;
  friend bool operator==(const AccessibleAnnouncement&,
                         const AccessibleAnnouncement&) = default;
};

struct AccessibilityTree {
  std::vector<AccessibleNode> nodes;
  std::optional<std::uint32_t> focus;
  std::vector<AccessibleAnnouncement> announcements;

  [[nodiscard]] const AccessibleNode* Find(std::uint32_t id) const;
};

struct AccessibilityInput {
  const umbra::ui::ViewModel* view_model = nullptr;
  const Layout* layout = nullptr;
  const StringCatalogue* catalogue = nullptr;
  std::uint64_t announced_through = 0;
};

[[nodiscard]] AccessibilityTree BuildAccessibilityTree(
    const AccessibilityInput& input);

[[nodiscard]] std::optional<umbra::ui::Intent> IntentForAction(
    const AccessibilityTree& tree, std::uint32_t id, AccessibleAction action);

[[nodiscard]] std::optional<umbra::ui::Intent> IntentForValue(
    const AccessibilityTree& tree, std::uint32_t id, double value);

}

#endif
