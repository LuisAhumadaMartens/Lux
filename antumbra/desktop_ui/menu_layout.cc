#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;

constexpr float kMinimumPanelTargets = 3;
constexpr float kMinimumValueShare = 0.4F;
constexpr float kFitTolerance = 0.5F;

struct Metrics {
  const LayoutInput* input = nullptr;
  const Style* style = nullptr;
  FontMetrics font;
  bool mirrored = false;
};

struct Level {
  const MenuNode* node = nullptr;
  const MenuNode* parent = nullptr;
};

std::optional<Level> LevelOf(const umbra::ui::MenuSection& menu) {
  if (!menu.open || menu.root == nullptr) {
    return std::nullopt;
  }
  Level level{.node = menu.root.get(), .parent = nullptr};
  for (const std::uint32_t index : menu.path) {
    if (index >= level.node->children.size()) {
      return std::nullopt;
    }
    level.parent = level.node;
    level.node = &level.node->children[index];
  }
  if (level.node->children.empty()) {
    return std::nullopt;
  }
  return level;
}

TextBlock BlockOf(const Metrics& metrics, std::string text, float font_size,
                  TextDirection direction) {
  TextBlock block;
  block.shaped = metrics.input->shaper->Shape(text, direction);
  block.text = std::move(text);
  block.font_size = font_size;
  return block;
}

TextBlock BlockOf(const Metrics& metrics, std::string text, float font_size) {
  return BlockOf(metrics, std::move(text), font_size,
                 metrics.input->catalogue->Direction());
}

TextBlock Chevron(const Metrics& metrics, bool forward) {
  return BlockOf(metrics, forward ? "\u203A" : "\u2039",
                 metrics.style->font_body,
                 metrics.mirrored ? TextDirection::kRightToLeft
                                  : TextDirection::kLeftToRight);
}

float WidthOf(const TextBlock& block) {
  return block.shaped.advance * block.font_size;
}

bool IsContinuationByte(char byte) {
  return (static_cast<unsigned char>(byte) & 0xC0U) == 0x80U;
}

void FitBlock(const Metrics& metrics, TextBlock& block, float budget) {
  if (WidthOf(block) <= budget + kFitTolerance) {
    return;
  }
  std::vector<std::size_t> ends;
  for (std::size_t end = 0; end < block.text.size(); ++end) {
    if (!IsContinuationByte(block.text[end])) {
      ends.push_back(end);
    }
  }
  std::size_t low = 0;
  std::size_t high = ends.size();
  while (low < high) {
    const std::size_t middle = low + ((high - low) / 2);
    block.shaped = metrics.input->shaper->Shape(
        block.text.substr(0, ends[middle]) + "\u2026",
        metrics.input->catalogue->Direction());
    if (WidthOf(block) <= budget) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  block.shaped = metrics.input->shaper->Shape(
      (low == 0 ? std::string() : block.text.substr(0, ends[low - 1])) +
          "\u2026",
      metrics.input->catalogue->Direction());
}

float BaselineOf(const Metrics& metrics, float top, float height) {
  const float size = metrics.style->font_body;
  const float line = (metrics.font.ascent + metrics.font.descent) * size;
  return top + ((height - line) / 2) + (metrics.font.ascent * size);
}

std::string LabelOf(const Metrics& metrics, const MenuNode& node) {
  return metrics.input->catalogue->Resolve(node.label_key, node.label_args);
}

std::string ValueOf(const Metrics& metrics, const MenuNode& node) {
  for (const MenuNode& child : node.children) {
    if (child.selected && child.kind == MenuItemKind::kChoice) {
      return LabelOf(metrics, child);
    }
  }
  return {};
}

struct Draft {
  MenuRowLayout row;
  float needed = 0;
};

Draft DraftItem(const Metrics& metrics, const MenuNode& node,
                std::int32_t index) {
  const Style& style = *metrics.style;
  Draft draft;
  draft.row.item = index;
  draft.row.selected = node.selected;
  draft.row.label = BlockOf(metrics, LabelOf(metrics, node), style.font_body);
  float needed = style.medium + style.large + style.small +
                 WidthOf(draft.row.label) + style.medium;
  if (node.kind == MenuItemKind::kSubmenu) {
    draft.row.marker = Chevron(metrics, true);
    needed += style.small + WidthOf(*draft.row.marker);
    const std::string value = ValueOf(metrics, node);
    if (!value.empty()) {
      draft.row.value = BlockOf(metrics, value, style.font_body);
      needed += style.medium + WidthOf(*draft.row.value);
    }
  }
  draft.needed = needed;
  return draft;
}

Draft DraftHeader(const Metrics& metrics, const MenuNode& parent) {
  const Style& style = *metrics.style;
  Draft draft;
  draft.row.header = true;
  draft.row.label = BlockOf(metrics, LabelOf(metrics, parent), style.font_body);
  draft.row.marker = Chevron(metrics, false);
  draft.needed = style.medium + style.large + style.small +
                 WidthOf(draft.row.label) + style.medium;
  return draft;
}

float StartX(const Metrics& metrics, const Rect& row, float offset,
             float width) {
  return metrics.mirrored ? row.Right() - offset - width : row.x + offset;
}

float EndX(const Metrics& metrics, const Rect& row, float offset, float width) {
  return metrics.mirrored ? row.x + offset : row.Right() - offset - width;
}

void PlaceRow(const Metrics& metrics, MenuRowLayout& row) {
  const Style& style = *metrics.style;
  const float baseline = BaselineOf(metrics, row.hit.y, row.hit.height);
  const float label_offset = style.medium + style.large + style.small;
  float trailing = style.medium;
  if (row.marker.has_value() && !row.header) {
    trailing += WidthOf(*row.marker) + style.small;
  }
  const float room = std::max(0.0F, row.hit.width - label_offset - trailing);
  if (row.value.has_value()) {
    const float shared = std::max(0.0F, room - style.medium);
    FitBlock(metrics, *row.value,
             std::max(shared - WidthOf(row.label),
                      shared * kMinimumValueShare));
    FitBlock(metrics, row.label, shared - WidthOf(*row.value));
  } else {
    FitBlock(metrics, row.label, room);
  }
  const float label_width = WidthOf(row.label);
  row.label.origin =
      Point{StartX(metrics, row.hit, label_offset, label_width), baseline};
  if (row.header) {
    const float width = row.marker.has_value() ? WidthOf(*row.marker) : 0;
    if (row.marker.has_value()) {
      row.marker->origin =
          Point{StartX(metrics, row.hit,
                       style.medium + ((style.large - width) / 2), width),
                baseline};
    }
    return;
  }
  if (row.selected) {
    row.check =
        Rect{StartX(metrics, row.hit, style.medium, style.large),
             row.hit.Centre().y - (style.large / 2), style.large, style.large};
  }
  if (row.marker.has_value()) {
    const float width = WidthOf(*row.marker);
    row.marker->origin = Point{
        EndX(metrics, row.hit, style.medium, width), baseline};
  }
  if (row.value.has_value()) {
    const float width = WidthOf(*row.value);
    row.value->origin =
        Point{EndX(metrics, row.hit, trailing, width), baseline};
  }
}

std::pair<std::size_t, std::size_t> VisibleItems(std::size_t count,
                                                 std::size_t capacity,
                                                 std::size_t highlighted) {
  if (count <= capacity) {
    return {0, count};
  }
  const std::size_t half = capacity / 2;
  const std::size_t first =
      std::min(highlighted > half ? highlighted - half : 0, count - capacity);
  return {first, first + capacity};
}

MenuCloseLayout CloseButton(const Metrics& metrics, const Rect& panel,
                            float header_height, bool full_player) {
  const auto end = static_cast<float>(full_player ? kSmallMenuCloseEnd
                                                  : kCompactMenuCloseEnd);
  const float target =
      std::max(metrics.style->target, static_cast<float>(kSmallMenuCloseSize));
  const float visual_x = EndX(metrics, panel, end, kSmallMenuCloseSize);
  const auto top = static_cast<float>(full_player ? kSmallMenuCloseTop
                                                  : kCompactMenuCloseTop);
  const float visual_y = panel.y + top;
  const Rect visual{visual_x, visual_y, kSmallMenuCloseSize,
                    kSmallMenuCloseSize};
  const float x = std::clamp(visual.Centre().x - (target / 2), panel.x,
                             std::max(panel.x, panel.Right() - target));
  const float y =
      std::clamp(visual.Centre().y - (target / 2), panel.y,
                 std::max(panel.y, panel.y + header_height - target));
  TextBlock glyph = BlockOf(metrics, "\u00D7", kSmallMenuCloseIconSize);
  const float line =
      (metrics.font.ascent + metrics.font.descent) * glyph.font_size;
  glyph.origin = Point{
      visual.Centre().x - (WidthOf(glyph) / 2),
      visual.Centre().y - (line / 2) + (metrics.font.ascent * glyph.font_size)};
  return MenuCloseLayout{.hit = Rect{x, y, target, target},
                         .glyph = std::move(glyph)};
}

struct PanelPlan {
  float x;
  float width;
  float margin;
  float bottom;
  float header_height;
  bool compact;
  bool full_player;
};

PanelPlan PlanPanel(const Metrics& metrics, const Layout& layout, float needed,
                    bool submenu) {
  const Style& style = *metrics.style;
  const auto [viewport_width, viewport_height] = metrics.input->viewport;
  const bool full_player = viewport_width < kSmallPlayerWidth;
  const bool compact = viewport_width < kCompactPlayerWidth;
  float margin = style.medium;
  float width = std::min(needed, viewport_width - (2 * margin));
  if (full_player) {
    margin = 0.0F;
    width = viewport_width;
  } else if (compact) {
    margin = static_cast<float>(kCompactMenuInset);
    width = static_cast<float>(kCompactMenuWidth);
  }
  const float bottom =
      compact ? viewport_height - margin : layout.band.y - style.small;
  const int close_top = full_player ? kSmallMenuCloseTop : kCompactMenuCloseTop;
  const auto close_height = static_cast<float>(close_top + kSmallMenuCloseSize);
  float header_height = submenu ? style.target : 0.0F;
  if (compact) {
    header_height = std::max(style.target, close_height);
  }
  const ControlLayout* settings = layout.Find(ControlId::kSettings);
  const float inset =
      compact ? static_cast<float>(kCompactMenuEndInset) : margin;
  float x = metrics.mirrored ? inset : viewport_width - inset - width;
  if (!compact && settings != nullptr) {
    x = metrics.mirrored ? settings->hit.x : settings->hit.Right() - width;
  }
  return PanelPlan{
      .x = std::clamp(x, 0.0F, std::max(0.0F, viewport_width - width)),
      .width = width,
      .margin = margin,
      .bottom = bottom,
      .header_height = header_height,
      .compact = compact,
      .full_player = full_player};
}

}

std::optional<std::size_t> MenuLayout::HitRow(Point point) const {
  for (std::size_t index = 0; index < rows.size(); ++index) {
    if (rows[index].hit.Contains(point)) {
      return index;
    }
  }
  return std::nullopt;
}

std::optional<MenuLayout> PlaceMenu(const LayoutInput& input,
                                    const Layout& layout) {
  const umbra::ui::ViewModel& view_model = *input.view_model;
  if (view_model.modes.ad_active) {
    return std::nullopt;
  }
  const std::optional<Level> level = LevelOf(view_model.menu);
  if (!level.has_value()) {
    return std::nullopt;
  }
  const Style& style = *input.style;
  Metrics metrics;
  metrics.input = &input;
  metrics.style = &style;
  metrics.font = input.shaper->Metrics();
  metrics.mirrored = view_model.modes.rtl;

  std::vector<Draft> items;
  items.reserve(level->node->children.size());
  for (std::size_t index = 0; index < level->node->children.size(); ++index) {
    items.push_back(DraftItem(metrics, level->node->children[index],
                              static_cast<std::int32_t>(index)));
  }
  std::optional<Draft> header;
  if (level->parent != nullptr || view_model.menu.plugin) {
    header = DraftHeader(metrics, *level->node);
  }

  float needed = style.target * kMinimumPanelTargets;
  for (const Draft& draft : items) {
    needed = std::max(needed, draft.needed);
  }
  if (header.has_value()) {
    needed = std::max(needed, header->needed);
  }
  const PanelPlan plan = PlanPanel(metrics, layout, needed, header.has_value());
  const float available =
      plan.bottom - plan.margin - (2 * style.small) - plan.header_height;
  const auto item_capacity = static_cast<std::size_t>(
      std::max(1.0F, std::floor(available / style.target)));
  const auto [first, last] =
      VisibleItems(items.size(), item_capacity, view_model.menu.highlighted);

  const float height = (static_cast<float>(last - first) * style.target) +
                       plan.header_height + (2 * style.small);

  MenuLayout menu;
  menu.page =
      std::shared_ptr<const MenuNode>(view_model.menu.root, level->node);
  menu.full_player = plan.full_player;
  menu.more_below = last < items.size();
  menu.panel = plan.full_player
                   ? Rect{0, 0, plan.width, input.viewport.height}
                   : Rect{plan.x, std::max(0.0F, plan.bottom - height),
                          plan.width, height};
  float top = menu.panel.y + style.small;
  const auto place = [&](Draft& draft, float row_width, float row_height) {
    const MenuNode* target =
        draft.row.header
            ? level->node
            : &level->node->children[static_cast<std::size_t>(draft.row.item)];
    draft.row.target =
        std::shared_ptr<const MenuNode>(view_model.menu.root, target);
    draft.row.hit = Rect{
        metrics.mirrored ? plan.width - row_width + menu.panel.x : menu.panel.x,
        top, row_width, row_height};
    PlaceRow(metrics, draft.row);
    top += row_height;
    menu.rows.push_back(std::move(draft.row));
  };
  if (plan.compact) {
    menu.close =
        CloseButton(metrics, menu.panel, plan.header_height, plan.full_player);
  }
  if (header.has_value()) {
    float header_width = plan.width;
    if (menu.close.has_value()) {
      header_width = metrics.mirrored
                         ? menu.panel.Right() - menu.close->hit.Right()
                         : menu.close->hit.x - menu.panel.x;
    }
    place(*header, header_width, plan.header_height);
  } else if (plan.compact) {
    TextBlock title =
        BlockOf(metrics, input.catalogue->Resolve("control.settings", {}),
                style.font_body);
    title.origin =
        Point{StartX(metrics, menu.panel, style.medium, WidthOf(title)),
              BaselineOf(metrics, top, plan.header_height)};
    menu.title = std::move(title);
    top += plan.header_height;
  }
  for (std::size_t index = first; index < last; ++index) {
    items[index].row.highlighted = index == view_model.menu.highlighted;
    place(items[index], plan.width, style.target);
  }
  return menu;
}

}
