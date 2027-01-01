#ifndef LUX_DESKTOP_UI_MENU_GROUPS_H_
#define LUX_DESKTOP_UI_MENU_GROUPS_H_

#include <cstddef>
#include <memory>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {

struct MenuGroupMetrics {
  const LayoutInput* input = nullptr;
  FontMetrics font;
  float scale = 1;
  bool touch = false;
  bool mirrored = false;
  float left = 0;
  float width = 0;
};

enum class MenuBlockKind { kRow, kBars, kNow, kSegment };

struct MenuBlock {
  MenuBlockKind kind = MenuBlockKind::kRow;
  std::size_t first = 0;
  std::size_t last = 0;
  float height = 0;
  bool divided = false;
};

[[nodiscard]] bool HasGroups(const umbra::ui::MenuNode& page);

[[nodiscard]] std::vector<MenuBlock> MenuBlocks(const MenuGroupMetrics& metrics,
                                                const umbra::ui::MenuNode& page,
                                                float row);

[[nodiscard]] std::vector<MenuRowLayout> PlaceMenuBlock(
    const MenuGroupMetrics& metrics, const umbra::ui::MenuNode& page,
    const std::shared_ptr<const umbra::ui::MenuNode>& root,
    const MenuBlock& block, float top);

}

#endif
