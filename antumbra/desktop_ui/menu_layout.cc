#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_groups.h"
#include "lux/desktop_ui/menu_list.h"
#include "lux/desktop_ui/menu_sheet.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/menu_values.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;

constexpr float kMinimumPanelTargets = 3;
constexpr float kFitTolerance = 0.5F;

constexpr std::string_view kPanelStyle = "panel";
constexpr std::string_view kListStyle = "list";
constexpr std::string_view kSheetStyle = "sheet";
constexpr std::string_view kDrawerStyle = "drawer";
constexpr std::string_view kMuteItem = "control:mute";
constexpr std::string_view kStatisticsItem = "control:statistics";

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

void FitBlock(const Metrics& metrics, TextBlock& block, float budget) {
  if (WidthOf(block) <= budget + kFitTolerance) {
    return;
  }
  block.shaped = ElideToWidth(*metrics.input->shaper,
                              metrics.input->catalogue->Direction(), block.text,
                              block.font_size, budget);
}

std::vector<std::string> SummaryLines(const Metrics& metrics,
                                      const MenuNode& node, float width,
                                      float line_height, float gap,
                                      float available) {
  if (node.body.empty()) {
    return {};
  }
  const float result_height =
      node.percentage.has_value() ? line_height + gap : 0;
  const auto capacity = static_cast<std::size_t>(std::max(
      0.0F, std::floor((available - result_height - gap) / line_height)));
  if (capacity == 0) {
    return {};
  }
  auto lines =
      WrapText(*metrics.input->shaper, metrics.input->catalogue->Direction(),
               node.body, metrics.style->font_body, width);
  if (lines.size() > capacity) {
    lines.resize(capacity);
    lines.back() += "…";
  }
  return lines;
}

float PluginSummaryHeight(std::size_t lines, bool result, float line_height,
                          float gap) {
  const auto count = lines + static_cast<std::size_t>(result);
  return (static_cast<float>(count) * line_height) + (count != 0 ? gap : 0) +
         (lines != 0 && result ? gap : 0);
}

float PlacePluginSummary(const Metrics& metrics, MenuLayout& menu,
                         const MenuNode& node,
                         const std::vector<std::string>& lines, float left,
                         float top, float width, float line_height, float gap) {
  const float font_size = metrics.style->font_body;
  const float text_line =
      (metrics.font.ascent + metrics.font.descent) * font_size;
  const auto add = [&](TextBlock block, float y, bool emphasis) {
    block.origin =
        Point{metrics.mirrored ? left + width - WidthOf(block) : left,
              y + ((line_height - text_line) / 2) +
                  (metrics.font.ascent * font_size)};
    menu.texts.push_back(
        {.text = std::move(block), .alpha = 1, .emphasis = emphasis});
  };
  for (const auto& line : lines) {
    TextBlock block = BlockOf(metrics, line, font_size);
    FitBlock(metrics, block, width);
    add(std::move(block), top, false);
    top += line_height;
  }
  if (node.percentage.has_value()) {
    if (!lines.empty()) {
      top += gap;
    }
    TextBlock result = BlockOf(
        metrics, MenuPercent(*metrics.input->catalogue, *node.percentage),
        font_size);
    FitBlock(metrics, result, width);
    add(std::move(result), top, true);
    top += line_height;
  }
  if (!lines.empty() || node.percentage.has_value()) {
    top += gap;
  }
  return top;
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
  if (node.answer != umbra::ui::MenuAnswerState::kNone) {
    return metrics.input->catalogue->Resolve(
        node.answer == umbra::ui::MenuAnswerState::kCorrect
            ? "menu.plugin.correct"
            : "menu.plugin.wrong",
        {});
  }
  for (const MenuNode& child : node.children) {
    if (child.selected && child.kind == MenuItemKind::kChoice) {
      return LabelOf(metrics, child);
    }
  }
  return {};
}

bool IsCommand(const Metrics& metrics, const MenuNode& node) {
  return !metrics.input->view_model->menu.plugin &&
         (node.id == kStatisticsItem ||
          (!metrics.style->settings_menu.empty() && node.id == kMuteItem));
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
  draft.row.action = node.action;
  draft.row.disabled = node.disabled;
  draft.row.command = IsCommand(metrics, node);
  draft.row.label = BlockOf(metrics, LabelOf(metrics, node), style.font_body);
  float needed = style.medium + style.large + style.small +
                 WidthOf(draft.row.label) + style.medium;
  if (node.kind == MenuItemKind::kSubmenu) {
    draft.row.marker = Chevron(metrics, true);
    needed += style.small + WidthOf(*draft.row.marker);
  }
  const std::string value = ValueOf(metrics, node);
  if (!value.empty()) {
    draft.row.value = BlockOf(metrics, value, style.font_body);
    needed += style.medium + WidthOf(*draft.row.value);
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
             std::max(shared - WidthOf(row.label), shared / 2));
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
    row.marker->origin =
        Point{EndX(metrics, row.hit, style.medium, width), baseline};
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
                         .glyph = std::move(glyph),
                         .icon = std::nullopt};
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

class SettingsPanel {
 public:
  SettingsPanel(const Metrics& metrics, const Level& level)
      : metrics_(&metrics),
        level_(&level),
        view_model_(metrics.input->view_model),
        plugin_(view_model_->menu.plugin),
        back_(plugin_ || level.parent != nullptr),
        television_(view_model_->modes.layout == umbra::ui::Layout::kTv),
        scale_(television_ ? kPanelTelevisionScale : 1.0F) {}

  std::optional<MenuLayout> Place() {
    const auto [width, height] = metrics_->input->viewport;
    portrait_ = height > width;
    full_player_ = !portrait_ && width < kSmallPlayerWidth;
    compact_ = !portrait_ && width < kCompactPlayerWidth;
    touch_ = metrics_->input->volume_touch ||
             view_model_->modes.layout == umbra::ui::Layout::kMobile;
    const float header =
        (back_ || compact_)
            ? (touch_ ? kPanelTouchHeader : kPanelHeader) * scale_
            : 0.0F;
    const float row = (touch_ ? kPanelTouchRow : kPanelRow) * scale_;
    const std::vector<MenuNode>& items = level_->node->children;
    if (!plugin_ && HasGroups(*level_->node)) {
      return PlaceGroups(header, row);
    }
    const bool divided = HasDivider(items);
    const Frame frame = PlaceFrame();
    const float summary_width =
        std::max(0.0F, frame.width - (2 * kPanelPadding * scale_));
    const float padding = kPanelPadding * scale_;
    const float gap = kPanelRowPadding * scale_;
    const float frame_chrome =
        (2 * padding) + header + (divided ? kPanelBreak * scale_ : 0.0F);
    const auto summary_lines =
        SummaryLines(*metrics_, *level_->node, summary_width, row, gap,
                     frame.available - frame_chrome - row);
    const float summary_height = PluginSummaryHeight(
        summary_lines.size(), level_->node->percentage.has_value(), row, gap);
    const float chrome = frame_chrome + summary_height;
    const auto capacity = static_cast<std::size_t>(
        std::max(1.0F, std::floor((frame.available - chrome) / row)));
    const auto [first, last] =
        VisibleItems(items.size(), capacity, view_model_->menu.highlighted);

    menu_.page = Shared(*level_->node);
    menu_.full_player = full_player_;
    menu_.look = LookOf(frame);
    const float used = (static_cast<float>(last - first) * row) + header +
                       summary_height + (2 * kPanelPadding * scale_) +
                       DividerSpace(items, first, last);
    const bool scrolls = last - first < items.size();
    const float wanted = scrolls ? std::max(used, frame.available) : used;
    menu_.panel = PanelRect(frame, wanted);
    const bool rows_below = last < items.size();
    const float remaining = (static_cast<float>(items.size() - first) * row) +
                            header + summary_height +
                            (2 * kPanelPadding * scale_) +
                            DividerSpace(items, first, items.size());
    menu_.more_below =
        rows_below && remaining - menu_.panel.height > kPanelFadeOverflow;
    PlaceHeading(header);
    top_ = PlacePluginSummary(*metrics_, menu_, *level_->node, summary_lines,
                              menu_.panel.x + padding, top_, summary_width, row,
                              gap);
    if (menu_.look) {
      menu_.look->list_top = top_;
    }
    const bool cut_top =
        scrolls && !rows_below &&
        PlaceCutTop(items, first, row, menu_.panel.height - used);
    for (std::size_t index = first; index < last; ++index) {
      PlaceItem(items, index, cut_top || index > first, row);
    }
    if (rows_below && top_ + kPanelRowPadding < menu_.panel.Bottom()) {
      PlaceItem(items, last, true, row);
      Rect& cut = menu_.rows.back().hit;
      cut.height = menu_.panel.Bottom() - cut.y;
      if (cut.height <= 0) {
        menu_.rows.pop_back();
      }
    }
    return std::move(menu_);
  }

 private:
  struct Frame {
    float x = 0;
    float width = 0;
    float bottom = 0;
    float available = 0;
    float corner = 0;
  };

  [[nodiscard]] Rect PanelRect(const Frame& frame, float wanted) const {
    if (full_player_) {
      return {0, 0, frame.width, frame.available};
    }
    return {frame.x, std::max(0.0F, frame.bottom - wanted), frame.width,
            wanted};
  }

  [[nodiscard]] MenuPanelLook LookOf(const Frame& frame) const {
    return MenuPanelLook{
        .scale = scale_,
        .corner = frame.corner,
        .opacity = full_player_ ? kPanelSmallOpacity : 0.0F,
        .captions_aside = full_player_ ? 0.0F : kPanelCaptionsAside * scale_,
        .television = television_};
  }

  void PlaceHeading(float header) {
    top_ = menu_.panel.y + (kPanelPadding * scale_);
    if (compact_) {
      PlaceClose();
    }
    if (back_) {
      PlaceHeader(header);
    } else if (compact_) {
      PlaceTitle(header);
    }
    if (menu_.look) {
      menu_.look->list_top = top_;
    }
  }

  MenuLayout PlaceGroups(float header, float row) {
    const Frame frame = PlaceFrame();
    const MenuGroupMetrics groups{.input = metrics_->input,
                                  .font = metrics_->font,
                                  .scale = scale_,
                                  .touch = touch_,
                                  .mirrored = metrics_->mirrored,
                                  .left = 0,
                                  .width = 0};
    const std::vector<MenuBlock> blocks =
        MenuBlocks(groups, *level_->node, row);
    const float chrome = (2 * kPanelPadding * scale_) + header;
    float total = 0;
    float shown = 0;
    for (const MenuBlock& block : blocks) {
      total += block.height;
      const std::size_t at = view_model_->menu.highlighted;
      if (at >= block.first && at < block.last) {
        shown = total;
      }
    }
    const float wanted = std::min(chrome + total, frame.available);
    const float visible = std::max(0.0F, wanted - chrome);
    const float scroll =
        std::clamp(shown - visible, 0.0F, std::max(0.0F, total - visible));

    menu_.page = Shared(*level_->node);
    menu_.full_player = full_player_;
    menu_.more_below = total - scroll - visible > kPanelFadeOverflow;
    menu_.look = LookOf(frame);
    menu_.panel = PanelRect(frame, wanted);
    PlaceHeading(header);
    const float list_top = top_;
    const float list_bottom = menu_.panel.Bottom();
    top_ -= scroll;
    const Rect across = RowRect(0);
    MenuGroupMetrics placed = groups;
    placed.left = across.x;
    placed.width = across.width;
    for (const MenuBlock& block : blocks) {
      const float top = top_;
      if (top + block.height > list_top && top < list_bottom) {
        if (block.kind == MenuBlockKind::kRow) {
          PlaceItem(level_->node->children, block.first, false, block.height);
        } else {
          for (MenuRowLayout& made : PlaceMenuBlock(
                   placed, *level_->node, view_model_->menu.root, block, top)) {
            menu_.rows.push_back(std::move(made));
          }
        }
      }
      top_ = top + block.height;
    }
    for (MenuRowLayout& made : menu_.rows) {
      if (made.header) {
        continue;
      }
      const float from = std::max(made.hit.y, list_top);
      const float to = std::min(made.hit.Bottom(), list_bottom);
      made.hit.y = from;
      made.hit.height = std::max(0.0F, to - from);
    }
    return std::move(menu_);
  }

  [[nodiscard]] std::shared_ptr<const MenuNode> Shared(
      const MenuNode& node) const {
    return {view_model_->menu.root, &node};
  }

  [[nodiscard]] float RestingHeight() const {
    const auto& regions = view_model_->layout.regions;
    const auto bottom = std::ranges::find(regions, "bottom",
                                          &umbra::ui::LayoutRegionView::name);
    const std::size_t rows = bottom == regions.end() ? 0 : bottom->rows.size();
    if (rows > 2) {
      return kPanelThreeRowBottom;
    }
    const auto& seek_bar = view_model_->seek_bar;
    const bool fixed_live =
        seek_bar.live &&
        seek_bar.window_end_us - seek_bar.window_start_us < kRewindWindowUs;
    return rows == 2 && fixed_live ? kPanelFixedLiveBottom : kPanelBottom;
  }

  [[nodiscard]] Frame PlaceFrame() const {
    const auto [width, height] = metrics_->input->viewport;
    const auto touch_inset = TouchMenuInset(*metrics_->input);
    if (full_player_) {
      const float available = height - 2.0F * touch_inset.value_or(0.0F);
      const auto corner = static_cast<float>(width < kNarrowPlayerWidth
                                                 ? kNarrowTouchPanelCorner
                                                 : kSmallTouchPanelCorner);
      return {.x = 0,
              .width = width,
              .bottom = available,
              .available = available,
              .corner = corner};
    }
    if (portrait_) {
      const float inset = kPanelPortraitInset * scale_;
      return {.x = inset,
              .width = width - (2 * inset),
              .bottom = height - inset,
              .available = height * kPanelPortraitHeight,
              .corner = kPanelPortraitCorner * scale_};
    }
    const float end = kPanelEnd * scale_;
    const float rest =
        touch_inset.value_or(compact_ ? static_cast<float>(kCompactMenuInset)
                                      : RestingHeight() * scale_);
    const float top = touch_inset.value_or(
        compact_ ? static_cast<float>(kCompactMenuInset) : kPanelTop * scale_);
    const float panel = std::min(kPanelWidth * scale_, width - (2 * end));
    return {.x = metrics_->mirrored ? end : width - end - panel,
            .width = panel,
            .bottom = height - rest,
            .available = height - rest - top,
            .corner = kPanelCorner * scale_};
  }

  [[nodiscard]] bool Divides(const std::vector<MenuNode>& items,
                             std::size_t index) const {
    return !plugin_ && index > 0 &&
           items[index].kind != MenuItemKind::kSubmenu &&
           items[index - 1].kind == MenuItemKind::kSubmenu;
  }

  [[nodiscard]] bool HasDivider(const std::vector<MenuNode>& items) const {
    for (std::size_t index = 0; index < items.size(); ++index) {
      if (Divides(items, index)) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] float DividerSpace(const std::vector<MenuNode>& items,
                                   std::size_t first, std::size_t last) const {
    for (std::size_t index = first + 1; index < last; ++index) {
      if (Divides(items, index)) {
        return kPanelBreak * scale_;
      }
    }
    return 0;
  }

  [[nodiscard]] Rect RowRect(float height) const {
    const float padding = kPanelPadding * scale_;
    return {menu_.panel.x + padding, top_, menu_.panel.width - (2 * padding),
            height};
  }

  [[nodiscard]] TextBlock Text(std::string text) const {
    return BlockOf(*metrics_, std::move(text), kPanelText * scale_);
  }

  void Align(TextBlock& block, const Rect& row, float x) const {
    const float line =
        (metrics_->font.ascent + metrics_->font.descent) * block.font_size;
    block.origin = Point{x, row.y + ((row.height - line) / 2) +
                                (metrics_->font.ascent * block.font_size)};
  }

  [[nodiscard]] Rect StartBox(const Rect& row, float side) const {
    return {StartX(*metrics_, row, kPanelRowPadding * scale_, side),
            row.Centre().y - (side / 2), side, side};
  }

  void PlaceClose() {
    const float size = kSmallMenuCloseSize;
    const auto end = static_cast<float>(full_player_ ? kSmallMenuCloseEnd
                                                     : kCompactMenuCloseEnd);
    const auto top = static_cast<float>(full_player_ ? kSmallMenuCloseTop
                                                     : kCompactMenuCloseTop);
    const Rect box{EndX(*metrics_, menu_.panel, end, size), menu_.panel.y + top,
                   size, size};
    menu_.close = MenuCloseLayout{
        .hit = box.Inflated(kPanelCloseReach),
        .glyph = {},
        .icon = box.Inflated(-(size - kSmallMenuCloseIconSize) / 2)};
  }

  void PlaceTitle(float header) {
    TextBlock title =
        Text(metrics_->input->catalogue->Resolve("control.settings", {}));
    const Rect row = RowRect(header);
    Align(title, row,
          StartX(*metrics_, row, kPanelRowPadding * scale_, WidthOf(title)));
    menu_.title = std::move(title);
    top_ += header;
  }

  void PlaceHeader(float header) {
    MenuRowLayout row;
    row.header = true;
    row.target = Shared(*level_->node);
    row.hit = RowRect(header);
    if (menu_.close.has_value()) {
      const float close = menu_.close->hit.width;
      row.hit.width -= close;
      row.hit.x += metrics_->mirrored ? close : 0.0F;
    }
    const float side = kPanelHeaderIcon * scale_;
    row.leading = MenuGlyph{
        .box = StartBox(row.hit, side),
        .icon = metrics_->mirrored ? IconId::kChevron : IconId::kBack};
    row.label = Text(LabelOf(*metrics_, *level_->node));
    const float label = ((kPanelRowPadding + kPanelHeaderGap) * scale_) + side;
    FitBlock(
        *metrics_, row.label,
        std::max(0.0F, row.hit.width - label - (kPanelRowPadding * scale_)));
    Align(row.label, row.hit,
          StartX(*metrics_, row.hit, label, WidthOf(row.label)));
    top_ += header;
    menu_.rows.push_back(std::move(row));
  }

  [[nodiscard]] std::optional<IconId> ItemIcon(const MenuNode& item) const {
    if (!plugin_) {
      if (item.id == kStatisticsItem) {
        return IconId::kStats;
      }
      if (item.id == "control:pip") {
        return IconId::kPip;
      }
      if (item.id == kMuteItem) {
        return item.label_key == "control.unmute" ? IconId::kVolumeOff
                                                  : IconId::kVolumeOn;
      }
    }
    return item.selected ? std::optional(IconId::kCheck) : std::nullopt;
  }

  bool PlaceCutTop(const std::vector<MenuNode>& items, std::size_t first,
                   float height, float spare) {
    const float list_top = top_;
    const float gap = Divides(items, first) ? kPanelBreak * scale_ : 0.0F;
    top_ += spare;
    if (first == 0 || spare - gap <= kPanelRowPadding * scale_) {
      return false;
    }
    top_ -= gap + height;
    PlaceItem(items, first - 1, false, height);
    Rect& cut = menu_.rows.back().hit;
    const float bottom = cut.Bottom();
    cut.y = std::max(cut.y, list_top);
    cut.height = bottom - cut.y;
    return true;
  }

  void PlaceItem(const std::vector<MenuNode>& items, std::size_t index,
                 bool follows, float height) {
    const MenuNode& item = items[index];
    if (follows && Divides(items, index)) {
      top_ += kPanelBreak * scale_;
    }
    MenuRowLayout row;
    row.item = static_cast<std::int32_t>(index);
    row.target = Shared(item);
    row.selected = item.selected;
    row.action = item.action;
    row.disabled = item.disabled;
    row.command = IsCommand(*metrics_, item);
    row.highlighted = index == view_model_->menu.highlighted;
    row.hit = RowRect(height);
    const float padding = kPanelRowPadding * scale_;
    if (follows && Divides(items, index)) {
      row.divider =
          Rect{row.hit.x + padding, row.hit.y - (kPanelBreakLine * scale_),
               row.hit.width - (2 * padding), 1};
    }
    const MenuRowText text =
        plugin_
            ? MenuRowText{.label = LabelOf(*metrics_, item),
                          .value = ValueOf(*metrics_, item),
                          .tag = {}}
            : MenuRowTextOf(item, *level_->node, *metrics_->input->catalogue,
                            metrics_->style->detailed);
    row.label = Text(text.label);
    const float side = kPanelIcon * scale_;
    float label = padding;
    if (item.kind == MenuItemKind::kSubmenu) {
      row.trailing = MenuGlyph{
          .box = Rect{EndX(*metrics_, row.hit, padding, side),
                      row.hit.Centre().y - (side / 2), side, side},
          .icon = metrics_->mirrored ? IconId::kBack : IconId::kChevron};
      PlaceValue(row, text, padding + side + (kPanelValueGap * scale_));
    } else {
      if (const std::optional<IconId> icon = ItemIcon(item)) {
        row.leading = MenuGlyph{.box = StartBox(row.hit, side), .icon = *icon};
      }
      label += side + (kPanelGap * scale_);
      PlaceChoice(row, text, label);
    }
    Align(row.label, row.hit,
          StartX(*metrics_, row.hit, label, WidthOf(row.label)));
    top_ += height;
    menu_.rows.push_back(std::move(row));
  }

  [[nodiscard]] MenuTagLayout Tag(const std::string& text) const {
    MenuTagLayout tag;
    tag.text = BlockOf(*metrics_, text, kPanelTagText * scale_);
    for (ShapedGlyph& glyph : tag.text.shaped.glyphs) {
      glyph.x_advance += kPanelTagTracking;
      tag.text.shaped.advance += kPanelTagTracking;
    }
    tag.box.width = WidthOf(tag.text) + (2 * kPanelTagPaddingX * scale_);
    tag.box.height =
        scale_ * ((kPanelTagText * kPanelTagLine) + (2 * kPanelTagPaddingY));
    return tag;
  }

  void PlaceTag(MenuRowLayout& row, MenuTagLayout tag, float x) const {
    tag.box.x = x;
    tag.box.y = row.hit.Centre().y - (tag.box.height / 2);
    Align(tag.text, tag.box, x + (kPanelTagPaddingX * scale_));
    row.tag = std::move(tag);
  }

  void PlaceChoice(MenuRowLayout& row, const MenuRowText& text,
                   float start) const {
    const float padding = kPanelRowPadding * scale_;
    const float gap = kPanelGap * scale_;
    float room = std::max(0.0F, row.hit.width - start - padding);
    if (!text.value.empty()) {
      TextBlock value = Text(text.value);
      FitBlock(*metrics_, value, room / 2);
      Align(value, row.hit, EndX(*metrics_, row.hit, padding, WidthOf(value)));
      room -= WidthOf(value) + gap;
      row.value = std::move(value);
    }
    if (text.tag.empty()) {
      FitBlock(*metrics_, row.label, room);
      return;
    }
    MenuTagLayout tag = Tag(text.tag);
    const float width = tag.box.width;
    FitBlock(*metrics_, row.label, room - gap - width);
    PlaceTag(
        row, std::move(tag),
        StartX(*metrics_, row.hit, start + WidthOf(row.label) + gap, width));
  }

  void PlaceValue(MenuRowLayout& row, const MenuRowText& text,
                  float end) const {
    float room = std::max(
        0.0F, row.hit.width - end - ((kPanelRowPadding + kPanelGap) * scale_));
    if (text.value.empty()) {
      FitBlock(*metrics_, row.label, room);
      return;
    }
    if (!text.tag.empty()) {
      MenuTagLayout tag = Tag(text.tag);
      const float width = tag.box.width;
      PlaceTag(row, std::move(tag), EndX(*metrics_, row.hit, end, width));
      const float taken = width + (kPanelValueGap * scale_);
      end += taken;
      room = std::max(0.0F, room - taken);
    }
    TextBlock value = Text(text.value);
    FitBlock(*metrics_, value, std::max(room - WidthOf(row.label), room / 2));
    FitBlock(*metrics_, row.label, room - WidthOf(value));
    Align(value, row.hit, EndX(*metrics_, row.hit, end, WidthOf(value)));
    row.value = std::move(value);
  }

  const Metrics* metrics_;
  const Level* level_;
  const umbra::ui::ViewModel* view_model_;
  bool plugin_;
  bool back_;
  bool television_;
  float scale_;
  bool portrait_ = false;
  bool full_player_ = false;
  bool compact_ = false;
  bool touch_ = false;
  float top_ = 0;
  MenuLayout menu_;
};

}

std::optional<std::size_t> MenuLayout::HitRow(Point point) const {
  std::optional<std::size_t> category;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    if (!rows[index].press.value_or(rows[index].hit).Contains(point)) {
      continue;
    }
    if (!rows[index].category) {
      return index;
    }
    category = index;
  }
  return category;
}

namespace {

float NeededWidth(const std::vector<Draft>& items,
                  const std::optional<Draft>& header, float floor) {
  float needed = header.has_value() ? std::max(floor, header->needed) : floor;
  for (const Draft& draft : items) {
    needed = std::max(needed, draft.needed);
  }
  return needed;
}

bool DrawsOwnMenu(std::string_view style) {
  return style == kListStyle || style == kSheetStyle || style == kDrawerStyle;
}

}

std::optional<MenuLayout> PlaceMenu(const LayoutInput& input,
                                    const Layout& layout) {
  const umbra::ui::ViewModel& view_model = *input.view_model;
  if (view_model.modes.ad_active) {
    return std::nullopt;
  }
  if (DrawsOwnMenu(input.style->settings_menu)) {
    return input.style->settings_menu == kListStyle ? PlaceListMenu(input)
                                                    : PlaceSheetMenu(input);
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
  if (style.settings_menu == kPanelStyle) {
    return SettingsPanel(metrics, *level).Place();
  }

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

  const float needed =
      NeededWidth(items, header, style.target * kMinimumPanelTargets);
  const PanelPlan plan = PlanPanel(metrics, layout, needed, header.has_value());
  const float summary_width = std::max(0.0F, plan.width - (2 * style.small));
  const float summary_gap = style.small * 0.5F;
  const float content_height =
      plan.bottom - plan.margin - (2 * style.small) - plan.header_height;
  const auto summary_lines =
      SummaryLines(metrics, *level->node, summary_width, style.target,
                   summary_gap, content_height - style.target);
  const float summary_height = PluginSummaryHeight(
      summary_lines.size(), level->node->percentage.has_value(), style.target,
      summary_gap);
  const float available = content_height - summary_height;
  const auto item_capacity = static_cast<std::size_t>(
      std::max(1.0F, std::floor(available / style.target)));
  const auto [first, last] =
      VisibleItems(items.size(), item_capacity, view_model.menu.highlighted);

  const float height = (static_cast<float>(last - first) * style.target) +
                       plan.header_height + summary_height + (2 * style.small);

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
  top = PlacePluginSummary(metrics, menu, *level->node, summary_lines,
                           menu.panel.x + style.small, top, summary_width,
                           style.target, summary_gap);
  for (std::size_t index = first; index < last; ++index) {
    items[index].row.highlighted = index == view_model.menu.highlighted;
    place(items[index], plan.width, style.target);
  }
  return menu;
}

}
