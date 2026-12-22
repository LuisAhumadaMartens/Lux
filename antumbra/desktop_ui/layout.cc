#include "lux/desktop_ui/layout.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlKind;
using umbra::ui::ControlView;
using umbra::ui::Slot;

constexpr float kVolumeSliderTargets = 3;

struct Item {
  const ControlView* control = nullptr;
  float width = 0;
};

float Total(const std::vector<Item>& items, float gap) {
  float total = 0;
  for (const Item& item : items) {
    total += item.width;
  }
  if (!items.empty()) {
    total += gap * static_cast<float>(items.size() - 1);
  }
  return total;
}

float LineHeight(const FontMetrics& metrics, float font_size) {
  return (metrics.ascent + metrics.descent) * font_size;
}

float BaselineIn(const FontMetrics& metrics, float font_size, float top,
                 float height) {
  const float line = LineHeight(metrics, font_size);
  return top + ((height - line) / 2) + (metrics.ascent * font_size);
}

ControlLayout PlaceControl(const ControlView& control, const Rect& hit,
                           const Style& style, bool rtl) {
  ControlLayout placed;
  placed.rtl = rtl;
  placed.id = control.id;
  placed.kind = control.kind;
  placed.hit = hit;
  placed.icon_id = IconFromToken(control.icon_token);
  placed.slider = control.kind == ControlKind::kSlider;
  if (placed.slider) {
    const float inset = style.medium / 2;
    placed.track = Rect{hit.x + inset, hit.Centre().y - (style.tight / 2),
                        hit.width - (2 * inset), style.tight};
  } else {
    const float side = style.large;
    placed.icon = Rect{hit.Centre().x - (side / 2), hit.Centre().y - (side / 2),
                       side, side};
  }
  return placed;
}

TextBlock MakeBlock(const TextShaper& shaper, const StringCatalogue& catalogue,
                    std::string text, float font_size) {
  TextBlock block;
  block.shaped = shaper.Shape(text, catalogue.Direction());
  block.text = std::move(text);
  block.font_size = font_size;
  return block;
}

std::vector<TextBlock> MakeWrappedBlocks(const TextShaper& shaper,
                                         const StringCatalogue& catalogue,
                                         const std::string& text,
                                         float font_size, float max_width) {
  std::vector<TextBlock> blocks;
  for (std::string& line :
       WrapText(shaper, catalogue.Direction(), text, font_size, max_width)) {
    blocks.push_back(MakeBlock(shaper, catalogue, std::move(line), font_size));
  }
  return blocks;
}

float WidestLine(const std::vector<TextBlock>& blocks) {
  float widest = 0;
  for (const TextBlock& block : blocks) {
    widest = std::max(widest, block.shaped.advance * block.font_size);
  }
  return widest;
}

bool ShowsLabel(ControlId id) {
  return id == ControlId::kLive || id == ControlId::kAdLearnMore;
}

float LabelledWidth(const LayoutInput& input, const Style& style,
                    std::initializer_list<std::string_view> keys) {
  float widest = 0;
  for (const std::string_view key : keys) {
    const TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue,
                  input.catalogue->Resolve(key, {}), style.font_body);
    widest = std::max(widest, block.shaped.advance * block.font_size);
  }
  return (2 * style.medium) + style.large + style.small + widest;
}

float ControlWidth(const ControlView& control, const LayoutInput& input,
                   const Style& style) {
  if (control.id == ControlId::kLive) {
    return LabelledWidth(input, style, {"control.live", "control.go_live"});
  }
  if (ShowsLabel(control.id)) {
    return LabelledWidth(input, style, {control.label_key});
  }
  return control.kind == ControlKind::kSlider
             ? style.target * kVolumeSliderTargets
             : style.target;
}

ControlLayout PlaceAny(const ControlView& control, const Rect& hit,
                       const LayoutInput& input, const Style& style,
                       const FontMetrics& metrics) {
  const bool rtl = input.view_model->modes.control_bar_rtl;
  ControlLayout placed = PlaceControl(control, hit, style, rtl);
  if (!ShowsLabel(control.id)) {
    return placed;
  }
  placed.icon =
      Rect{hit.FromStart(style.medium, style.large, rtl),
           hit.Centre().y - (style.large / 2), style.large, style.large};
  TextBlock label = MakeBlock(*input.shaper, *input.catalogue,
                              input.catalogue->Resolve(control.label_key, {}),
                              style.font_body);
  label.origin =
      Point{hit.FromStart(style.medium + style.large + style.small,
                          label.shaped.advance * label.font_size, rtl),
            BaselineIn(metrics, style.font_body, hit.y, hit.height)};
  placed.label = std::move(label);
  return placed;
}

std::string ErrorCategoryName(umbra::base::ErrorCode code) {
  const umbra::base::ErrorCatalogueEntry* entry = umbra::base::FindError(code);
  if (entry == nullptr) {
    return "other";
  }
  if (entry->category == umbra::base::ErrorCategory::kNetwork) {
    return "network";
  }
  if (entry->category == umbra::base::ErrorCategory::kDecode) {
    return "decode";
  }
  return "other";
}

std::optional<ErrorLayout> PlaceError(const LayoutInput& input,
                                      const Style& style,
                                      float layout_band_height) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.error.has_value()) {
    return std::nullopt;
  }
  const FontMetrics metrics = input.shaper->Metrics();
  const float max_content_width =
      input.viewport.width - (2 * style.medium) - (2 * style.large);
  ErrorLayout error;
  error.title = MakeWrappedBlocks(*input.shaper, *input.catalogue,
                                  input.catalogue->Resolve("error.title", {}),
                                  style.font_title, max_content_width);
  error.message = MakeWrappedBlocks(
      *input.shaper, *input.catalogue,
      input.catalogue->Resolve(
          "error.message",
          {umbra::ui::TextArg{.name = "category",
                              .value = ErrorCategoryName(modes.error->code)},
           umbra::ui::TextArg{
               .name = "code",
               .value = static_cast<std::int64_t>(modes.error->code)}}),
      style.font_body, max_content_width);
  const float content_width =
      std::max(WidestLine(error.title), WidestLine(error.message));
  const float panel_width =
      std::max(0.0F, std::min(content_width + (2 * style.large),
                              input.viewport.width - (2 * style.medium)));
  const float title_line = LineHeight(metrics, style.font_title);
  const float message_line = LineHeight(metrics, style.font_body);
  const float title_height =
      title_line * static_cast<float>(error.title.size());
  const float message_height =
      message_line * static_cast<float>(error.message.size());
  const float panel_height = style.large + style.target + style.medium +
                             title_height + style.small + message_height +
                             style.large;
  const float free_height = input.viewport.height - layout_band_height;
  error.panel = Rect{(input.viewport.width - panel_width) / 2,
                     std::max(0.0F, (free_height - panel_height) / 2),
                     panel_width, panel_height};
  const bool mirrored = modes.rtl;
  const auto start_x = [&](float width) {
    return mirrored ? error.panel.Right() - style.large - width
                    : error.panel.x + style.large;
  };
  error.icon = Rect{start_x(style.target), error.panel.y + style.large,
                    style.target, style.target};
  float top = error.icon.Bottom() + style.medium;
  for (TextBlock& line : error.title) {
    line.origin = Point{start_x(line.shaped.advance * line.font_size),
                        top + (metrics.ascent * style.font_title)};
    top += title_line;
  }
  top += style.small;
  for (TextBlock& line : error.message) {
    line.origin = Point{start_x(line.shaped.advance * line.font_size),
                        top + (metrics.ascent * style.font_body)};
    top += message_line;
  }
  return error;
}

void PlaceAdElements(Layout& layout, const LayoutInput& input,
                     const Style& style, const FontMetrics& metrics, float pad,
                     float seek_height) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.ad_active) {
    return;
  }
  const float width = input.viewport.width;
  const float seek_y = layout.band.y + style.small;
  const float baseline =
      BaselineIn(metrics, style.font_body, seek_y, seek_height);
  layout.provider_reserved = Rect{0, 0, width, layout.band.y};
  if (modes.ad_show_pod_position && modes.ad_pod_size > 0) {
    const std::string text = input.catalogue->Resolve(
        "ad.pod_position",
        {umbra::ui::TextArg{
             .name = "index",
             .value = static_cast<std::int64_t>(modes.ad_pod_index)},
         umbra::ui::TextArg{
             .name = "count",
             .value = static_cast<std::int64_t>(modes.ad_pod_size)}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, style.font_body);
    block.origin =
        Point{layout.band.FromStart(pad, block.shaped.advance * block.font_size,
                                    modes.control_bar_rtl),
              baseline};
    layout.ad_position = std::move(block);
  }
  if (modes.ad_show_countdown && modes.ad_countdown_seconds > 0) {
    const std::string text = input.catalogue->Resolve(
        "ad.countdown",
        {umbra::ui::TextArg{.name = "seconds",
                            .value = modes.ad_countdown_seconds}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, style.font_body);
    const float text_width = block.shaped.advance * style.font_body;
    block.origin =
        Point{layout.band.FromStart(pad, text_width, !modes.control_bar_rtl),
              baseline};
    layout.ad_countdown = std::move(block);
  }
}

void PlaceContentElements(Layout& layout, const LayoutInput& input,
                          const Style& style, float band_height) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (modes.ad_active) {
    return;
  }
  layout.error = PlaceError(input, style, band_height);
  if (modes.spinner) {
    SpinnerLayout spinner;
    spinner.centre = Point{input.viewport.width / 2, input.viewport.height / 2};
    spinner.radius = style.target / 2;
    spinner.dot = style.small;
    layout.spinner = spinner;
  }
}

}

const ControlLayout* Layout::Find(ControlId id) const {
  for (const ControlLayout& control : controls) {
    if (control.id == id) {
      return &control;
    }
  }
  return nullptr;
}

std::optional<ControlId> Layout::HitTest(Point point) const {
  for (const ControlLayout& control : controls) {
    if (control.hit.Contains(point)) {
      return control.id;
    }
  }
  return std::nullopt;
}

bool Layout::IntersectsProviderReserved(const Rect& view) const {
  return !view.Intersected(provider_reserved).Empty();
}

double SliderFraction(const ControlLayout& control, float x) {
  if (control.track.width <= 0) {
    return 0;
  }
  const float offset =
      control.rtl ? control.track.Right() - x : x - control.track.x;
  return std::clamp(static_cast<double>(offset / control.track.width), 0.0,
                    1.0);
}

namespace {

std::string LiveClockText(const umbra::ui::SeekBarSection& seek_bar,
                          std::int64_t position_us,
                          const StringCatalogue& catalogue, bool reserve) {
  if (seek_bar.at_live_edge && !reserve) {
    return {};
  }
  const std::int64_t span = seek_bar.window_end_us - seek_bar.window_start_us;
  const std::int64_t behind =
      reserve ? span
              : std::max<std::int64_t>(seek_bar.window_end_us - position_us, 0);
  std::string text = FormatClock(behind, behind >= kMicrosecondsPerHour);
  if (reserve) {
    for (char& character : text) {
      if (character >= '0' && character <= '9') {
        character = '0';
      }
    }
  }
  return catalogue.Resolve(
      "time.behind_live",
      {umbra::ui::TextArg{.name = "clock", .value = std::move(text)}});
}

}

std::string ClockText(const umbra::ui::SeekBarSection& seek_bar,
                      std::int64_t position_us,
                      const StringCatalogue& catalogue, bool reserve) {
  if (seek_bar.live) {
    return LiveClockText(seek_bar, position_us, catalogue, reserve);
  }
  const bool with_hours =
      seek_bar.duration_known && seek_bar.duration_us >= kMicrosecondsPerHour;
  const std::string elapsed = FormatClock(position_us, with_hours);
  const std::string total = FormatClock(
      seek_bar.duration_known ? seek_bar.duration_us : 0, with_hours);
  std::string text = absl::StrCat(elapsed, " / ", total);
  if (reserve) {
    for (char& character : text) {
      if (character >= '0' && character <= '9') {
        character = '0';
      }
    }
  }
  return text;
}

Layout ComputeLayout(const LayoutInput& input) {
  const Style style = StyleOf(*input.tokens);
  const umbra::ui::ViewModel& view_model = *input.view_model;
  const FontMetrics metrics = input.shaper->Metrics();
  Layout layout;
  layout.viewport = input.viewport;
  const float width = input.viewport.width;
  const float height = input.viewport.height;
  const bool rtl = view_model.modes.control_bar_rtl;
  const float pad = style.medium;
  const float seek_height = style.target;
  const float band_height =
      style.small + seek_height + style.target + style.small;
  layout.band = Rect{0, height - band_height, width, band_height};
  PlaceAdElements(layout, input, style, metrics, pad, seek_height);
  const float seek_y = layout.band.y + style.small;
  const float row_y = seek_y + seek_height;

  std::vector<Item> leading;
  std::vector<Item> trailing;
  for (const ControlView& control : view_model.controls.controls) {
    if (!control.visible) {
      continue;
    }
    if (control.slot == Slot::kProgress) {
      layout.controls.push_back(PlaceControl(
          control, Rect{pad, seek_y, width - (2 * pad), seek_height}, style,
          rtl));
    } else if (control.slot == Slot::kLeading) {
      leading.push_back(Item{.control = &control,
                             .width = ControlWidth(control, input, style)});
    } else {
      trailing.push_back(Item{.control = &control, .width = style.target});
    }
  }
  const bool has_clock = std::ranges::any_of(
      view_model.controls.controls, [](const ControlView& control) {
        return control.visible && control.slot == Slot::kProgress;
      });
  const std::string clock =
      ClockText(view_model.seek_bar, 0, *input.catalogue, true);
  const float clock_width =
      input.shaper->Shape(clock, TextDirection::kLeftToRight).advance *
      style.font_body;
  if (has_clock) {
    leading.push_back(Item{.control = nullptr, .width = clock_width});
  }

  const float gap = style.tight;
  const float trailing_width = Total(trailing, gap);
  const float trailing_x = width - pad - trailing_width;
  const float budget = trailing_x - gap - pad;
  const auto drop_first = [&](auto predicate) {
    const auto found = std::ranges::find_if(leading, predicate);
    if (found != leading.end()) {
      leading.erase(found);
    }
  };
  if (Total(leading, gap) > budget) {
    drop_first([](const Item& item) {
      return item.control != nullptr &&
             item.control->kind == ControlKind::kSlider;
    });
  }
  if (Total(leading, gap) > budget) {
    drop_first([](const Item& item) { return item.control == nullptr; });
  }
  while (!leading.empty() && Total(leading, gap) > budget) {
    leading.pop_back();
  }

  float cursor = pad;
  for (const Item& item : leading) {
    const Rect hit{layout.band.FromStart(cursor, item.width, rtl), row_y,
                   item.width, style.target};
    if (item.control != nullptr) {
      layout.controls.push_back(
          PlaceAny(*item.control, hit, input, style, metrics));
    } else {
      layout.time_box = hit;
      layout.time_font_size = style.font_body;
      layout.time_baseline =
          BaselineIn(metrics, style.font_body, row_y, style.target);
    }
    cursor += item.width + gap;
  }
  cursor = trailing_x;
  for (const Item& item : trailing) {
    layout.controls.push_back(
        PlaceControl(*item.control,
                     Rect{layout.band.FromStart(cursor, item.width, rtl), row_y,
                          item.width, style.target},
                     style, rtl));
    cursor += item.width + gap;
  }

  PlaceContentElements(layout, input, style, band_height);
  layout.menu = PlaceMenu(input, layout);
  return layout;
}

}
