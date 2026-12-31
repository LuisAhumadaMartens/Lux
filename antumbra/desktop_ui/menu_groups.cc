#include "lux/desktop_ui/menu_groups.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/menu_values.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::MenuNode;

constexpr std::string_view kBarsGroup = "menu.quality";
constexpr std::string_view kRangeGroup = "menu.picture";

struct Text {
  const MenuGroupMetrics* metrics;

  [[nodiscard]] TextBlock Block(std::string text, float size,
                                float budget) const {
    TextBlock block;
    const TextDirection direction = metrics->input->catalogue->Direction();
    block.font_size = size * metrics->scale;
    block.shaped = metrics->input->shaper->Shape(text, direction);
    block.text = std::move(text);
    if (block.shaped.advance * block.font_size > budget) {
      block.shaped =
          ElideToWidth(*metrics->input->shaper, direction, block.text,
                       block.font_size, std::max(0.0F, budget));
    }
    return block;
  }

  [[nodiscard]] static float WidthOf(const TextBlock& block) {
    return block.shaped.advance * block.font_size;
  }

  void Align(TextBlock& block, float top, float height, float x) const {
    const float line =
        (metrics->font.ascent + metrics->font.descent) * block.font_size;
    block.origin = Point{x, top + ((height - line) / 2) +
                                (metrics->font.ascent * block.font_size)};
  }

  void Centre(TextBlock& block, const Rect& box) const {
    Align(block, box.y, box.height, box.Centre().x - (WidthOf(block) / 2));
  }
};

MenuRowLayout RowOf(const MenuGroupMetrics& metrics, const MenuNode& page,
                    const std::shared_ptr<const MenuNode>& root,
                    std::size_t index) {
  const MenuNode& item = page.children[index];
  MenuRowLayout row;
  row.item = static_cast<std::int32_t>(index);
  row.target = std::shared_ptr<const MenuNode>(root, &item);
  row.selected = item.selected;
  row.highlighted = index == metrics.input->view_model->menu.highlighted;
  return row;
}

std::string LabelOf(const MenuGroupMetrics& metrics, const MenuNode& node) {
  return metrics.input->catalogue->Resolve(node.label_key, node.label_args);
}

float Line(float size) { return size * kPanelLine; }

float BarsHeight(const MenuGroupMetrics& metrics) {
  return (metrics.touch ? kGroupTouchBarsHeight : kGroupBarsHeight) *
         metrics.scale;
}

float PillHeight(const MenuGroupMetrics& metrics) {
  const float text = Line(kPillText) + (2 * kPillPaddingY);
  return (metrics.touch ? std::max(text, kPillTouchHeight) : text) *
         metrics.scale;
}

float ChoiceHeight(const MenuGroupMetrics& metrics) {
  const float padding =
      metrics.touch ? kSegmentTouchPaddingY : kSegmentPaddingY;
  return (Line(kSegmentText) + (2 * padding)) * metrics.scale;
}

float SegmentStart(const MenuNode& item, bool divided) {
  return item.group == kRangeGroup && !divided ? kSegmentPicture : kSegmentTop;
}

float SegmentHeight(const MenuGroupMetrics& metrics, const MenuNode& item,
                    bool divided) {
  const float end =
      item.group == kRangeGroup && !divided ? kSegmentPicture : kSegmentEnd;
  return ((SegmentStart(item, divided) + Line(kSegmentLabel) +
           kSegmentLabelGap + (2 * kSegmentInset) + end) *
          metrics.scale) +
         ChoiceHeight(metrics) + (divided ? kPanelBreak * metrics.scale : 0);
}

std::vector<MenuRowLayout> PlaceBars(
    const MenuGroupMetrics& metrics, const MenuNode& page,
    const std::shared_ptr<const MenuNode>& root, const MenuBlock& block,
    float top) {
  const Text text{&metrics};
  const float scale = metrics.scale;
  const auto count = static_cast<float>(block.last - block.first);
  const float inset = kPanelRowPadding * scale;
  const float gap = kGroupBarGap * scale;
  const float width = std::max(
      0.0F, (metrics.width - (2 * inset) - (gap * (count - 1))) / count);
  const float label = Line(kGroupBarText) * scale;
  const std::size_t automatic = block.last;
  std::int32_t playing = 0;
  if (automatic < page.children.size() && page.children[automatic].selected) {
    if (const auto& video = page.children[automatic].video) {
      playing = video->height;
    }
  }
  std::vector<MenuRowLayout> rows;
  for (std::size_t index = block.first; index < block.last; ++index) {
    const MenuNode& item = page.children[index];
    const auto place = static_cast<float>(index - block.first);
    const float offset = inset + (place * (width + gap));
    const float x = metrics.mirrored
                        ? metrics.left + metrics.width - offset - width
                        : metrics.left + offset;
    MenuRowLayout row = RowOf(metrics, page, root, index);
    row.shape = MenuRowShape::kBar;
    row.hit = Rect{x, top, width, block.height};
    const float tall = ((place + 1) * kGroupBarStep + kGroupBarBase) * scale;
    row.bar = Rect{x, top + block.height - label - gap - tall, width, tall};
    row.playing =
        playing > 0 && item.video.has_value() && item.video->height == playing;
    row.name = LabelOf(metrics, item);
    row.label = text.Block(BarText(item.video, row.name), kGroupBarText, width);
    text.Align(row.label, top + block.height - label, label,
               x + ((width - Text::WidthOf(row.label)) / 2));
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<MenuRowLayout> PlaceNow(const MenuGroupMetrics& metrics,
                                    const MenuNode& page,
                                    const std::shared_ptr<const MenuNode>& root,
                                    const MenuBlock& block, float top) {
  const Text text{&metrics};
  const float scale = metrics.scale;
  const MenuNode& item = page.children[block.first];
  const float inset = kPanelRowPadding * scale;
  const float padding =
      (metrics.touch ? kPillTouchPaddingX : kPillPaddingX) * scale;
  MenuRowLayout row = RowOf(metrics, page, root, block.first);
  row.shape = MenuRowShape::kPill;
  row.label = text.Block(LabelOf(metrics, item), kPillText,
                         metrics.width - (2 * inset) - (2 * padding));
  const float width = Text::WidthOf(row.label) + (2 * padding);
  const float x = metrics.mirrored
                      ? metrics.left + metrics.width - inset - width
                      : metrics.left + inset;
  row.hit = Rect{x, top + (kNowTop * scale), width, PillHeight(metrics)};
  text.Centre(row.label, row.hit);
  const float gap = kNowGap * scale;
  TextBlock now =
      text.Block(metrics.input->catalogue->Resolve(
                     "menu.quality.playing_now",
                     {umbra::ui::TextArg{.name = "value",
                                         .value = PlayingText(item.video)}}),
                 kNowText, metrics.width - (2 * inset) - width - gap);
  const float start =
      metrics.mirrored ? x - gap - Text::WidthOf(now) : x + width + gap;
  text.Align(now, row.hit.y, row.hit.height, start);
  row.value = std::move(now);
  return {std::move(row)};
}

std::vector<MenuRowLayout> PlaceSegment(
    const MenuGroupMetrics& metrics, const MenuNode& page,
    const std::shared_ptr<const MenuNode>& root, const MenuBlock& block,
    float top) {
  const Text text{&metrics};
  const float scale = metrics.scale;
  const MenuNode& head = page.children[block.first];
  const float inset = kPanelRowPadding * scale;
  const float well_width = std::max(0.0F, metrics.width - (2 * inset));
  float y = top + (block.divided ? kPanelBreak * scale : 0);
  y += SegmentStart(head, block.divided) * scale;
  TextBlock caption =
      text.Block(metrics.input->catalogue->Resolve(head.group, {}),
                 kSegmentLabel, well_width);
  text.Align(caption, y, Line(kSegmentLabel) * scale,
             metrics.mirrored
                 ? metrics.left + metrics.width - inset - Text::WidthOf(caption)
                 : metrics.left + inset);
  y += (Line(kSegmentLabel) + kSegmentLabelGap) * scale;
  const Rect well{metrics.left + inset, y, well_width,
                  ChoiceHeight(metrics) + (2 * kSegmentInset * scale)};
  const auto count = static_cast<float>(block.last - block.first);
  const float edge = kSegmentInset * scale;
  const float width =
      std::max(0.0F, (well.width - (edge * (count + 1))) / count);
  std::vector<MenuRowLayout> rows;
  for (std::size_t index = block.first; index < block.last; ++index) {
    const auto place = static_cast<float>(index - block.first);
    const float offset = edge + (place * (width + edge));
    const float x =
        metrics.mirrored ? well.Right() - offset - width : well.x + offset;
    MenuRowLayout row = RowOf(metrics, page, root, index);
    row.shape = MenuRowShape::kSegment;
    row.hit = Rect{x, well.y + edge, width, ChoiceHeight(metrics)};
    row.label =
        text.Block(LabelOf(metrics, page.children[index]), kSegmentText, width);
    text.Centre(row.label, row.hit);
    row.name = absl::StrCat(caption.text, ", ", row.label.text);
    if (index == block.first) {
      row.well = well;
      row.caption = caption;
      if (block.divided) {
        row.divider = Rect{metrics.left + inset,
                           top + ((kPanelBreak - kPanelBreakLine) * scale),
                           well_width, 1};
      }
    }
    rows.push_back(std::move(row));
  }
  return rows;
}

}

bool HasGroups(const MenuNode& page) {
  return std::ranges::any_of(
      page.children, [](const MenuNode& item) { return !item.group.empty(); });
}

std::vector<MenuBlock> MenuBlocks(const MenuGroupMetrics& metrics,
                                  const MenuNode& page, float row) {
  const std::vector<MenuNode>& items = page.children;
  const bool barred = std::ranges::any_of(
      items, [](const MenuNode& item) { return item.group == kBarsGroup; });
  std::vector<MenuBlock> blocks;
  for (std::size_t first = 0; first < items.size();) {
    const std::string& group = items[first].group;
    std::size_t last = first + 1;
    while (!group.empty() && last < items.size() &&
           items[last].group == group) {
      ++last;
    }
    MenuBlock block{.kind = MenuBlockKind::kRow,
                    .first = first,
                    .last = last,
                    .height = row,
                    .divided = false};
    if (group == kBarsGroup) {
      block.kind = MenuBlockKind::kBars;
      block.height = BarsHeight(metrics);
    } else if (!group.empty()) {
      block.kind = MenuBlockKind::kSegment;
      block.divided = !barred && first > 0;
      block.height = SegmentHeight(metrics, items[first], block.divided);
    } else if (barred && first > 0 && items[first - 1].group == kBarsGroup) {
      block.kind = MenuBlockKind::kNow;
      block.height =
          ((kNowTop + kNowEnd) * metrics.scale) + PillHeight(metrics);
    }
    blocks.push_back(block);
    first = last;
  }
  return blocks;
}

std::vector<MenuRowLayout> PlaceMenuBlock(
    const MenuGroupMetrics& metrics, const MenuNode& page,
    const std::shared_ptr<const MenuNode>& root, const MenuBlock& block,
    float top) {
  switch (block.kind) {
    case MenuBlockKind::kBars:
      return PlaceBars(metrics, page, root, block, top);
    case MenuBlockKind::kNow:
      return PlaceNow(metrics, page, root, block, top);
    case MenuBlockKind::kSegment:
      return PlaceSegment(metrics, page, root, block, top);
    case MenuBlockKind::kRow:
      break;
  }
  return {};
}

}
