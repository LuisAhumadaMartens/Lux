#include "lux/desktop_ui/accessibility_update.h"

#include <algorithm>
#include <cstdint>
#include <ranges>

#include "lux/desktop_ui/accessibility_tree.h"

namespace lux::desktop_ui {
namespace {

void Mark(std::uint8_t& changes, AccessibleChange change, bool differs) {
  if (differs) {
    changes |= static_cast<std::uint8_t>(change);
  }
}

bool SameElement(const AccessibleNode* previous, const AccessibleNode& next) {
  return previous != nullptr && previous->role == next.role &&
         previous->menu_target == next.menu_target;
}

std::uint8_t Changes(const AccessibleNode& before,
                     const AccessibleNode& after) {
  std::uint8_t changes = 0;
  Mark(changes, AccessibleChange::kName, before.name != after.name);
  Mark(changes, AccessibleChange::kDescription,
       before.description != after.description);
  Mark(changes, AccessibleChange::kValue,
       before.value_text != after.value_text ||
           before.value_min != after.value_min ||
           before.value_max != after.value_max ||
           before.value_now != after.value_now);
  Mark(changes, AccessibleChange::kState,
       before.enabled != after.enabled || before.focusable != after.focusable ||
           before.offscreen != after.offscreen || before.busy != after.busy ||
           before.pressed != after.pressed ||
           before.expanded != after.expanded ||
           before.checked != after.checked ||
           before.position != after.position ||
           before.set_size != after.set_size);
  Mark(changes, AccessibleChange::kBounds, before.bounds != after.bounds);
  Mark(changes, AccessibleChange::kChildren, before.children != after.children);
  Mark(changes, AccessibleChange::kActions, before.actions != after.actions);
  return changes;
}

std::uint64_t LastAnnounced(const AccessibilityTree* tree) {
  if (tree == nullptr || tree->announcements.empty()) {
    return 0;
  }
  return std::ranges::max(tree->announcements, {},
                          &AccessibleAnnouncement::sequence)
      .sequence;
}

}

AccessibilityUpdate DiffAccessibilityTrees(const AccessibilityTree* previous,
                                           const AccessibilityTree& next) {
  AccessibilityUpdate update;
  for (const AccessibleNode& node : next.nodes) {
    const AccessibleNode* before =
        previous == nullptr ? nullptr : previous->Find(node.id);
    if (!SameElement(before, node)) {
      update.added.push_back(node.id);
      continue;
    }
    if (const std::uint8_t changes = Changes(*before, node); changes != 0) {
      update.changed.push_back({.id = node.id, .changes = changes});
    }
  }
  if (previous != nullptr) {
    for (const AccessibleNode& node : previous->nodes) {
      const AccessibleNode* after = next.Find(node.id);
      if (!SameElement(after, node)) {
        update.removed.push_back(node.id);
      }
    }
  }
  const bool focus_replaced =
      next.focus.has_value() &&
      std::ranges::find(update.added, *next.focus) != update.added.end();
  update.focus = next.focus;
  update.focus_changed =
      (previous == nullptr ? next.focus.has_value()
                           : previous->focus != next.focus) ||
      focus_replaced;
  update.announced_through = LastAnnounced(previous);
  for (const AccessibleAnnouncement& announcement : next.announcements) {
    if (announcement.sequence > update.announced_through) {
      update.announcements.push_back(announcement);
    }
  }
  std::ranges::sort(update.announcements, {},
                    &AccessibleAnnouncement::sequence);
  if (!update.announcements.empty()) {
    update.announced_through = update.announcements.back().sequence;
  }
  return update;
}

}
