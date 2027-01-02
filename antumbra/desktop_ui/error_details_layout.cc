#include "lux/desktop_ui/error_details_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/error_style.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_blocks.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

constexpr CubicBezier kDetailsEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
constexpr std::int64_t kDetailsMovementUs = 200'000;
constexpr std::int64_t kDetailsPageUs = 190'000;
constexpr float kDetailsPageSlide = 28;
constexpr float kDetailsListSlide = 24;
constexpr float kDetailsRise = 8;

enum class Align { kStart, kCentre, kEnd };

struct Column {
  float x = 0;
  float width = 0;
  Align align = Align::kCentre;
};

struct Row {
  std::vector<TextBlock> label;
  std::vector<TextBlock> value;
  float height = 0;
};

struct Metrics {
  bool open = false;
  bool page = false;
  bool medium = false;
  bool short_page = false;
  bool columns = false;
  bool stacked = false;
  float label_size = 0;
  float value_size = 0;
  float row_padding = 0;
};

struct RowsBox {
  std::vector<Row> rows;
  float width = 0;
  float height = 0;
  float padding_x = 0;
  float padding_top = 0;
  float padding_bottom = 0;
};

struct Action {
  ErrorButton button;
  float width = 0;
  float height = 0;
};

void SizeAsPage(Metrics& metrics) {
  metrics.value_size = metrics.short_page ? kErrorDetailsPageShortFontSize
                                          : kErrorDetailsPageFontSize;
  metrics.label_size = metrics.value_size;
  metrics.row_padding = metrics.short_page ? kErrorDetailsPageShortRowPadding
                                           : kErrorDetailsPageRowPadding;
}

void SizeAsList(Metrics& metrics) {
  metrics.value_size = metrics.medium ? kErrorDetailsMediumListFontSize
                                      : kErrorDetailsListFontSize;
  metrics.label_size = kErrorDetailsListLabelSize;
  metrics.row_padding = metrics.medium ? kErrorDetailsMediumRowPadding
                                       : kErrorDetailsListRowPadding;
}

void SizeAsSurface(Metrics& metrics, bool drawer) {
  metrics.value_size =
      metrics.medium ? kErrorDetailsMediumFontSize : kErrorDetailsFontSize;
  metrics.label_size =
      drawer ? kErrorDetailsDrawerLabelSize : metrics.value_size;
  metrics.row_padding =
      drawer ? kErrorDetailsDrawerRowPadding : kErrorDetailsRowPadding;
  if (metrics.medium) {
    metrics.row_padding = kErrorDetailsMediumRowPadding;
  }
}

Metrics MetricsOf(const ErrorDetailsInput& input) {
  const float width = input.layout->viewport.width;
  Metrics metrics;
  metrics.open = input.details->open;
  metrics.page = metrics.open && width < kErrorCompactWidth;
  metrics.medium =
      metrics.open && !metrics.page && width < kErrorDetailsMediumWidth;
  metrics.short_page = metrics.page && width < kNoticeShortWidth;
  const bool list = input.style == CardStyle::kList && !metrics.page;
  const bool drawer =
      input.style == CardStyle::kDrawer && !metrics.page && !metrics.medium;
  metrics.columns = metrics.open && list && !input.portrait;
  metrics.stacked = list || drawer;
  if (metrics.page) {
    SizeAsPage(metrics);
  } else if (list) {
    SizeAsList(metrics);
  } else {
    SizeAsSurface(metrics, drawer);
  }
  return metrics;
}

float Width(const TextBlock& block) {
  return block.shaped.advance * block.font_size;
}

float Widest(const std::vector<TextBlock>& lines) {
  float widest = 0;
  for (const TextBlock& line : lines) {
    widest = std::max(widest, Width(line));
  }
  return widest;
}

float Place(const Column& column, float width, bool rtl) {
  if (column.align == Align::kCentre) {
    return column.x + ((column.width - width) / 2);
  }
  const bool right = (column.align == Align::kEnd) != rtl;
  return right ? column.x + column.width - width : column.x;
}

std::vector<std::pair<std::string, std::string>> RowTexts(
    const ErrorDetailsInput& input) {
  const StringCatalogue& catalogue = *input.layout->catalogue;
  std::vector<std::pair<std::string, std::string>> texts;
  for (const umbra::ui::ErrorRow& row : input.details->rows) {
    std::string value = row.value;
    if (row.limit > 0) {
      value = catalogue.Resolve(
          "error.detail.attempts_of",
          {umbra::ui::TextArg{.name = "count", .value = row.value},
           umbra::ui::TextArg{.name = "limit", .value = row.limit}});
    }
    texts.emplace_back(catalogue.Resolve(row.label_key, {}), std::move(value));
  }
  return texts;
}

float LeadingOf(float font_size) { return font_size * kErrorDetailsLeading; }

RowsBox BoxFor(const ErrorDetailsInput& input, const Metrics& metrics) {
  const float viewport = input.layout->viewport.width;
  RowsBox box;
  if (metrics.page) {
    const bool compact = input.layout->view_model->modes.compact_messages &&
                         IsNarrowLandscape(input.layout->viewport);
    box.width = std::max(0.0F, viewport - (2 * (compact ? kCompactDetailsInset
                                                        : input.size.padding)));
    return box;
  }
  switch (input.style) {
    case CardStyle::kPanel:
      box.width =
          metrics.medium ? kErrorDetailsMediumSurfaceWidth : kErrorDetailsWidth;
      box.padding_x = kErrorDetailsPaddingInline;
      box.padding_top = kErrorDetailsPaddingBlock;
      box.padding_bottom = kErrorDetailsPaddingBlock;
      break;
    case CardStyle::kSheet:
      box.width = metrics.medium ? kErrorDetailsMediumSurfaceWidth
                                 : kErrorDetailsSheetWidth;
      box.padding_top = kErrorDetailsSheetRulePadding + kErrorDetailsRuleWidth;
      break;
    case CardStyle::kDrawer:
      box.width = input.max_width;
      box.padding_top = kErrorDetailsDrawerRulePadding + kErrorDetailsRuleWidth;
      break;
    case CardStyle::kList:
      box.width = metrics.medium ? kErrorDetailsMediumListColumn
                                 : kErrorDetailsListColumn;
      if (input.portrait) {
        box.width = input.max_width;
      }
      break;
  }
  const float limit = input.style == CardStyle::kSheet
                          ? viewport - (2 * input.side)
                          : viewport - (2 * input.size.padding);
  box.width = std::clamp(box.width, 0.0F, std::max(0.0F, limit));
  return box;
}

RowsBox MeasureRows(const ErrorDetailsInput& input, const Metrics& metrics) {
  const TextShaper& shaper = *input.layout->shaper;
  const StringCatalogue& catalogue = *input.layout->catalogue;
  RowsBox box = BoxFor(input, metrics);
  const float inner = std::max(0.0F, box.width - (2 * box.padding_x));
  const float value_line = LeadingOf(metrics.value_size);
  float natural = 0;
  box.height = box.padding_top + box.padding_bottom;
  for (auto& [label, value] : RowTexts(input)) {
    Row row;
    row.label.push_back(
        MakeBlock(shaper, catalogue, std::move(label), metrics.label_size));
    const float label_width = Width(row.label.front());
    const float room =
        metrics.stacked ? inner
                        : std::max(metrics.value_size,
                                   inner - label_width - kErrorDetailsRowGap);
    row.value =
        MakeWrappedBlocks(shaper, catalogue, value, metrics.value_size, room);
    const float value_height =
        value_line * static_cast<float>(row.value.size());
    row.height = (2 * metrics.row_padding) +
                 (metrics.stacked
                      ? LeadingOf(metrics.label_size) + value_height
                      : std::max(LeadingOf(metrics.label_size), value_height));
    box.height += row.height;
    natural = std::max(natural,
                       label_width + kErrorDetailsRowGap + Widest(row.value));
    box.rows.push_back(std::move(row));
  }
  if (metrics.page) {
    box.width = std::min(box.width, natural);
  }
  return box;
}

void PlaceRows(ErrorLayout& error, const Metrics& metrics, RowsBox box,
               const FontMetrics& font, float x, float top, Align align) {
  if (!error.details) {
    return;
  }
  ErrorDetailsLayout& details = *error.details;
  float cursor = top + box.padding_top;
  const Column column{.x = x + box.padding_x,
                      .width = box.width - (2 * box.padding_x),
                      .align = align};
  const float label_line = LeadingOf(metrics.label_size);
  const float value_line = LeadingOf(metrics.value_size);
  for (Row& row : box.rows) {
    cursor += metrics.row_padding;
    float value_top = cursor;
    const Column start{.x = column.x,
                       .width = column.width,
                       .align = metrics.stacked ? align : Align::kStart};
    for (TextBlock& label : row.label) {
      label.origin = {Place(start, Width(label), error.rtl),
                      BaselineIn(font, label.font_size, cursor, label_line)};
      details.labels.push_back(std::move(label));
    }
    if (metrics.stacked) {
      value_top += label_line;
    }
    const Column end{.x = column.x,
                     .width = column.width,
                     .align = metrics.stacked ? align : Align::kEnd};
    for (TextBlock& value : row.value) {
      value.origin = {Place(end, Width(value), error.rtl),
                      BaselineIn(font, value.font_size, value_top, value_line)};
      value_top += value_line;
      details.values.push_back(std::move(value));
    }
    cursor += row.height - metrics.row_padding;
  }
}

std::optional<ErrorButton> Take(std::vector<ErrorButton>& buttons,
                                ErrorAction action) {
  const auto found = std::ranges::find_if(
      buttons,
      [action](const ErrorButton& button) { return button.action == action; });
  if (found == buttons.end()) {
    return std::nullopt;
  }
  ErrorButton button = std::move(*found);
  buttons.erase(found);
  return button;
}

std::vector<Action> Actions(std::optional<ErrorButton> retry,
                            const ErrorDetailsInput& input) {
  const StringCatalogue& catalogue = *input.layout->catalogue;
  const TextShaper& shaper = *input.layout->shaper;
  std::vector<Action> actions;
  if (retry) {
    const float width = retry->hit.width;
    const float height = retry->hit.height;
    actions.push_back(
        {.button = std::move(*retry), .width = width, .height = height});
  }
  const float size = input.size.retry_size;
  TextBlock label = MakeBlock(
      shaper, catalogue,
      catalogue.Resolve(
          input.details->open ? "error.hide_details" : "error.details", {}),
      size);
  const float width = Width(label) + kErrorDetailsChevronGap +
                      kErrorDetailsChevronSize +
                      (2 * input.size.retry_padding_x);
  const float height =
      LineHeight(shaper.Metrics(), size) + (2 * input.size.retry_padding_y);
  actions.push_back({.button = ErrorButton{.action = ErrorAction::kDetails,
                                           .hit = Rect{},
                                           .text = std::move(label)},
                     .width = width,
                     .height = height});
  if (actions.size() == 2 &&
      !input.layout->view_model->modes.main_action_at_start) {
    std::ranges::reverse(actions);
  }
  return actions;
}

void PlaceActions(ErrorLayout& error, const ErrorDetailsInput& input,
                  std::vector<Action> actions, const Column& column, float top,
                  bool stacked, float gap) {
  const FontMetrics font = input.layout->shaper->Metrics();
  float total = 0;
  for (const Action& action : actions) {
    total += action.width;
  }
  total += gap * static_cast<float>(actions.size() - 1);
  float x = Place(column, total, error.rtl);
  if (error.rtl) {
    x += total;
  }
  for (Action& action : actions) {
    ErrorButton& button = action.button;
    if (!button.text) {
      continue;
    }
    float left = 0;
    if (stacked) {
      left = Place(column, action.width, error.rtl);
    } else {
      left = error.rtl ? x - action.width : x;
      x += error.rtl ? -(action.width + gap) : action.width + gap;
    }
    button.hit = Rect{left, top, action.width, action.height};
    TextBlock& label = *button.text;
    float text_x = left + input.size.retry_padding_x;
    if (button.action == ErrorAction::kDetails) {
      const float icon_x = error.rtl ? left + input.size.retry_padding_x
                                     : left + action.width -
                                           input.size.retry_padding_x -
                                           kErrorDetailsChevronSize;
      button.icon =
          Rect{icon_x, top + ((action.height - kErrorDetailsChevronSize) / 2),
               kErrorDetailsChevronSize, kErrorDetailsChevronSize};
      if (error.rtl) {
        text_x = icon_x + kErrorDetailsChevronSize + kErrorDetailsChevronGap;
      }
    }
    label.origin = {text_x,
                    BaselineIn(font, label.font_size, top, action.height)};
    error.buttons.push_back(std::move(button));
    if (stacked) {
      top += action.height + gap;
    }
  }
}

struct Summary {
  std::vector<Action> actions;
  float icon = 0;
  bool message = true;
  bool stacked_actions = false;
  float action_gap = 0;
  float actions_width = 0;
  float actions_height = 0;
  float width = 0;
  float height = 0;
};

Summary MeasureSummary(const ErrorLayout& error, const ErrorDetailsInput& input,
                       const Metrics& metrics,
                       std::optional<ErrorButton> retry) {
  const ErrorMetrics& size = input.size;
  Summary summary;
  summary.actions = Actions(std::move(retry), input);
  summary.icon = metrics.medium || error.icon.Empty() ? 0 : size.icon_size;
  summary.message = !metrics.medium && !error.message.empty();
  summary.stacked_actions = metrics.medium && metrics.columns;
  summary.action_gap = input.style == CardStyle::kList
                           ? kErrorDetailsListActionGap
                           : kErrorDetailsActionGap;
  if (summary.stacked_actions) {
    summary.action_gap = kErrorDetailsMediumListActionGap;
  }
  for (const Action& action : summary.actions) {
    if (summary.stacked_actions) {
      summary.actions_width = std::max(summary.actions_width, action.width);
      summary.actions_height += action.height;
    } else {
      summary.actions_width += action.width;
      summary.actions_height = std::max(summary.actions_height, action.height);
    }
  }
  const float gaps =
      summary.action_gap * static_cast<float>(summary.actions.size() - 1);
  (summary.stacked_actions ? summary.actions_height : summary.actions_width) +=
      gaps;
  const FontMetrics font = input.layout->shaper->Metrics();
  summary.width =
      std::max({summary.icon, summary.actions_width, Widest(error.title),
                summary.message ? Widest(error.message) : 0.0F});
  summary.height = size.title_size * kErrorTitleLeading *
                   static_cast<float>(error.title.size());
  if (summary.icon > 0) {
    summary.height += summary.icon + size.gap + 2;
  }
  if (summary.message) {
    summary.height += size.gap + (LineHeight(font, size.advice_size) *
                                  static_cast<float>(error.message.size()));
  }
  summary.height += size.gap + size.retry_margin + summary.actions_height;
  return summary;
}

void PlaceSummary(ErrorLayout& error, const ErrorDetailsInput& input,
                  Summary summary, const Column& column, float top) {
  const ErrorMetrics& size = input.size;
  const FontMetrics font = input.layout->shaper->Metrics();
  if (summary.icon > 0) {
    error.icon = Rect{Place(column, summary.icon, error.rtl), top, summary.icon,
                      summary.icon};
    top += summary.icon + size.gap + 2;
  } else {
    error.icon = Rect{};
  }
  const auto lines = [&](std::vector<TextBlock>& blocks, float line) {
    for (TextBlock& block : blocks) {
      block.origin = {Place(column, Width(block), error.rtl),
                      BaselineIn(font, block.font_size, top, line)};
      top += line;
    }
  };
  lines(error.title, size.title_size * kErrorTitleLeading);
  if (summary.message) {
    top += size.gap;
    lines(error.message, LineHeight(font, size.advice_size));
  } else {
    error.message.clear();
  }
  top += size.gap + size.retry_margin;
  PlaceActions(error, input, std::move(summary.actions), column, top,
               summary.stacked_actions, summary.action_gap);
}

void PlaceCode(ErrorLayout& error, const ErrorDetailsInput& input,
               ErrorButton copy, const Column& column, float top, float gap) {
  if (!copy.text) {
    return;
  }
  const FontMetrics font = input.layout->shaper->Metrics();
  TextBlock& code = *copy.text;
  const float width = Width(code);
  const float height = LineHeight(font, code.font_size);
  const float left = Place(column, width, error.rtl);
  code.origin = {left, BaselineIn(font, code.font_size, top, height)};
  const float hit_top = std::max(top - kErrorCopyInsetY, top - gap);
  copy.hit =
      Rect{left - kErrorCopyInsetX, hit_top, width + (2 * kErrorCopyInsetX),
           top + height + kErrorCopyInsetY - hit_top};
  error.buttons.push_back(std::move(copy));
}

void ArrangePage(ErrorLayout& error, const ErrorDetailsInput& input,
                 const Metrics& metrics, RowsBox box, ErrorButton copy) {
  if (!copy.text || !error.details) {
    return;
  }
  const auto [width, height] = input.layout->viewport;
  const TextShaper& shaper = *input.layout->shaper;
  const StringCatalogue& catalogue = *input.layout->catalogue;
  const FontMetrics font = shaper.Metrics();
  const bool compact = input.layout->view_model->modes.compact_messages &&
                       IsNarrowLandscape(input.layout->viewport);
  const float head = compact              ? kCompactDetailsHeading
                     : metrics.short_page ? kErrorDetailsPageShortHeadHeight
                                          : kErrorDetailsPageHeadHeight;
  TextBlock heading =
      MakeBlock(shaper, catalogue, catalogue.Resolve("error.details_title", {}),
                metrics.short_page ? kErrorDetailsPageShortHeadSize
                                   : kErrorDetailsPageHeadSize);
  const float heading_width =
      kErrorDetailsPageIconSize + kErrorDetailsPageHeadGap + Width(heading);
  const float column_width =
      std::min(std::max({box.width, heading_width, Width(*copy.text)}),
               std::max(0.0F, width - (2 * (compact ? kCompactDetailsInset
                                                    : input.size.padding))));
  box.width = column_width;
  const float code_height = LineHeight(font, copy.text->font_size);
  const float code_gap = kErrorDetailsPageGap + kErrorDetailsPageCodeMargin;
  const float total =
      head + kErrorDetailsPageGap + box.height + code_gap + code_height;
  const Column column{.x = (width - column_width) / 2,
                      .width = column_width,
                      .align = Align::kStart};
  float top = compact ? 0.0F : std::max(0.0F, (height - total) / 2);
  const float icon_x = Place(column, kErrorDetailsPageIconSize, error.rtl);
  const Rect icon{icon_x, top + ((head - kErrorDetailsPageIconSize) / 2),
                  kErrorDetailsPageIconSize, kErrorDetailsPageIconSize};
  const float heading_x =
      error.rtl ? icon.x - kErrorDetailsPageHeadGap - Width(heading)
                : icon.Right() + kErrorDetailsPageHeadGap;
  heading.origin = {heading_x, BaselineIn(font, heading.font_size, top, head)};
  error.details->heading = std::move(heading);
  const Rect back = icon.Inflated(kErrorDetailsPageBackInset);
  error.buttons.push_back(
      ErrorButton{.action = ErrorAction::kBack,
                  .hit = compact ? back.Intersected({0, 0, width, head}) : back,
                  .text = std::nullopt,
                  .icon = icon});
  error.panel = Rect{column.x, top, column_width, total};
  top += head + kErrorDetailsPageGap;
  if (compact) {
    error.details->scroll_area =
        Rect{0, head, width, std::max(0.0F, height - head)};
    const float fade_space =
        kErrorDetailsPageGap + kCompactDetailsFade - kCompactDetailsFadeOverlap;
    error.details->scroll_limit = std::max(0.0F, total + fade_space - height);
    error.details->scroll = std::clamp(input.layout->error_details_scroll, 0.0F,
                                       error.details->scroll_limit);
    top -= error.details->scroll;
  }
  const float rows_height = box.height;
  PlaceRows(error, metrics, std::move(box), font, column.x, top, Align::kStart);
  PlaceCode(error, input, std::move(copy), column, top + rows_height + code_gap,
            code_gap);
  if (compact && error.buttons.back().action == ErrorAction::kCopy) {
    error.buttons.back().hit =
        error.buttons.back().hit.Intersected(*error.details->scroll_area);
  }
  error.style = CardStyle::kPanel;
  error.surface = Rect{};
  error.icon = Rect{};
  error.title.clear();
  error.message.clear();
}

void DecorateBox(ErrorDetailsLayout& details, const ErrorDetailsInput& input,
                 const Rect& box) {
  if (input.style == CardStyle::kPanel) {
    details.box = box;
  } else if (input.style == CardStyle::kSheet ||
             input.style == CardStyle::kDrawer) {
    details.rule = Rect{box.x, box.y, box.width, kErrorDetailsRuleWidth};
  }
}

void ArrangeColumns(ErrorLayout& error, const ErrorDetailsInput& input,
                    const Metrics& metrics, Summary summary, RowsBox box,
                    ErrorButton copy) {
  if (!copy.text) {
    return;
  }
  const auto [width, height] = input.layout->viewport;
  const FontMetrics font = input.layout->shaper->Metrics();
  const float side =
      metrics.medium ? kErrorDetailsMediumListPaddingInline : input.side;
  const float gap = metrics.medium ? kErrorDetailsMediumListColumnGap
                                   : kErrorDetailsListColumnGap;
  const float left_width = std::min(
      summary.width, std::max(0.0F, width - (2 * side) - gap - box.width));
  const float total = left_width + gap + box.width;
  const float origin = error.rtl ? side : width - side - total;
  const float summary_x = error.rtl ? origin + box.width + gap : origin;
  const float aside_x = error.rtl ? origin : origin + left_width + gap;
  const float code_height = LineHeight(font, copy.text->font_size);
  const float code_gap = kErrorDetailsAsideGap + kErrorDetailsCodeMargin;
  const float aside_height = box.height + code_gap + code_height;
  const float body = std::max(summary.height, aside_height);
  const float top = std::max(0.0F, (height - body) / 2);
  error.panel = Rect{origin, top, total, body};
  const float summary_top = top + ((body - summary.height) / 2);
  PlaceSummary(
      error, input, std::move(summary),
      Column{.x = summary_x, .width = left_width, .align = Align::kEnd},
      summary_top);
  const float aside_top = top + ((body - aside_height) / 2);
  const Column aside{.x = aside_x, .width = box.width, .align = Align::kStart};
  const float rows_height = box.height;
  PlaceRows(error, metrics, std::move(box), font, aside_x, aside_top,
            Align::kStart);
  PlaceCode(error, input, std::move(copy), aside,
            aside_top + rows_height + code_gap, code_gap);
}

struct SheetEdges {
  float side = 0;
  float inset = 0;
};

SheetEdges SheetEdgesOf(const ErrorDetailsInput& input,
                        const Metrics& metrics) {
  float block = kErrorSheetPaddingBlock;
  float inline_padding = kErrorSheetPaddingInline;
  if (metrics.open && input.portrait) {
    block = kErrorDetailsPortraitSheetPaddingBlock;
    inline_padding = kErrorDetailsPortraitSheetPaddingInline;
  } else if (metrics.medium) {
    block = kErrorDetailsMediumSheetPaddingBlock;
    inline_padding = kErrorDetailsMediumSheetPaddingInline;
  }
  return {.side = inline_padding + kErrorSheetBorderWidth,
          .inset = block + kErrorSheetBorderWidth};
}

void ArrangeColumn(ErrorLayout& error, const ErrorDetailsInput& input,
                   const Metrics& metrics, Summary summary, RowsBox box,
                   ErrorButton copy) {
  if (!copy.text) {
    return;
  }
  const auto [width, height] = input.layout->viewport;
  const FontMetrics font = input.layout->shaper->Metrics();
  const ErrorMetrics& size = input.size;
  const float code_height = LineHeight(font, copy.text->font_size);
  const float between =
      metrics.medium ? kErrorDetailsMediumGap : kErrorDetailsGap;
  const float code_gap = metrics.open
                             ? kErrorDetailsAsideGap + kErrorDetailsCodeMargin
                             : size.gap + size.code_margin;
  const float rows_height = metrics.open ? box.height : 0;
  const float total = summary.height +
                      (metrics.open ? between + rows_height : 0) + code_gap +
                      code_height;
  const float widest = std::max(
      {summary.width, Width(*copy.text), metrics.open ? box.width : 0.0F});
  SheetEdges edges{.side = input.side};
  if (input.style == CardStyle::kSheet) {
    edges = SheetEdgesOf(input, metrics);
  }
  float side = edges.side;
  const float inset = edges.inset;
  float top = std::max(0.0F, (height - total) / 2);
  Column column{
      .x = (width - widest) / 2, .width = widest, .align = Align::kCentre};
  if (input.style == CardStyle::kSheet) {
    const float box_width = std::min(width, widest + (2 * side));
    error.surface = Rect{(width - box_width) / 2,
                         std::max(0.0F, (height - total - (2 * inset)) / 2),
                         box_width, total + (2 * inset)};
    error.surface_radius = kErrorSheetRadius;
    top = error.surface.y + inset;
  } else if (input.style == CardStyle::kDrawer && input.portrait) {
    const float box_height = std::min(height, total + (2 * side));
    error.surface = Rect{0, height - box_height, width, box_height};
    error.surface_radius = kErrorDrawerRadius;
    top = error.surface.y + side;
    column = {.x = side, .width = width - (2 * side), .align = Align::kStart};
  } else if (input.style == CardStyle::kDrawer) {
    error.surface = Rect{error.rtl ? 0.0F : width - kErrorDrawerWidth, 0,
                         kErrorDrawerWidth, height};
    if (metrics.medium) {
      side = kErrorDetailsMediumDrawerPaddingInline;
      box.width = std::max(0.0F, kErrorDrawerWidth - (2 * side));
    }
    column = {.x = error.surface.x + side,
              .width = kErrorDrawerWidth - (2 * side),
              .align = Align::kStart};
  } else if (input.style == CardStyle::kList) {
    column = {.x = side,
              .width = std::max(0.0F, width - (2 * side)),
              .align = Align::kEnd};
  }
  error.panel =
      input.style == CardStyle::kSheet || input.style == CardStyle::kDrawer
          ? error.surface
          : Rect{Place(column, widest, error.rtl), top, widest, total};
  const float summary_height = summary.height;
  PlaceSummary(error, input, std::move(summary), column, top);
  top += summary_height;
  if (metrics.open && error.details) {
    top += between;
    const bool full = input.style == CardStyle::kDrawer;
    const float box_width = full ? column.width : box.width;
    box.width = box_width;
    const Rect frame{Place(column, box_width, error.rtl), top, box_width,
                     box.height};
    DecorateBox(*error.details, input, frame);
    PlaceRows(error, metrics, std::move(box), font, frame.x, top,
              input.style == CardStyle::kList ? Align::kEnd : Align::kStart);
    top += rows_height;
  }
  PlaceCode(error, input, std::move(copy), column, top + code_gap, code_gap);
}

std::optional<Point> TopLeft(Rect rect) {
  if (rect.Empty()) {
    return std::nullopt;
  }
  return Point{rect.x, rect.y};
}

std::optional<Point> FirstLine(const std::vector<TextBlock>& lines) {
  return lines.empty() ? std::nullopt
                       : std::optional<Point>{lines.front().origin};
}

std::optional<Point> CodeOrigin(const ErrorLayout& error) {
  for (const ErrorButton& button : error.buttons) {
    if (button.action == ErrorAction::kCopy && button.text) {
      return button.text->origin;
    }
  }
  return std::nullopt;
}

std::optional<Point> ActionsOrigin(const ErrorLayout& error) {
  Rect actions;
  for (const ErrorButton& button : error.buttons) {
    if (button.action == ErrorAction::kRetry ||
        button.action == ErrorAction::kDetails) {
      actions = actions.United(button.hit);
    }
  }
  return TopLeft(actions);
}

Point FromOffset(std::optional<Point> before, std::optional<Point> after,
                 Point offset, Point body) {
  if (!before || !after) {
    return {};
  }
  const Point shift{before->x + offset.x + body.x - after->x,
                    before->y + offset.y + body.y - after->y};
  return std::abs(shift.x) + std::abs(shift.y) > 1 ? shift : Point{};
}

ErrorSummaryOffsets SummaryOffsets(const ErrorLayout& before,
                                   const ErrorLayout& after,
                                   const ErrorDetailsPose& current) {
  const auto shift = [&](std::optional<Point> first, std::optional<Point> last,
                         Point offset) {
    return FromOffset(first, last, offset, current.body);
  };
  return {
      .icon = shift(TopLeft(before.icon), TopLeft(after.icon),
                    current.summary.icon),
      .title = shift(FirstLine(before.title), FirstLine(after.title),
                     current.summary.title),
      .advice = shift(FirstLine(before.message), FirstLine(after.message),
                      current.summary.advice),
      .actions = shift(ActionsOrigin(before), ActionsOrigin(after),
                       current.summary.actions),
      .code =
          shift(CodeOrigin(before), CodeOrigin(after), current.summary.code),
  };
}
}

void ArrangeErrorDetails(ErrorLayout& error, const ErrorDetailsInput& input) {
  std::optional<ErrorButton> retry = Take(error.buttons, ErrorAction::kRetry);
  std::optional<ErrorButton> copy = Take(error.buttons, ErrorAction::kCopy);
  if (!copy) {
    return;
  }
  const Metrics metrics = MetricsOf(input);
  ErrorDetailsLayout& details = error.details.emplace();
  details.open = metrics.open;
  details.rows_enter_from_right =
      input.layout->style->ErrorCardStyle() == "list" && !input.portrait;
  RowsBox box;
  if (metrics.open) {
    for (const auto& [label, value] : RowTexts(input)) {
      details.rows.push_back(absl::StrCat(label, ": ", value));
    }
    error.copy_text =
        absl::StrCat(error.code, "\n", absl::StrJoin(details.rows, "\n"));
    box = MeasureRows(input, metrics);
  }
  if (metrics.page) {
    ArrangePage(error, input, metrics, std::move(box), std::move(*copy));
    return;
  }
  Summary summary = MeasureSummary(error, input, metrics, std::move(retry));
  if (metrics.columns) {
    ArrangeColumns(error, input, metrics, std::move(summary), std::move(box),
                   std::move(*copy));
    return;
  }
  ArrangeColumn(error, input, metrics, std::move(summary), std::move(box),
                std::move(*copy));
}

void ErrorDetailsMotion::Follow(const std::optional<ErrorLayout>& previous,
                                const std::optional<ErrorLayout>& next,
                                Size viewport, std::int64_t now_us,
                                bool reduced_motion) {
  if (reduced_motion || viewport != viewport_ || !previous || !next ||
      !previous->details || !next->details || previous->code != next->code ||
      (previous->style != next->style && !previous->details->heading &&
       !next->details->heading)) {
    start_us_.reset();
    viewport_ = viewport;
    return;
  }
  if (previous->details->open == next->details->open) {
    return;
  }
  const ErrorDetailsPose current = At(*previous, now_us);
  from_ = {};
  start_us_ = now_us;
  if (next->details->heading) {
    from_.body = {kDetailsPageSlide, 0};
    from_.body_alpha = 0;
  } else if (next->style == CardStyle::kSheet &&
             previous->style == CardStyle::kSheet &&
             std::abs(current.sheet.value_or(previous->surface).height -
                      next->surface.height) > 1) {
    from_.sheet = current.sheet.value_or(previous->surface);
  } else {
    from_.summary = SummaryOffsets(*previous, *next, current);
  }
  if (next->details->open) {
    from_.rows = next->details->rows_enter_from_right
                     ? Point{kDetailsListSlide, 0}
                     : Point{0, -kDetailsRise};
    from_.rows_alpha = 0;
  }
}

ErrorDetailsPose ErrorDetailsMotion::At(const ErrorLayout& error,
                                        std::int64_t now_us) const {
  if (!Active(now_us)) {
    return {};
  }
  const auto progress = [&](std::int64_t duration) {
    return EvaluateEasing(
        kDetailsEase,
        static_cast<float>(now_us - *start_us_) / static_cast<float>(duration));
  };
  const float part = progress(kDetailsMovementUs);
  const float page = progress(kDetailsPageUs);
  const auto to_rest = [](Point offset, float amount) -> Point {
    return {offset.x * (1 - amount), offset.y * (1 - amount)};
  };
  ErrorDetailsPose pose{
      .sheet = std::nullopt,
      .body = to_rest(from_.body, page),
      .body_alpha = std::lerp(from_.body_alpha, 1.0F, page),
      .rows = to_rest(from_.rows, part),
      .rows_alpha = std::lerp(from_.rows_alpha, 1.0F, part),
      .summary = {.icon = to_rest(from_.summary.icon, part),
                  .title = to_rest(from_.summary.title, part),
                  .advice = to_rest(from_.summary.advice, part),
                  .actions = to_rest(from_.summary.actions, part),
                  .code = to_rest(from_.summary.code, part)}};
  if (from_.sheet) {
    Rect surface = error.surface;
    surface.height = std::lerp(from_.sheet->height, surface.height, part);
    surface.y = std::max(0.0F, (viewport_.height - surface.height) / 2);
    pose.sheet = surface;
    pose.body.y = surface.y - error.surface.y;
  }
  return pose;
}

bool ErrorDetailsMotion::Active(std::int64_t now_us) const {
  return start_us_ && now_us - *start_us_ < kDetailsMovementUs;
}
}
