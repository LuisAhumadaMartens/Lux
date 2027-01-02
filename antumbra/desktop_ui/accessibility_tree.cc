#include "lux/desktop_ui/accessibility_tree.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_list.h"
#include "lux/desktop_ui/menu_values.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlKind;
using umbra::ui::ControlView;
using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;

constexpr auto ActionBits(AccessibleAction action) {
  return static_cast<std::uint8_t>(action);
}

std::uint32_t ControlNodeId(ControlId id) {
  return kAccessibleControlBase + static_cast<std::uint32_t>(id);
}

std::optional<ControlId> ControlOf(std::uint32_t id) {
  if (id < kAccessibleControlBase || id >= kAccessibleMenuHeaderId) {
    return std::nullopt;
  }
  return static_cast<ControlId>(id - kAccessibleControlBase);
}

AccessibleRole RoleOf(const ControlView& control) {
  switch (control.kind) {
    case ControlKind::kToggleButton:
      return AccessibleRole::kToggleButton;
    case ControlKind::kSlider:
      return AccessibleRole::kSlider;
    case ControlKind::kMenuButton:
      return AccessibleRole::kMenuButton;
    case ControlKind::kButton:
    case ControlKind::kCustom:
      break;
  }
  return control.pressed.has_value() ? AccessibleRole::kToggleButton
                                     : AccessibleRole::kButton;
}

const MenuNode* MenuLevel(const umbra::ui::MenuSection& menu) {
  if (!menu.open || menu.root == nullptr) {
    return nullptr;
  }
  const MenuNode* node = menu.root.get();
  for (const std::uint32_t index : menu.path) {
    if (index >= node->children.size()) {
      return nullptr;
    }
    node = &node->children[index];
  }
  return node->children.empty() ? nullptr : node;
}

AccessibleNode ControlNode(const ControlView& control, const Layout& layout,
                           const StringCatalogue& catalogue, bool hidden) {
  AccessibleNode node;
  node.id = ControlNodeId(control.id);
  node.role = RoleOf(control);
  node.name = control.label_key.empty()
                  ? control.name
                  : catalogue.Resolve(control.label_key, {});
  if (control.value_text.has_value()) {
    node.value_text =
        catalogue.Resolve(control.value_text->key, control.value_text->args);
  }
  node.enabled = control.enabled;
  node.focusable = control.focusable;
  node.pressed = control.pressed;
  node.expanded = control.expanded;
  const auto placed =
      std::ranges::find(layout.controls, control.id, &ControlLayout::id);
  if (placed != layout.controls.end()) {
    node.bounds = placed->hit;
  }
  const bool centre = control.id == ControlId::kPlayPause &&
                      placed == layout.controls.end() && layout.centre_play &&
                      layout.centre_play->pressable;
  if (centre) {
    node.bounds = layout.centre_play->box;
  }
  node.offscreen = hidden || (placed == layout.controls.end() && !centre);
  if (control.focusable) {
    node.actions |= ActionBits(AccessibleAction::kFocus);
  }
  if (!control.enabled) {
    return node;
  }
  if (node.role == AccessibleRole::kSlider) {
    node.value_min = control.value_min;
    node.value_max = control.value_max;
    node.value_now = control.value_now;
    node.actions |= ActionBits(AccessibleAction::kIncrement) |
                    ActionBits(AccessibleAction::kDecrement) |
                    ActionBits(AccessibleAction::kSetValue);
  } else {
    node.actions |= ActionBits(AccessibleAction::kPress);
  }
  return node;
}

std::string MenuValue(const MenuRowLayout& row) {
  std::string value = row.value.has_value() ? row.value->text : "";
  if (row.tag.has_value()) {
    value += value.empty() ? "" : " ";
    value += row.tag->text.text;
  }
  return value;
}

void DescribeMenuItem(const MenuRowLayout& row, const MenuNode& item,
                      AccessibleNode& node) {
  node.value_text = MenuValue(row);
  switch (item.kind) {
    case MenuItemKind::kSubmenu:
      node.role = AccessibleRole::kMenuItem;
      node.expanded = row.category && row.selected;
      break;
    case MenuItemKind::kChoice:
      node.role = AccessibleRole::kMenuItemRadio;
      node.checked = item.selected;
      break;
    case MenuItemKind::kToggle:
      node.role = AccessibleRole::kMenuItemCheckbox;
      node.checked = item.selected;
      break;
  }
  if (row.action) {
    node.role = AccessibleRole::kMenuItem;
    node.checked.reset();
  }
  if (row.command) {
    node.role = AccessibleRole::kMenuItem;
    node.checked.reset();
  }
}

umbra::ui::MenuPick MenuRowPick(std::uint32_t id, const AccessibleNode& node) {
  umbra::ui::MenuPick pick{
      .index = 0, .presented_item = node.menu_target, .section = std::nullopt};
  if (id >= kAccessibleMenuCategoryBase) {
    pick.index = id - kAccessibleMenuCategoryBase;
    return pick;
  }
  const std::uint32_t offset = id - kAccessibleMenuItemBase;
  pick.index = offset % kMenuSectionStride;
  if (offset >= kMenuSectionStride) {
    pick.section = (offset / kMenuSectionStride) - 1;
  }
  return pick;
}

bool IsListLook(const MenuLayout& placed) {
  return placed.look.has_value() && placed.look->kind == MenuLookKind::kList;
}

const MenuNode* ChoiceLevel(const umbra::ui::MenuSection& menu,
                            const MenuLayout& placed, const MenuNode* level) {
  if (!IsListLook(placed) || menu.plugin) {
    return level;
  }
  const std::uint32_t shown = ShownCategory(menu);
  return shown < menu.root->children.size() ? &menu.root->children[shown]
                                            : nullptr;
}

bool PlaceMenuNode(const umbra::ui::MenuSection& menu, const MenuLayout& placed,
                   const MenuRowLayout& row, const MenuNode* choices,
                   const StringCatalogue& catalogue, AccessibleNode& node) {
  const MenuNode* column = choices;
  std::uint32_t section = 0;
  if (row.section >= 0) {
    const auto at = static_cast<std::size_t>(row.section);
    column =
        at < menu.root->children.size() ? &menu.root->children[at] : nullptr;
    section = static_cast<std::uint32_t>(row.section) + 1;
    if (column != nullptr) {
      node.description =
          catalogue.Resolve(column->label_key, column->label_args);
    }
  } else if (row.category ||
             (placed.page != nullptr && placed.page->id == menu.root->id)) {
    column = menu.root.get();
  }
  if (column == nullptr || row.item < 0 ||
      static_cast<std::size_t>(row.item) >= column->children.size()) {
    return false;
  }
  const auto index = static_cast<std::uint32_t>(row.item);
  node.id =
      (row.category ? kAccessibleMenuCategoryBase : kAccessibleMenuItemBase) +
      (section * kMenuSectionStride) + index;
  node.position = index + 1;
  node.set_size = static_cast<std::uint32_t>(column->children.size());
  node.offscreen = row.hit.Empty();
  const MenuNode& item = column->children[index];
  DescribeMenuItem(row, item, node);
  node.enabled = !item.disabled;
  return true;
}

void AddMenu(const umbra::ui::MenuSection& menu, const Layout& layout,
             const StringCatalogue& catalogue, AccessibilityTree& tree) {
  const MenuNode* level = MenuLevel(menu);
  if (level == nullptr || !layout.menu.has_value()) {
    return;
  }
  AccessibleNode container;
  container.id = kAccessibleMenuId;
  container.role = AccessibleRole::kMenu;
  container.bounds = layout.menu->panel;
  container.name = IsListLook(*layout.menu) && layout.menu->title.has_value()
                       ? layout.menu->title->text
                       : catalogue.Resolve("control.settings", {});
  if (!level->body.empty()) {
    container.description = level->body;
  }
  if (level->percentage.has_value()) {
    if (!container.description.empty()) {
      container.description += " ";
    }
    container.description += MenuPercent(catalogue, *level->percentage);
  }
  const MenuNode* choices = ChoiceLevel(menu, *layout.menu, level);
  std::vector<AccessibleNode> rows;
  for (const MenuRowLayout& row : layout.menu->rows) {
    AccessibleNode node;
    node.bounds = row.hit;
    node.menu_target = row.target;
    node.name = row.name.empty() ? row.label.text : row.name;
    node.focusable = true;
    node.focused = row.highlighted;
    if (!row.disabled) {
      node.actions = ActionBits(AccessibleAction::kPress);
    }
    if (row.header) {
      container.name = row.label.text;
      node.id = kAccessibleMenuHeaderId;
      node.role = AccessibleRole::kMenuItem;
      node.expanded = true;
    } else if (!PlaceMenuNode(menu, *layout.menu, row, choices, catalogue,
                              node)) {
      continue;
    }
    if (node.focused) {
      tree.focus = node.id;
    }
    container.children.push_back(node.id);
    rows.push_back(std::move(node));
  }
  if (const auto& close = layout.menu->close) {
    AccessibleNode node;
    node.id = kAccessibleMenuCloseId;
    node.role = AccessibleRole::kButton;
    node.name = catalogue.Resolve("menu.close", {});
    node.bounds = close->hit;
    node.focusable = true;
    node.actions = ActionBits(AccessibleAction::kPress);
    container.children.push_back(node.id);
    rows.push_back(std::move(node));
  }
  tree.nodes.front().children.push_back(container.id);
  tree.nodes.push_back(std::move(container));
  for (AccessibleNode& row : rows) {
    tree.nodes.push_back(std::move(row));
  }
}

std::string ErrorActionName(const ErrorLayout& error, ErrorAction action,
                            const StringCatalogue& catalogue) {
  const bool open = error.details && error.details->open;
  switch (action) {
    case ErrorAction::kRetry:
      return catalogue.Resolve("error.retry", {});
    case ErrorAction::kCopy:
      return catalogue.Resolve(
          open ? "error.copy_details" : "error.copy_code",
          {umbra::ui::TextArg{.name = "code", .value = error.code}});
    case ErrorAction::kLeaveFullscreen:
      return catalogue.Resolve("error.leave_fullscreen", {});
    case ErrorAction::kDetails:
      return catalogue.Resolve(open ? "error.hide_details" : "error.details",
                               {});
    case ErrorAction::kBack:
      return catalogue.Resolve("error.back", {});
  }
  return {};
}

void AddError(const Layout& layout, const StringCatalogue& catalogue,
              AccessibilityTree& tree) {
  AccessibleNode error;
  error.id = kAccessibleErrorId;
  error.role = AccessibleRole::kAlert;
  if (layout.error.has_value()) {
    error.name = layout.error->heading;
    error.description = layout.error->advice;
    if (layout.error->details) {
      for (const std::string& row : layout.error->details->rows) {
        absl::StrAppend(&error.description, "\n", row);
      }
    }
    error.bounds = layout.error->panel;
  } else {
    error.name = catalogue.Resolve("error.title", {});
  }
  tree.nodes.front().children.push_back(error.id);
  tree.nodes.push_back(std::move(error));
  if (layout.error.has_value()) {
    for (const ErrorButton& button : layout.error->buttons) {
      AccessibleNode action;
      action.id = kAccessibleErrorActionBase +
                  static_cast<std::uint32_t>(button.action);
      action.role = AccessibleRole::kButton;
      action.bounds = button.hit;
      action.focusable = true;
      action.actions = ActionBits(AccessibleAction::kFocus) |
                       ActionBits(AccessibleAction::kPress);
      action.name = ErrorActionName(*layout.error, button.action, catalogue);
      if (layout.error->focus == button.action) {
        tree.focus = action.id;
      }
      tree.nodes.front().children.push_back(action.id);
      tree.nodes.push_back(std::move(action));
    }
  }
}

void AddNotice(const NoticeLayout& notice, const StringCatalogue& catalogue,
               AccessibilityTree& tree) {
  AccessibleNode status;
  status.id = kAccessibleNoticeId;
  status.role = AccessibleRole::kStatus;
  status.name = notice.message;
  status.bounds = notice.card;
  tree.nodes.front().children.push_back(status.id);
  tree.nodes.push_back(std::move(status));
  if (notice.close.Empty()) {
    return;
  }
  AccessibleNode dismiss;
  dismiss.id = kAccessibleNoticeCloseId;
  dismiss.role = AccessibleRole::kButton;
  dismiss.name = catalogue.Resolve("notice.dismiss", {});
  dismiss.bounds = notice.close;
  dismiss.focusable = true;
  dismiss.actions = ActionBits(AccessibleAction::kPress);
  tree.nodes.front().children.push_back(dismiss.id);
  tree.nodes.push_back(std::move(dismiss));
}

void AddReconnecting(const Layout& layout, AccessibilityTree& tree) {
  if (!layout.reconnecting.has_value()) {
    return;
  }
  AccessibleNode status;
  status.id = kAccessibleReconnectingId;
  status.role = AccessibleRole::kStatus;
  status.name = layout.reconnecting->message;
  status.bounds = layout.reconnecting->bounds;
  tree.nodes.front().children.push_back(status.id);
  tree.nodes.push_back(std::move(status));
}

void AddEnding(const Layout& layout, AccessibilityTree& tree) {
  if (!layout.up_next.has_value()) {
    return;
  }
  AccessibleNode card;
  card.id = kAccessibleUpNextId;
  card.role = AccessibleRole::kGroup;
  card.name = layout.up_next->heading;
  card.description = layout.up_next->title.text;
  if (layout.up_next->duration.has_value()) {
    card.value_text = layout.up_next->duration->text;
  }
  card.bounds = layout.up_next->card;
  tree.nodes.front().children.push_back(card.id);
  tree.nodes.push_back(std::move(card));
}

void AddStatistics(const Layout& layout, const StringCatalogue& catalogue,
                   AccessibilityTree& tree) {
  if (layout.statistics_code.has_value()) {
    AccessibleNode code;
    code.id = kAccessibleStatisticsCodeId;
    code.role = AccessibleRole::kGroup;
    code.name = layout.statistics_code->label;
    code.value_text = layout.statistics_code->progress;
    code.bounds = layout.statistics_code->area;
    tree.nodes.front().children.push_back(code.id);
    tree.nodes.push_back(std::move(code));
  }
  if (!layout.statistics_panel.has_value()) {
    return;
  }
  AccessibleNode panel;
  panel.id = kAccessibleStatisticsId;
  panel.role = AccessibleRole::kGroup;
  panel.name = layout.statistics_panel->label;
  panel.description = absl::StrJoin(layout.statistics_panel->spoken, "\n");
  panel.bounds = layout.statistics_panel->panel;
  tree.nodes.front().children.push_back(panel.id);
  tree.nodes.push_back(std::move(panel));
  AccessibleNode close;
  close.id = kAccessibleStatisticsCloseId;
  close.role = AccessibleRole::kButton;
  close.name = catalogue.Resolve("statistics.close", {});
  close.bounds = layout.statistics_panel->close.hit;
  close.focusable = true;
  close.actions = ActionBits(AccessibleAction::kPress);
  tree.nodes.front().children.push_back(close.id);
  tree.nodes.push_back(std::move(close));
  if (!layout.statistics_panel->copy.has_value()) {
    return;
  }
  AccessibleNode copy;
  copy.id = kAccessibleStatisticsCopyId;
  copy.role = AccessibleRole::kButton;
  copy.name = catalogue.Resolve(
      layout.statistics_panel->copied ? "statistics.copied" : "statistics.copy",
      {});
  copy.bounds = layout.statistics_panel->copy->hit;
  copy.focusable = true;
  copy.actions = ActionBits(AccessibleAction::kPress);
  tree.nodes.front().children.push_back(copy.id);
  tree.nodes.push_back(std::move(copy));
}

void AddControls(const umbra::ui::ViewModel& view_model, const Layout& layout,
                 const StringCatalogue& catalogue, AccessibilityTree& tree) {
  const bool hidden = !view_model.modes.chrome_visible;
  const std::optional<ControlId> target = view_model.focus.target;
  for (const ControlView& control : view_model.controls.controls) {
    const bool card = control.id == ControlId::kUpNextPlay ||
                      control.id == ControlId::kUpNextCancel;
    if (!control.visible ||
        (!card && !umbra::ui::AllowsViewportControl(layout.viewport_controls,
                                                    control.id)) ||
        (control.id == ControlId::kVolume &&
         (view_model.modes.layout == umbra::ui::Layout::kTv ||
          !layout.volume_available)) ||
        layout.MenuCoversChrome()) {
      continue;
    }
    AccessibleNode node =
        ControlNode(control, layout, catalogue, hidden && !card);
    if (target.has_value() && *target == control.id && node.focusable) {
      node.focused = true;
      tree.focus = node.id;
    }
    tree.nodes.front().children.push_back(node.id);
    tree.nodes.push_back(std::move(node));
  }

  AddMenu(view_model.menu, layout, catalogue, tree);
}

const AccessibleNode* Pressable(const AccessibilityTree& tree, std::uint32_t id,
                                AccessibleAction action) {
  const AccessibleNode* node = tree.Find(id);
  if (node == nullptr || !node->enabled || !node->Supports(action)) {
    return nullptr;
  }
  return node;
}

}

const AccessibleNode* AccessibilityTree::Find(std::uint32_t id) const {
  const auto found = std::ranges::find(nodes, id, &AccessibleNode::id);
  return found == nodes.end() ? nullptr : &*found;
}

AccessibilityTree BuildAccessibilityTree(const AccessibilityInput& input) {
  AccessibilityTree tree;
  const umbra::ui::ViewModel& view_model = *input.view_model;
  const Layout& layout = *input.layout;
  const StringCatalogue& catalogue = *input.catalogue;
  const umbra::ui::ModesSection& modes = view_model.modes;

  AccessibleNode root;
  root.id = kAccessibleRootId;
  root.role = AccessibleRole::kGroup;
  root.bounds = Rect{0, 0, layout.viewport.width, layout.viewport.height};
  root.busy = modes.spinner;
  tree.nodes.push_back(std::move(root));

  if (modes.error.has_value()) {
    AddError(layout, catalogue, tree);
  }

  const bool counts_down =
      layout.ad_bar.has_value() && !layout.ad_bar->countdown.empty();
  if (modes.ad_active && (layout.ad_position.has_value() ||
                          layout.ad_countdown.has_value() || counts_down)) {
    AccessibleNode status;
    status.id = kAccessibleAdStatusId;
    status.role = AccessibleRole::kStatus;
    if (layout.ad_position.has_value()) {
      status.name = layout.ad_position->text;
    }
    if (layout.ad_countdown.has_value()) {
      status.value_text = layout.ad_countdown->text;
    } else if (counts_down) {
      status.value_text = layout.ad_bar->countdown;
    }
    tree.nodes.front().children.push_back(status.id);
    tree.nodes.push_back(std::move(status));
  }

  if (layout.notice.has_value()) {
    AddNotice(*layout.notice, catalogue, tree);
  }

  AddReconnecting(layout, tree);

  AddStatistics(layout, catalogue, tree);
  AddEnding(layout, tree);

  const bool covered = layout.statistics_panel.has_value() &&
                       layout.statistics_panel->small && !modes.touch_input;
  if (layout.live_ended.has_value() && !covered) {
    AccessibleNode status;
    status.id = kAccessibleLiveEndedId;
    status.role = AccessibleRole::kStatus;
    status.name = layout.live_ended->message;
    status.bounds = layout.live_ended->box;
    tree.nodes.front().children.push_back(status.id);
    tree.nodes.push_back(std::move(status));
  }

  if (!layout.error.has_value() && !covered) {
    AddControls(view_model, layout, catalogue, tree);
  }

  if (tree.focus.has_value()) {
    for (AccessibleNode& node : tree.nodes) {
      node.focused = node.id == *tree.focus;
    }
  }

  for (const umbra::ui::Announcement& announcement :
       view_model.announcements.queue) {
    if (announcement.sequence <= input.announced_through) {
      continue;
    }
    tree.announcements.push_back(AccessibleAnnouncement{
        .sequence = announcement.sequence,
        .text = announcement.key == "announce.error" && layout.error.has_value()
                    ? layout.error->heading
                    : catalogue.Resolve(announcement.key, announcement.args),
        .politeness = announcement.politeness});
  }
  return tree;
}

std::optional<umbra::ui::Intent> IntentForAction(const AccessibilityTree& tree,
                                                 std::uint32_t id,
                                                 AccessibleAction action) {
  const AccessibleNode* node = Pressable(tree, id, action);
  if (node == nullptr) {
    return std::nullopt;
  }
  if (id == kAccessibleNoticeCloseId) {
    return action == AccessibleAction::kPress
               ? std::optional<umbra::ui::Intent>(umbra::ui::DismissNotice{})
               : std::nullopt;
  }
  if (id == kAccessibleStatisticsCloseId) {
    return action == AccessibleAction::kPress
               ? std::optional<umbra::ui::Intent>(umbra::ui::CloseStatistics{})
               : std::nullopt;
  }
  if (id == kAccessibleMenuCloseId) {
    return action == AccessibleAction::kPress
               ? std::optional<umbra::ui::Intent>(umbra::ui::OpenMenu{})
               : std::nullopt;
  }
  if (id == kAccessibleMenuHeaderId) {
    return action == AccessibleAction::kPress
               ? std::optional<umbra::ui::Intent>(
                     umbra::ui::MenuBack{.presented_page = node->menu_target})
               : std::nullopt;
  }
  if (id >= kAccessibleMenuItemBase) {
    return action == AccessibleAction::kPress
               ? std::optional<umbra::ui::Intent>(MenuRowPick(id, *node))
               : std::nullopt;
  }
  const std::optional<ControlId> control = ControlOf(id);
  if (!control.has_value()) {
    return std::nullopt;
  }
  const int steps = action == AccessibleAction::kIncrement ? 1 : -1;
  switch (action) {
    case AccessibleAction::kFocus:
      return umbra::ui::Intent{umbra::ui::FocusControl{.id = *control}};
    case AccessibleAction::kPress:
      return umbra::ui::Intent{umbra::ui::Activate{.id = *control}};
    case AccessibleAction::kIncrement:
    case AccessibleAction::kDecrement:
      if (*control == ControlId::kSeekBar) {
        return umbra::ui::Intent{umbra::ui::SeekSteps{.steps = steps}};
      }
      if (*control == ControlId::kVolume) {
        return umbra::ui::Intent{umbra::ui::VolumeSteps{.steps = steps}};
      }
      return std::nullopt;
    case AccessibleAction::kSetValue:
      return std::nullopt;
  }
  return std::nullopt;
}

std::optional<umbra::ui::Intent> IntentForValue(const AccessibilityTree& tree,
                                                std::uint32_t id,
                                                double value) {
  const AccessibleNode* node = Pressable(tree, id, AccessibleAction::kSetValue);
  if (node == nullptr || !node->value_min.has_value() ||
      !node->value_max.has_value() || *node->value_max <= *node->value_min ||
      std::isnan(value)) {
    return std::nullopt;
  }
  const double fraction = std::clamp(
      (value - *node->value_min) / (*node->value_max - *node->value_min), 0.0,
      1.0);
  const std::optional<ControlId> control = ControlOf(id);
  if (control == ControlId::kSeekBar) {
    return umbra::ui::Intent{umbra::ui::SeekToFraction{.fraction = fraction}};
  }
  if (control == ControlId::kVolume) {
    return umbra::ui::Intent{umbra::ui::SetVolume{.volume = fraction}};
  }
  return std::nullopt;
}

}
