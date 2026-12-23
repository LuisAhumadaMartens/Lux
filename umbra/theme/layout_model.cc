#include <algorithm>
#include <string_view>

#include "umbra/theme/layout.h"

namespace umbra::theme {

bool ThemeLayout::Serves(std::string_view layout_class) const {
  return std::ranges::find(classes, layout_class) != classes.end();
}

const LayoutSlot* ThemeLayout::FindSlot(std::string_view slot) const {
  const auto found = std::ranges::find_if(
      slots, [slot](const LayoutSlot& item) { return item.name == slot; });
  return found == slots.end() ? nullptr : &*found;
}

const ThemeLayout* LayoutSet::Find(std::string_view name) const {
  const auto found = std::ranges::find_if(
      layouts, [name](const ThemeLayout& item) { return item.name == name; });
  return found == layouts.end() ? nullptr : &*found;
}

}
