#include "lux/desktop_ui/menu_list.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/menu_values.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;

struct ListSizes {
  float font = 16;
  float row_gap = 3;
  float row_y = 4;
  float row_x = 10;
  float lead = 10;
  float column_gap = 34;
  float pad_y = 20;
  float pad_end = 40;
  float width = 200;
  float close_end = 14;
  float close_top = 14;
};

constexpr float kLineHeight = 1.35F;
constexpr float kDot = 7;
constexpr float kDotGap = 9;
constexpr float kRadius = 11;
constexpr float kRing = 2;
constexpr float kCategoryReach = 34;
constexpr float kClose = 26;
constexpr float kCloseIcon = 22;
constexpr float kCloseReach = 10;
constexpr float kFade = 34;
constexpr float kShadeStrip = 4;
constexpr float kFitTolerance = 0.5F;
constexpr float kSubpixels = 64;

constexpr float kCategoryOpacity = 0.62F;
constexpr float kChoiceOpacity = 0.72F;
constexpr float kShownFill = 0.16F;
constexpr Rgba kShade{4.0F / 255, 6.0F / 255, 14.0F / 255, 1};
constexpr Rgba kInk{1, 1, 1, 1};
constexpr Rgba kFocusFill{1, 1, 1, 1};
constexpr Rgba kFocusInk{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};
struct ShadeStop {
  float at = 0;
  float opacity = 0;
};
constexpr std::array<ShadeStop, 9> kShadeStops{{{.at = 0, .opacity = 0.93F},
                                                {.at = 0.2F, .opacity = 0.925F},
                                                {.at = 0.3F, .opacity = 0.905F},
                                                {.at = 0.4F, .opacity = 0.85F},
                                                {.at = 0.5F, .opacity = 0.76F},
                                                {.at = 0.62F, .opacity = 0.62F},
                                                {.at = 0.75F, .opacity = 0.42F},
                                                {.at = 0.88F, .opacity = 0.22F},
                                                {.at = 1, .opacity = 0.1F}}};
constexpr float kPortraitShade = 0.86F;
constexpr float kSmallShade = 0.9F;

constexpr CubicBezier kEnterEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
constexpr CubicBezier kLeaveEase{.x1 = 0.4, .y1 = 0, .x2 = 0.9, .y2 = 0.6};
constexpr float kFadeInMs = 130;
constexpr float kSlideMs = 200;
constexpr float kChoicesDelayMs = 20;
constexpr float kCategoriesShift = 22;
constexpr float kChoicesShift = 34;
constexpr float kLeaveMs = 110;
constexpr float kLeaveShift = 18;
constexpr float kPastMs = 50;
constexpr float kPastShift = 8;
constexpr float kTurnMs = 170;
constexpr float kTurnDelayMs = 25;
constexpr float kTurnStepMs = 9;
constexpr float kTurnSpreadMs = 50;
constexpr float kTurnShift = 18;
constexpr float kDotMs = 190;

ListSizes SizesFor(Size viewport, bool television, bool touch) {
  const bool portrait = viewport.height > viewport.width;
  const bool small = !portrait && viewport.width < kSmallPlayerWidth;
  ListSizes sizes;
  if (small) {
    sizes = {.font = 14,
             .row_gap = 1,
             .row_y = 3,
             .column_gap = 18,
             .pad_y = 12,
             .pad_end = 44,
             .width = 140,
             .close_end = 10,
             .close_top = 8};
  }
  if (portrait) {
    sizes.column_gap = 20;
    sizes.pad_end = 20;
    sizes.width = 140;
  }
  if (television) {
    sizes.row_y = 5;
    sizes.row_x = 13;
    sizes.lead = 0;
    sizes.column_gap = 16;
  } else if (touch) {
    sizes.row_y = small ? 8 : 9;
  }
  return sizes;
}

float RowHeight(const ListSizes& sizes) {
  return (sizes.font * kLineHeight) + (2 * sizes.row_y);
}

float WidthOf(const TextBlock& block) {
  return block.shaped.advance * block.font_size;
}

std::pair<std::size_t, std::size_t> Window(std::size_t count,
                                           std::size_t capacity,
                                           std::size_t anchor) {
  if (count <= capacity) {
    return {0, count};
  }
  const std::size_t half = capacity / 2;
  const std::size_t first =
      std::min(anchor > half ? anchor - half : 0, count - capacity);
  return {first, first + capacity};
}

std::size_t SelectedChild(const MenuNode& node) {
  const auto found =
      std::ranges::find(node.children, true, &MenuNode::selected);
  return found == node.children.end()
             ? 0
             : static_cast<std::size_t>(found - node.children.begin());
}

class ListMenu {
 public:
  explicit ListMenu(const LayoutInput& input)
      : input_(&input),
        view_model_(input.view_model),
        television_(view_model_->modes.layout == umbra::ui::Layout::kTv),
        mirrored_(view_model_->modes.rtl),
        sizes_(SizesFor(input.viewport, television_,
                        input.volume_touch || view_model_->modes.layout ==
                                                  umbra::ui::Layout::kMobile)) {
  }

  std::optional<MenuLayout> Place() {
    const umbra::ui::MenuSection& menu = view_model_->menu;
    if (!menu.open || menu.root == nullptr) {
      return std::nullopt;
    }
    const MenuNode* level = menu.root.get();
    for (const std::uint32_t index : menu.path) {
      if (index >= level->children.size()) {
        return std::nullopt;
      }
      level = &level->children[index];
    }
    if (level->children.empty()) {
      return std::nullopt;
    }
    menu_.page = Shared(*level);
    menu_.full_player = true;
    menu_.panel = {0, 0, input_->viewport.width, input_->viewport.height};
    menu_.look = MenuPanelLook{
        .kind = MenuLookKind::kList, .scale = 1, .television = television_};
    const float choices_x =
        input_->viewport.width - sizes_.pad_end - sizes_.width - sizes_.lead;
    const float categories_end =
        choices_x + (2 * sizes_.lead) - sizes_.column_gap;
    if (menu.plugin) {
      PlacePluginTitle(*level, categories_end);
      PlaceChoices(*level, choices_x, menu.highlighted, true);
    } else {
      const std::uint32_t shown = ShownCategory(menu);
      PlaceCategories(categories_end, shown);
      if (shown < menu.root->children.size()) {
        const MenuNode& category = menu.root->children[shown];
        const bool inside = !menu.path.empty();
        PlaceChoices(category, choices_x,
                     inside ? menu.highlighted : SelectedChild(category),
                     inside);
      }
    }
    PlaceClose();
    return std::move(menu_);
  }

 private:
  [[nodiscard]] std::shared_ptr<const MenuNode> Shared(
      const MenuNode& node) const {
    return {view_model_->menu.root, &node};
  }

  [[nodiscard]] TextBlock Text(std::string text) const {
    TextBlock block;
    block.shaped = input_->shaper->Shape(text, input_->catalogue->Direction());
    block.text = std::move(text);
    block.font_size = sizes_.font;
    return block;
  }

  void Fit(TextBlock& block, float budget) const {
    if (WidthOf(block) > budget + kFitTolerance) {
      block.shaped =
          ElideToWidth(*input_->shaper, input_->catalogue->Direction(),
                       block.text, block.font_size, budget);
    }
  }

  [[nodiscard]] std::string LabelOf(const MenuNode& node,
                                    const MenuNode& level) const {
    if (view_model_->menu.plugin) {
      return input_->catalogue->Resolve(node.label_key, node.label_args);
    }
    const MenuRowText text = MenuRowTextOf(node, level, *input_->catalogue);
    if (node.kind == MenuItemKind::kSubmenu) {
      return text.label;
    }
    if (text.tag == "4K") {
      return text.tag;
    }
    return text.value.empty() ? text.label : text.label + ", " + text.value;
  }

  static float Snapped(float value) {
    return std::round(value * kSubpixels) / kSubpixels;
  }

  [[nodiscard]] Rect Placed(float x, float y, float width, float height) const {
    return {Snapped(mirrored_ ? input_->viewport.width - x - width : x),
            Snapped(y), Snapped(width), Snapped(height)};
  }

  void SetText(MenuRowLayout& row, float offset) const {
    const FontMetrics font = input_->shaper->Metrics();
    const float line = (font.ascent + font.descent) * row.label.font_size;
    const float x = mirrored_ ? row.hit.Right() - offset - WidthOf(row.label)
                              : row.hit.x + offset;
    row.label.origin = {x, row.hit.y + ((row.hit.height - line) / 2) +
                               (font.ascent * row.label.font_size)};
  }

  [[nodiscard]] std::size_t Capacity() const {
    const float room =
        input_->viewport.height - (2 * sizes_.pad_y) + sizes_.row_gap;
    return static_cast<std::size_t>(std::max(
        1.0F, std::floor(room / (RowHeight(sizes_) + sizes_.row_gap))));
  }

  [[nodiscard]] float ColumnTop(std::size_t count) const {
    const float height =
        (static_cast<float>(count) * (RowHeight(sizes_) + sizes_.row_gap)) -
        sizes_.row_gap;
    return std::max(sizes_.pad_y, (input_->viewport.height - height) / 2);
  }

  void PlaceCategories(float right, std::uint32_t shown) {
    const MenuNode& root = *view_model_->menu.root;
    const bool focused = view_model_->menu.path.empty();
    const std::size_t anchor = focused ? view_model_->menu.highlighted : shown;
    const auto [first, last] = Window(root.children.size(), Capacity(), anchor);
    std::vector<TextBlock> labels;
    for (std::size_t index = first; index < last; ++index) {
      TextBlock label = Text(LabelOf(root.children[index], root));
      Fit(label, std::max(0.0F, right - (2 * sizes_.row_x)));
      labels.push_back(std::move(label));
    }
    float top = ColumnTop(last - first);
    for (std::size_t index = first; index < last; ++index) {
      const MenuNode& node = root.children[index];
      MenuRowLayout row;
      row.category = true;
      row.item = static_cast<std::int32_t>(index);
      row.target = Shared(node);
      row.selected = index == shown;
      row.command = node.kind != MenuItemKind::kSubmenu;
      row.highlighted = focused && index == view_model_->menu.highlighted;
      row.label = std::move(labels[index - first]);
      const float width = WidthOf(row.label) + (2 * sizes_.row_x);
      row.hit = Placed(right - width, top, width, RowHeight(sizes_));
      row.press = Placed(right - width - kCategoryReach, top,
                         width + kCategoryReach, RowHeight(sizes_));
      SetText(row, sizes_.row_x);
      top += RowHeight(sizes_) + sizes_.row_gap;
      menu_.rows.push_back(std::move(row));
    }
  }

  void PlaceChoices(const MenuNode& level, float x, std::size_t anchor,
                    bool focused) {
    const auto [first, last] =
        Window(level.children.size(), Capacity(), anchor);
    menu_.more_below = last < level.children.size();
    float top = ColumnTop(last - first);
    for (std::size_t index = first; index < last; ++index) {
      const MenuNode& node = level.children[index];
      MenuRowLayout row;
      row.item = static_cast<std::int32_t>(index);
      row.target = Shared(node);
      row.selected = node.selected;
      row.action = node.action;
      row.disabled = node.disabled;
      row.highlighted = focused && index == view_model_->menu.highlighted;
      row.hit = Placed(x, top, sizes_.width, RowHeight(sizes_));
      const float label = sizes_.row_x + kDot + kDotGap;
      const float dot_x = mirrored_ ? row.hit.Right() - sizes_.row_x - kDot
                                    : row.hit.x + sizes_.row_x;
      row.check = Rect{dot_x, row.hit.Centre().y - (kDot / 2), kDot, kDot};
      row.label = Text(LabelOf(node, level));
      if (node.answer != umbra::ui::MenuAnswerState::kNone) {
        row.value = Text(input_->catalogue->Resolve(
            node.answer == umbra::ui::MenuAnswerState::kCorrect
                ? "menu.plugin.correct"
                : "menu.plugin.wrong",
            {}));
        Fit(*row.value, sizes_.width / 2);
      }
      const float value_width = row.value.has_value() ? WidthOf(*row.value) : 0;
      const float suffix =
          row.value.has_value() ? value_width + sizes_.row_gap : 0;
      Fit(row.label,
          std::max(0.0F, sizes_.width - label - sizes_.row_x - suffix));
      SetText(row, label);
      if (row.value.has_value()) {
        const FontMetrics font = input_->shaper->Metrics();
        const float line = (font.ascent + font.descent) * row.value->font_size;
        row.value->origin = {mirrored_
                                 ? row.hit.x + sizes_.row_x
                                 : row.hit.Right() - sizes_.row_x - value_width,
                             row.hit.y + ((row.hit.height - line) / 2) +
                                 (font.ascent * row.value->font_size)};
      }
      if (row.action) {
        row.check.reset();
        row.label.origin.x = row.hit.Centre().x - (WidthOf(row.label) / 2);
      }
      top += RowHeight(sizes_) + sizes_.row_gap;
      menu_.rows.push_back(std::move(row));
    }
  }

  void PlacePluginTitle(const MenuNode& level, float right) {
    const bool nested = !view_model_->menu.path.empty();
    MenuRowLayout row;
    row.category = true;
    row.header = nested;
    row.selected = true;
    row.target = Shared(level);
    row.label =
        Text(input_->catalogue->Resolve(level.label_key, level.label_args));
    Fit(row.label, std::max(0.0F, right - (2 * sizes_.row_x)));
    const float width = WidthOf(row.label) + (2 * sizes_.row_x);
    row.hit = Placed(right - width, ColumnTop(1), width, RowHeight(sizes_));
    SetText(row, sizes_.row_x);
    const float summary_top = row.hit.Bottom() + sizes_.row_gap;
    if (nested) {
      menu_.rows.push_back(std::move(row));
    } else {
      menu_.title = std::move(row.label);
    }
    AddPluginSummary(level, right, summary_top);
  }

  void AddPluginSummary(const MenuNode& node, float right, float top) {
    const float left = sizes_.row_x;
    const float width = std::max(0.0F, right - (2 * sizes_.row_x));
    const FontMetrics font = input_->shaper->Metrics();
    const float line_height = (font.ascent + font.descent) * sizes_.font;
    const auto add = [&](std::string value, float y, bool emphasis) {
      TextBlock block = Text(std::move(value));
      Fit(block, width);
      block.origin = {mirrored_ ? right - sizes_.row_x - WidthOf(block) : left,
                      y + (font.ascent * sizes_.font)};
      menu_.texts.push_back(
          {.text = std::move(block), .alpha = 1, .emphasis = emphasis});
    };
    const float result_height =
        node.percentage.has_value() ? line_height + sizes_.row_gap : 0;
    const auto capacity = static_cast<std::size_t>(std::max(
        0.0F, std::floor((input_->viewport.height - top - result_height) /
                         line_height)));
    if (capacity > 0 && !node.body.empty()) {
      auto lines = WrapText(*input_->shaper, input_->catalogue->Direction(),
                            node.body, sizes_.font, width);
      if (lines.size() > capacity) {
        lines.resize(capacity);
        lines.back() += "…";
      }
      for (auto& line : lines) {
        add(std::move(line), top, false);
        top += line_height;
      }
      top += sizes_.row_gap;
    }
    if (node.percentage.has_value()) {
      add(MenuPercent(*input_->catalogue, *node.percentage), top, true);
    }
  }

  void PlaceClose() {
    const Rect box = Placed(input_->viewport.width - sizes_.close_end - kClose,
                            sizes_.close_top, kClose, kClose);
    menu_.close =
        MenuCloseLayout{.hit = box.Inflated(kCloseReach),
                        .glyph = {},
                        .icon = box.Inflated((kCloseIcon - kClose) / 2)};
  }

  const LayoutInput* input_;
  const umbra::ui::ViewModel* view_model_;
  bool television_;
  bool mirrored_;
  ListSizes sizes_;
  MenuLayout menu_;
};

float ShadeAlpha(float from_end) {
  for (std::size_t index = 1; index < kShadeStops.size(); ++index) {
    const ShadeStop& from = kShadeStops.at(index - 1);
    const ShadeStop& to = kShadeStops.at(index);
    if (from_end <= to.at) {
      const float part = (from_end - from.at) / (to.at - from.at);
      return std::lerp(from.opacity, to.opacity, part);
    }
  }
  return kShadeStops.back().opacity;
}

void PaintBackdrop(DrawList& list, const Rect& panel, bool mirrored,
                   float alpha) {
  if (panel.height > panel.width) {
    list.FillRoundedRect(panel, 0, Scaled(kShade, alpha * kPortraitShade));
    return;
  }
  if (panel.width < kSmallPlayerWidth) {
    list.FillRoundedRect(panel, 0, Scaled(kShade, alpha * kSmallShade));
    return;
  }
  for (int step = 0; static_cast<float>(step) * kShadeStrip < panel.width;
       ++step) {
    const float x = static_cast<float>(step) * kShadeStrip;
    const float width = std::min(kShadeStrip, panel.width - x);
    const float centre = (x + (width / 2)) / panel.width;
    const float from_end = mirrored ? centre : 1 - centre;
    list.FillRoundedRect(Rect{panel.x + x, panel.y, width, panel.height}, 0,
                         Scaled(kShade, alpha * ShadeAlpha(from_end)));
  }
}

void PaintBlock(DrawList& list, const TextBlock& block, const Rgba& colour,
                bool bold = false) {
  const GlyphStyle style{.bold = bold, .italic = false, .sideways = false};
  float x = block.origin.x;
  for (const ShapedGlyph& glyph : block.shaped.glyphs) {
    list.DrawGlyph(glyph.glyph,
                   Point{x + (glyph.x_offset * block.font_size),
                         block.origin.y - (glyph.y_offset * block.font_size)},
                   block.font_size, colour, glyph.face_id, style);
    x += glyph.x_advance * block.font_size;
  }
}

struct RowPaint {
  MenuPanelLook look;
  Rgba focus_ring;
  Rgba accent;
  float alpha = 1;
  bool focus = false;
  bool hovered = false;
  float dot_travel = 0;
  const Style* style = nullptr;
};

const ButtonColours& RowButton(const Style& style, bool disabled, bool focus,
                               bool hovered) {
  if (disabled) {
    return style.disabled;
  }
  if (focus) {
    return style.focus;
  }
  if (hovered) {
    return style.hover;
  }
  return style.idle;
}

Rgba ChoiceAnswerColour(const MenuRowLayout& row, const Style& style,
                        const Rgba& fallback) {
  if (row.disabled) {
    return style.plugin_choice_disabled;
  }
  if (row.target) {
    if (row.target->answer == umbra::ui::MenuAnswerState::kCorrect) {
      return style.plugin_choice_correct;
    }
    if (row.target->answer == umbra::ui::MenuAnswerState::kWrong) {
      return style.plugin_choice_wrong;
    }
  }
  return fallback;
}

struct RowTextStyle {
  Rgba ink;
  float opacity = 1;
};

RowTextStyle PaintRowSurface(DrawList& list, const MenuRowLayout& row,
                             const RowPaint& paint, float corner,
                             float row_alpha) {
  const bool focus = paint.focus;
  const bool hovered = paint.hovered;
  const Style& style = *paint.style;
  const float alpha = paint.alpha;
  RowTextStyle text{
      .ink = kInk, .opacity = row.category ? kCategoryOpacity : kChoiceOpacity};
  if (row.selected) {
    text.opacity = 1;
  }
  if (paint.look.television && focus) {
    list.FillRoundedRect(row.hit, corner, Scaled(kFocusFill, alpha));
    text.ink = kFocusInk;
    text.opacity = 1;
  } else if (paint.look.television && row.category && row.selected) {
    list.FillRoundedRect(row.hit, corner, Scaled(kInk, alpha * kShownFill));
  } else if (focus) {
    list.StrokeRoundedRect(row.hit, corner, kRing,
                           Scaled(paint.focus_ring, alpha));
  }
  if (row.action) {
    const ButtonColours& button =
        RowButton(style, row.disabled, focus, hovered);
    list.FillRoundedRect(row.hit, corner, Scaled(button.background, row_alpha));
    list.StrokeRoundedRect(row.hit, corner, 1,
                           Scaled(button.foreground, row_alpha));
    text.ink = button.foreground;
    text.opacity = 1;
  } else if (row.disabled) {
    text.ink = style.plugin_choice_disabled;
  }
  return text;
}

void PaintRow(DrawList& list, const MenuRowLayout& row, const RowPaint& paint) {
  const MenuPanelLook& look = paint.look;
  const Rgba& accent = paint.accent;
  const float alpha = paint.alpha;
  const bool focus = paint.focus;
  const float dot_travel = paint.dot_travel;
  const Style& style = *paint.style;
  const float corner = kRadius * look.scale;
  const float row_alpha =
      alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const RowTextStyle text =
      PaintRowSurface(list, row, paint, corner, row_alpha);
  if (row.check.has_value() && row.selected) {
    Rect dot = *row.check;
    dot.y += dot_travel;
    list.FillRoundedRect(
        dot, dot.width / 2,
        Scaled(look.television && focus ? text.ink : accent, row_alpha));
  }
  PaintBlock(list, row.label, Scaled(text.ink, row_alpha * text.opacity),
             row.selected || (look.television && focus));
  if (row.value.has_value()) {
    const Rgba answer = ChoiceAnswerColour(row, style, kInk);
    PaintBlock(list, *row.value, Scaled(answer, row_alpha * kChoiceOpacity));
  }
}

struct ColumnPaint {
  const MenuLayout* menu = nullptr;
  MenuPanelLook look;
  Rgba focus_ring;
  Rgba accent;
  const Interaction* interaction = nullptr;
  float alpha = 1;
  const Style* style = nullptr;
};

bool Focused(const ColumnPaint& paint, std::size_t index) {
  const MenuRowLayout& row = paint.menu->rows[index];
  return row.highlighted &&
         (paint.look.television || paint.interaction->keyboard);
}

float BelowFade(const MenuLayout& menu, float scale, const MenuRowLayout& row) {
  if (!menu.more_below) {
    return 1;
  }
  return std::clamp((menu.panel.Bottom() - row.hit.Centre().y) /
                        ((kFade + (row.hit.height / 2)) * scale),
                    0.0F, 1.0F);
}

void PaintCategories(DrawList& list, const ColumnPaint& paint) {
  const MenuLayout& menu = *paint.menu;
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    if (menu.rows[index].category) {
      PaintRow(list, menu.rows[index],
               RowPaint{.look = paint.look,
                        .focus_ring = paint.focus_ring,
                        .accent = paint.accent,
                        .alpha = paint.alpha,
                        .focus = Focused(paint, index),
                        .hovered = paint.interaction->menu_row == index,
                        .style = paint.style});
    }
  }
  if (menu.title) {
    PaintBlock(list, *menu.title, Scaled(kInk, paint.alpha));
  }
  for (const MenuText& text : menu.texts) {
    PaintBlock(list, text.text,
               Scaled(text.emphasis ? paint.style->plugin_result : kInk,
                      paint.alpha * text.alpha));
  }
}

float TurnDelay(std::size_t order, std::size_t count) {
  const float step = std::min(
      kTurnStepMs,
      kTurnSpreadMs / static_cast<float>(std::max<std::size_t>(count, 1)));
  return kTurnDelayMs + (static_cast<float>(order) * step);
}

void PaintChoices(DrawList& list, const ColumnPaint& paint,
                  const MenuPageMotion& motion) {
  const MenuLayout& menu = *paint.menu;
  const auto count = static_cast<std::size_t>(
      std::ranges::count(menu.rows, false, &MenuRowLayout::category));
  std::size_t order = 0;
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    if (row.category) {
      continue;
    }
    float shift = 0;
    float opacity = 1;
    if (motion.turn_ms.has_value()) {
      const std::size_t place = motion.turn_way > 0 ? order : count - 1 - order;
      const float progress = EvaluateEasing(
          kEnterEase,
          std::clamp((*motion.turn_ms - TurnDelay(place, count)) / kTurnMs,
                     0.0F, 1.0F));
      shift = motion.turn_way * kTurnShift * paint.look.scale * (1 - progress);
      opacity = progress;
    }
    ++order;
    list.PushMotion(Affine::Translation(0, shift), opacity);
    PaintRow(
        list, row,
        RowPaint{.look = paint.look,
                 .focus_ring = paint.focus_ring,
                 .accent = paint.accent,
                 .alpha = paint.alpha * BelowFade(menu, paint.look.scale, row),
                 .focus = Focused(paint, index),
                 .hovered = paint.interaction->menu_row == index,
                 .dot_travel = motion.dot_travel,
                 .style = paint.style});
    list.PopMotion();
  }
}

float Progress(const CubicBezier& curve, float ms, float duration) {
  return EvaluateEasing(curve, std::clamp(ms / duration, 0.0F, 1.0F));
}

}

std::optional<MenuLayout> PlaceListMenu(const LayoutInput& input) {
  return ListMenu(input).Place();
}

std::uint32_t ShownCategory(const umbra::ui::MenuSection& menu) {
  return menu.path.empty() ? menu.category : menu.path.front();
}

std::optional<float> ListDotY(const MenuLayout& menu) {
  for (const MenuRowLayout& row : menu.rows) {
    if (row.check.has_value() && row.selected) {
      return row.check->y;
    }
  }
  return std::nullopt;
}

void PoseListOpening(float ms, float way, MenuPose& pose) {
  pose.scale = 1;
  pose.opacity = Progress(kEnterEase, ms, kFadeInMs);
  const float categories = Progress(kEnterEase, ms, kSlideMs);
  const float choices = Progress(kEnterEase, ms - kChoicesDelayMs, kSlideMs);
  pose.page.categories_opacity = categories;
  pose.page.categories_shift = way * kCategoriesShift * (1 - categories);
  pose.page.options_opacity = choices;
  pose.page.options_shift = way * kChoicesShift * (1 - choices);
}

void PoseListClosing(float ms, float way, MenuPose& pose) {
  const float left = Progress(kLeaveEase, ms, kLeaveMs);
  pose.scale = 1;
  pose.opacity = 1 - left;
  pose.shift_x = way * kLeaveShift * left;
}

void PoseListTurn(float ms, float scale, MenuPageMotion& page) {
  page.turn_ms = ms;
  if (ms >= kPastMs) {
    page.past = nullptr;
    return;
  }
  const float left = std::clamp(ms / kPastMs, 0.0F, 1.0F);
  page.past_shift = -page.turn_way * kPastShift * scale * left;
  page.past_opacity = 1 - left;
}

void PoseListChoice(float ms, float travel, MenuPageMotion& page) {
  page.dot_travel = travel * (1 - Progress(kEnterEase, ms, kDotMs));
}

void PaintListMenu(DrawList& list, const MenuLayout& menu, const Style& style,
                   const Interaction& interaction, float alpha,
                   const MenuPageMotion& motion) {
  const bool mirrored = menu.close && menu.close->hit.x < menu.panel.Centre().x;
  PaintBackdrop(list, menu.panel, mirrored, alpha);
  list.PushClip(menu.panel);
  const ColumnPaint paint{.menu = &menu,
                          .look = menu.look.value_or(MenuPanelLook{}),
                          .focus_ring = style.focus_ring,
                          .accent = style.accent,
                          .interaction = &interaction,
                          .alpha = alpha,
                          .style = &style};
  list.PushMotion(Affine::Translation(motion.categories_shift, 0),
                  motion.categories_opacity);
  PaintCategories(list, paint);
  list.PopMotion();
  if (motion.past != nullptr && motion.past->look.has_value()) {
    Interaction calm = interaction;
    calm.keyboard = false;
    list.PushMotion(Affine::Translation(0, motion.past_shift),
                    motion.past_opacity);
    PaintChoices(list,
                 ColumnPaint{.menu = motion.past,
                             .look = *motion.past->look,
                             .focus_ring = style.focus_ring,
                             .accent = style.accent,
                             .interaction = &calm,
                             .alpha = alpha,
                             .style = &style},
                 MenuPageMotion{});
    list.PopMotion();
  }
  list.PushMotion(Affine::Translation(motion.options_shift, 0),
                  motion.options_opacity);
  PaintChoices(list, paint, motion);
  list.PopMotion();
  if (menu.close && menu.close->icon) {
    list.DrawIcon(*menu.close->icon, IconId::kClose, Scaled(kInk, alpha));
  }
  list.PopClip();
}

}
