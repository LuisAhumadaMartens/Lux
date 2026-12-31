#include "umbra/ui/flat_menu.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {
namespace {

constexpr std::string_view kQualitySection = "quality";
constexpr std::string_view kAudioSection = "audio";
constexpr std::string_view kCaptionsSection = "captions";
constexpr std::size_t kInlineChoices = 2;

enum class Entry : std::uint8_t { kSelected, kFirst, kLast };

std::uint32_t EntryChild(const MenuNode& section, Entry entry) {
  if (entry == Entry::kLast) {
    return static_cast<std::uint32_t>(section.children.size() - 1);
  }
  if (entry == Entry::kFirst) {
    return 0;
  }
  const auto found =
      std::ranges::find(section.children, true, &MenuNode::selected);
  return found == section.children.end()
             ? 0
             : static_cast<std::uint32_t>(found - section.children.begin());
}

menu::Open LandedAt(const menu::Open& open, const MenuNode& root,
                    std::uint32_t item, Entry entry) {
  menu::Open landed = open;
  if (ShownInline(root.children[item])) {
    landed.path = {item};
    landed.highlighted = EntryChild(root.children[item], entry);
  } else {
    landed.path.clear();
    landed.highlighted = item;
  }
  return landed;
}

struct Place {
  std::uint32_t item = 0;
  std::optional<std::uint32_t> choice;
};

Place PlaceOf(const menu::Open& open) {
  if (open.path.empty()) {
    return {.item = open.highlighted, .choice = std::nullopt};
  }
  return {.item = open.path.front(), .choice = open.highlighted};
}

bool Stacked(const UiConfig& config, const MenuNode& section) {
  return config.flat_menu == FlatMenu::kDrawer && section.id == kQualitySection;
}

menu::Open MovedAcross(const menu::Open& open, const MenuNode& root,
                       const UiConfig& config, bool forwards) {
  const Place place = PlaceOf(open);
  const MenuNode& node = root.children[place.item];
  if (place.choice.has_value()) {
    if (Stacked(config, node)) {
      return open;
    }
    const bool inside = forwards ? *place.choice + 1 < node.children.size()
                                 : *place.choice > 0;
    if (inside) {
      menu::Open moved = open;
      moved.highlighted = forwards ? *place.choice + 1 : *place.choice - 1;
      return moved;
    }
  }
  const bool beyond =
      forwards ? place.item + 1 >= root.children.size() : place.item == 0;
  if (beyond) {
    return open;
  }
  return LandedAt(open, root, forwards ? place.item + 1 : place.item - 1,
                  forwards ? Entry::kFirst : Entry::kLast);
}

menu::Open MovedAlong(const menu::Open& open, const MenuNode& root,
                      const UiConfig& config, bool down) {
  const Place place = PlaceOf(open);
  const MenuNode& node = root.children[place.item];
  if (place.choice.has_value() && Stacked(config, node)) {
    const bool inside = down ? *place.choice + 1 < node.children.size()
                             : *place.choice > 0;
    if (inside) {
      menu::Open moved = open;
      moved.highlighted = down ? *place.choice + 1 : *place.choice - 1;
      return moved;
    }
  }
  const auto count = static_cast<std::uint32_t>(root.children.size());
  const std::uint32_t next = (place.item + (down ? 1 : count - 1)) % count;
  Entry entry = Entry::kSelected;
  if (Stacked(config, root.children[next])) {
    entry = down ? Entry::kFirst : Entry::kLast;
  }
  return LandedAt(open, root, next, entry);
}

}

bool OpensPage(const MenuNode& node) {
  return node.kind == MenuItemKind::kSubmenu &&
         (node.id == kAudioSection || node.id == kCaptionsSection) &&
         node.children.size() > kInlineChoices;
}

bool ShownInline(const MenuNode& node) {
  return node.kind == MenuItemKind::kSubmenu && !node.children.empty() &&
         !OpensPage(node);
}

bool ShowsFlat(const UiConfig& config, const menu::Open& open) {
  return config.flat_menu != FlatMenu::kNone && !open.plugin_root;
}

bool OnFlatFirstPage(const menu::Open& open, const MenuNode& root) {
  if (open.path.empty()) {
    return true;
  }
  return open.path.size() == 1 && open.path.front() < root.children.size() &&
         ShownInline(root.children[open.path.front()]);
}

menu::Open FlatLanded(const menu::Open& open, const MenuNode& root,
                      std::uint32_t item) {
  if (item >= root.children.size()) {
    return open;
  }
  return LandedAt(open, root, item, Entry::kSelected);
}

menu::Open FlatSettled(const menu::Open& open, const MenuNode& before,
                       const MenuNode& root) {
  if (open.path.empty()) {
    return FlatLanded(open, root, open.highlighted);
  }
  if (open.path.size() != 1 || open.path.front() >= root.children.size()) {
    return open;
  }
  const MenuNode& section = root.children[open.path.front()];
  const auto past =
      std::ranges::find(before.children, section.id, &MenuNode::id);
  if (!OpensPage(section) || past == before.children.end() ||
      OpensPage(*past)) {
    return open;
  }
  menu::Open settled = open;
  settled.highlighted = open.path.front();
  settled.path.clear();
  return settled;
}

menu::Open FlatMoved(const menu::Open& open, const MenuNode& root,
                     const UiConfig& config, Direction direction) {
  if (PlaceOf(open).item >= root.children.size()) {
    return open;
  }
  if (direction == Direction::kUp || direction == Direction::kDown) {
    return MovedAlong(open, root, config, direction == Direction::kDown);
  }
  const bool forwards =
      direction == (config.rtl ? Direction::kLeft : Direction::kRight);
  return MovedAcross(open, root, config, forwards);
}

std::optional<menu::Open> FlatPicked(const menu::Open& open,
                                     const MenuNode& root,
                                     const MenuPick& pick) {
  menu::Open picked = open;
  const MenuNode* const presented = pick.presented_item.get();
  std::optional<std::uint32_t> section = pick.section;
  if (!section.has_value() && presented != nullptr &&
      (pick.index >= root.children.size() ||
       &root.children[pick.index] != presented)) {
    for (std::size_t item = 0; item < root.children.size(); ++item) {
      const std::vector<MenuNode>& choices = root.children[item].children;
      if (pick.index < choices.size() && &choices[pick.index] == presented) {
        section = static_cast<std::uint32_t>(item);
      }
    }
    if (!section.has_value()) {
      return std::nullopt;
    }
  }
  if (section.has_value()) {
    if (*section >= root.children.size() ||
        !ShownInline(root.children[*section]) ||
        pick.index >= root.children[*section].children.size() ||
        (presented != nullptr &&
         &root.children[*section].children[pick.index] != presented)) {
      return std::nullopt;
    }
    picked.path = {*section};
  } else {
    if (pick.index >= root.children.size()) {
      return std::nullopt;
    }
    picked.path.clear();
  }
  picked.highlighted = pick.index;
  return picked;
}

}
