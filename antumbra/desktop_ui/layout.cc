#include "lux/desktop_ui/layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "lux/desktop_ui/volume_popup_style.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/theme/layout.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlKind;
using umbra::ui::ControlView;
using umbra::ui::Slot;
using umbra::ui::ViewportControls;

constexpr float kVolumeSliderTargets = 3;
constexpr float kProgressTargets = 3;

struct BarLimits {
  float gap = 0;
  float button_gap = 0;
  float side = 0;
  float bottom = 0;
  float text = 0;
};

constexpr BarLimits kPortraitBar{
    .gap = 12, .button_gap = 16, .side = 16, .bottom = 18, .text = 0};
constexpr BarLimits kCompactBar{
    .gap = 14, .button_gap = 16, .side = 18, .bottom = 14, .text = 13};
constexpr BarLimits kSmallBar{
    .gap = 11, .button_gap = 14, .side = 12, .bottom = 10, .text = 12};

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
    placed.knob_diameter = style.medium;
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

bool ShowsLabel(ControlId id, float width) {
  return id == ControlId::kLive ||
         (id == ControlId::kAdLearnMore && width >= kCompactPlayerWidth);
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
  if (ShowsLabel(control.id, input.viewport.width)) {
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
  if (!ShowsLabel(control.id, input.viewport.width)) {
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

bool ShowsAdPosition(const umbra::ui::ModesSection& modes, float width) {
  return modes.ad_show_pod_position && modes.ad_pod_size > 0 &&
         width >= kNarrowPlayerWidth;
}

bool ShowsAdCountdown(const umbra::ui::ModesSection& modes) {
  return modes.ad_show_countdown &&
         modes.ad_skip == umbra::ui::AdSkip::kWaiting &&
         modes.ad_countdown_seconds > 0;
}

void PlaceAdElements(Layout& layout, const LayoutInput& input,
                     const FontMetrics& metrics, const Rect& status,
                     float font_size) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.ad_active) {
    return;
  }
  const float width = input.viewport.width;
  const float baseline =
      BaselineIn(metrics, font_size, status.y, status.height);
  layout.provider_reserved = Rect{0, 0, width, layout.band.y};
  if (ShowsAdPosition(modes, width)) {
    const std::string text = input.catalogue->Resolve(
        width < kCompactPlayerWidth ? "ad.pod_position_compact"
                                    : "ad.pod_position",
        {umbra::ui::TextArg{
             .name = "index",
             .value = static_cast<std::int64_t>(modes.ad_pod_index)},
         umbra::ui::TextArg{
             .name = "count",
             .value = static_cast<std::int64_t>(modes.ad_pod_size)}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, font_size);
    block.origin =
        Point{status.FromStart(0, block.shaped.advance * block.font_size,
                               modes.control_bar_rtl),
              baseline};
    layout.ad_position = std::move(block);
  }
  if (ShowsAdCountdown(modes)) {
    const std::string text = input.catalogue->Resolve(
        width < kMinimalPlayerWidth ? "ad.countdown_compact" : "ad.countdown",
        {umbra::ui::TextArg{.name = "seconds",
                            .value = modes.ad_countdown_seconds}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, font_size);
    const float text_width = block.shaped.advance * font_size;
    block.origin = Point{
        status.FromStart(0, text_width, !modes.control_bar_rtl), baseline};
    layout.ad_countdown = std::move(block);
  }
}

float ThemedSpinnerSide(const LayoutInput& input) {
  const auto size =
      static_cast<float>(input.view_model->layout.spinner_size_px);
  const auto [width, height] = input.viewport;
  const float scale = input.view_model->modes.layout == umbra::ui::Layout::kTv
                          ? kTvControlScale
                          : 1.0F;
  const float across = width / scale;
  if (height > width || across >= kSmallSpinnerWidth) {
    return size * scale;
  }
  return scale * std::min(size, across < kSmallestSpinnerWidth
                                    ? kSmallestSpinner
                                    : kSmallSpinner);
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
    spinner.side = ThemedSpinnerSide(input);
    spinner.themed = spinner.side > 0;
    if (!spinner.themed) {
      spinner.side = style.target;
    }
    spinner.radius = spinner.side / 2;
    spinner.dot = style.small;
    layout.spinner = spinner;
  }
}

void ReserveDigits(std::string& text) {
  for (char& character : text) {
    if (character >= '0' && character <= '9') {
      character = '0';
    }
  }
}

std::string ElapsedOnlyText(bool primary, std::int64_t position_us,
                            std::int64_t duration, bool with_hours,
                            bool reserve) {
  if (!primary) {
    return {};
  }
  std::string text = FormatClock(reserve ? duration : position_us, with_hours);
  if (reserve) {
    ReserveDigits(text);
  }
  return text;
}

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
    ReserveDigits(text);
  }
  return catalogue.Resolve(
      "time.behind_live",
      {umbra::ui::TextArg{.name = "clock", .value = std::move(text)}});
}

enum class ElementKind { kControl, kSeek, kTime, kSpace };

struct Element {
  ElementKind kind = ElementKind::kSpace;
  const ControlView* control = nullptr;
  TimeSide side = TimeSide::kPrimary;
  float width = 0;
};

struct RowPlan {
  bool styled = false;
  std::vector<Element> start;
  std::optional<Element> flex;
  std::vector<Element> end;
  bool split = false;
  bool ad_status = false;
};

struct RegionPlan {
  std::vector<RowPlan> rows;
  std::string surface;
  bool styled = false;
};

bool IsButton(const Element& element) {
  return element.kind == ElementKind::kControl;
}

std::string_view SeparatorMark(umbra::ui::TimeSeparator separator) {
  switch (separator) {
    case umbra::ui::TimeSeparator::kSlash:
      return "/";
    case umbra::ui::TimeSeparator::kBar:
      return "|";
    case umbra::ui::TimeSeparator::kDot:
      return "\u00b7";
  }
  return "/";
}

bool HoldsContent(const umbra::ui::LayoutRowView& row) {
  return std::ranges::any_of(row.items, [](const auto& item) {
    return item.kind != umbra::theme::LayoutItemKind::kSpacer &&
           item.kind != umbra::theme::LayoutItemKind::kTitle;
  });
}

umbra::ui::LayoutItemView Item(umbra::theme::LayoutItemKind kind, bool grow) {
  return umbra::ui::LayoutItemView{
      .kind = kind, .slot = {}, .grow = grow, .controls = {}};
}

Element ControlElement(ElementKind kind, const ControlView* control,
                       float width) {
  return Element{.kind = kind,
                 .control = control,
                 .side = TimeSide::kPrimary,
                 .width = width};
}

std::vector<umbra::ui::LayoutRegionView> TwoRows(
    const std::vector<ControlView>& controls) {
  using umbra::theme::LayoutItemKind;
  using umbra::ui::LayoutItemView;
  LayoutItemView progress = Item(LayoutItemKind::kProgress, true);
  LayoutItemView leading = Item(LayoutItemKind::kSlot, false);
  LayoutItemView trailing = Item(LayoutItemKind::kSlot, false);
  for (const ControlView& control : controls) {
    LayoutItemView* item = &trailing;
    if (control.slot == Slot::kProgress) {
      item = &progress;
    } else if (control.slot == Slot::kLeading) {
      item = &leading;
    }
    item->controls.push_back(control.id);
  }
  return {umbra::ui::LayoutRegionView{
      .name = "bottom",
      .surface = "band",
      .rows = {
          umbra::ui::LayoutRowView{.items = {std::move(progress)}},
          umbra::ui::LayoutRowView{
              .items = {
                  std::move(leading), Item(LayoutItemKind::kTimePrimary, false),
                  Item(LayoutItemKind::kSpacer, true), std::move(trailing)}}}}};
}

class Packer {
 public:
  explicit Packer(const LayoutInput& input, bool inline_volume = false)
      : input_(&input),
        style_(input.style),
        view_model_(input.view_model),
        metrics_(input.shaper->Metrics()),
        rtl_(input.view_model->modes.control_bar_rtl),
        inline_volume_(inline_volume) {
    const auto& spacing = view_model_->layout.spacing;
    if (view_model_->layout.active && spacing.has_value() &&
        !view_model_->modes.ad_active) {
      const auto holds_rows = [&](std::string_view name) {
        return std::ranges::any_of(
            view_model_->layout.regions, [name](const auto& region) {
              return region.name == name && !region.rows.empty();
            });
      };
      const auto& modes = view_model_->modes;
      edge_overlay_ = holds_rows("bottom") && holds_rows("edge");
      spacing_ = BarSpacingFor(
          *spacing,
          BarConditions{.viewport = input.viewport,
                        .target = style_->target,
                        .touch = input.volume_touch ||
                                 modes.layout == umbra::ui::Layout::kMobile,
                        .tv = modes.layout == umbra::ui::Layout::kTv,
                        .fullscreen = modes.presentation ==
                                      umbra::ui::PresentationMode::kFullscreen,
                        .edge = edge_overlay_,
                        .glass = view_model_->layout.glass});
    }
  }

  Layout Run() {
    layout_.viewport = input_->viewport;
    const float width = ContentWidth();
    layout_.viewport_controls = ViewportControlsFor(width);
    if (layout_.viewport_controls == ViewportControls::kMinimal) {
      PlaceMinimal();
      PlaceContentElements(layout_, *input_, *style_, layout_.band.height);
      layout_.menu = PlaceMenu(*input_, layout_);
      return std::move(layout_);
    }
    layout_.elapsed_time_only = width < kSmallPlayerWidth;
    const auto& progress = view_model_->progress;
    layout_.resting_seek_visible =
        progress.visible && progress.idle == umbra::ui::IdleMode::kProgress &&
        (progress.awake || progress.rest != umbra::ui::ProgressRest::kHidden);
    const std::vector<umbra::ui::LayoutRegionView> regions =
        view_model_->layout.active ? view_model_->layout.regions
                                   : TwoRows(view_model_->controls.controls);
    has_clock_ =
        width >= kNarrowPlayerWidth &&
        std::ranges::any_of(
            view_model_->controls.controls, [](const ControlView& control) {
              return control.visible && control.id == ControlId::kSeekBar;
            });
    layout_.combined_time =
        !HasItem(regions, umbra::theme::LayoutItemKind::kTimePrimary) ||
        !HasItem(regions, umbra::theme::LayoutItemKind::kTimeSecondary);
    const std::string_view mark =
        SeparatorMark(view_model_->progress.time_separator);
    layout_.time_separator =
        spacing_.has_value() ? std::string(mark) : absl::StrCat(" ", mark, " ");
    layout_.time_separator_margin =
        spacing_.has_value() ? kTimeSeparatorMargin * spacing_->scale : 0;
    RegionPlan top = Plan(regions, "top");
    RegionPlan centre = Plan(regions, "centre");
    RegionPlan bottom = Plan(regions, "bottom");
    RegionPlan edge = Plan(regions, "edge");
    PlaceAdBand(bottom.rows.empty() && !edge.rows.empty() ? edge : bottom);
    for (RegionPlan* region : {&top, &centre, &bottom, &edge}) {
      Wrap(*region);
    }
    if (!CentreFits(top, centre, bottom, edge)) {
      FoldIntoBottom(centre, bottom);
    }
    PlaceRegions(top, centre, bottom, edge);
    PlaceContentElements(layout_, *input_, *style_, layout_.band.height);
    layout_.menu = PlaceMenu(*input_, layout_);
    layout_.centre_play = PlaceCentrePlay();
    if (!inline_volume_ && !PlaceVolume()) {
      return Packer(*input_, true).Run();
    }
    return std::move(layout_);
  }

 private:
  [[nodiscard]] float ContentWidth() const {
    return view_model_->modes.ad_active
               ? static_cast<float>(kCompactPlayerWidth)
               : input_->viewport.width;
  }

  void PlaceMinimal() {
    const auto [width, height] = input_->viewport;
    if (const ControlView* play = Visible(ControlId::kPlayPause)) {
      const float target =
          std::max(style_->target, static_cast<float>(kMinimalPlaySize));
      const Rect hit{(width - target) / 2,
                     (height * kMinimalPlayCentreRatio) - (target / 2), target,
                     target};
      ControlLayout placed = PlaceControl(*play, hit, *style_, rtl_);
      const float icon_half = static_cast<float>(kMinimalPlayIconSize) / 2.0F;
      placed.icon = Rect{hit.Centre().x - icon_half, hit.Centre().y - icon_half,
                         kMinimalPlayIconSize, kMinimalPlayIconSize};
      placed.region = "centre";
      layout_.controls.push_back(std::move(placed));
    }
    if (const ControlView* fullscreen = Visible(ControlId::kFullscreen)) {
      const float target = style_->target;
      const Rect hit{
          rtl_ ? kMinimalBarInset : width - kMinimalBarInset - target,
          height - kMinimalBarBottom - target, target, target};
      ControlLayout placed = PlaceControl(*fullscreen, hit, *style_, rtl_);
      placed.region = "bottom";
      layout_.controls.push_back(std::move(placed));
      layout_.band = Rect{0, hit.y, width, height - hit.y};
    }
    if (view_model_->progress.visible ||
        Visible(ControlId::kSeekBar) != nullptr) {
      layout_.minimal_track =
          Rect{0, height - kMinimalTrackHeight, width, kMinimalTrackHeight};
    }
  }

  static bool HasItem(const std::vector<umbra::ui::LayoutRegionView>& regions,
                      umbra::theme::LayoutItemKind kind) {
    return std::ranges::any_of(regions, [kind](const auto& region) {
      return std::ranges::any_of(region.rows, [kind](const auto& row) {
        return std::ranges::any_of(
            row.items, [kind](const auto& item) { return item.kind == kind; });
      });
    });
  }

  [[nodiscard]] const ControlView* Visible(ControlId id) const {
    const ControlView* control =
        umbra::ui::FindControl(view_model_->controls.controls, id);
    return control != nullptr && control->visible ? control : nullptr;
  }

  [[nodiscard]] const ControlView* Placed(ControlId id) const {
    if (!umbra::ui::AllowsViewportControl(layout_.viewport_controls, id) ||
        (id == ControlId::kVolume &&
         (view_model_->modes.layout == umbra::ui::Layout::kTv ||
          (!inline_volume_ && !view_model_->modes.ad_active &&
           Visible(ControlId::kMute) != nullptr)))) {
      return nullptr;
    }
    if (id == ControlId::kSeekBar && view_model_->progress.visible) {
      return umbra::ui::FindControl(view_model_->controls.controls, id);
    }
    return Visible(id);
  }

  [[nodiscard]] std::optional<CentrePlayLayout> PlaceCentrePlay() const {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    const umbra::ui::CentrePlay kind = view_model_->layout.centre_play;
    const ControlView* play = Visible(ControlId::kPlayPause);
    if (kind == umbra::ui::CentrePlay::kNone || !view_model_->layout.active ||
        play == nullptr || !play->enabled || modes.ad_active || modes.spinner ||
        modes.suspended || layout_.error.has_value() ||
        layout_.menu.has_value() ||
        modes.phase == umbra::ui::PlaybackPhase::kEnded ||
        modes.phase == umbra::ui::PlaybackPhase::kError ||
        modes.phase == umbra::ui::PlaybackPhase::kLoading) {
      return std::nullopt;
    }
    const bool tv = modes.layout == umbra::ui::Layout::kTv;
    const float scale = tv ? kTvControlScale : 1.0F;
    const auto [width, height] = input_->viewport;
    const auto* const narrow = std::ranges::find_if(
        kNarrowCentrePlay,
        [across = width / scale](const CentrePlayTier& tier) {
          return across < tier.below;
        });
    const bool wide = narrow == kNarrowCentrePlay.end();
    const CentrePlayTier& tier = wide ? kWideCentrePlay : *narrow;
    if (tier.box <= 0) {
      return std::nullopt;
    }
    const bool bare = kind == umbra::ui::CentrePlay::kBare;
    float icon = bare ? tier.bare_icon : tier.disc_icon;
    if (bare && wide &&
        std::ranges::any_of(
            view_model_->layout.regions,
            [](const auto& region) { return region.name == "edge"; })) {
      icon = kEdgeCentrePlayIcon;
    }
    const Point centre{width / 2, height * tier.centre};
    const auto square = [centre](float side) {
      return Rect{centre.x - (side / 2), centre.y - (side / 2), side, side};
    };
    const IconId icon_id = IconFromToken(play->icon_token);
    const bool touch = input_->volume_touch;
    const bool scrubbing = view_model_->seek_bar.scrub.has_value();
    const bool shown = touch ? !scrubbing : icon_id == IconId::kPlay;
    return CentrePlayLayout{.box = square(tier.box * scale),
                            .icon = square(icon * scale),
                            .icon_id = icon_id,
                            .kind = kind,
                            .shown = shown,
                            .pressable = shown && !tv && modes.chrome_visible};
  }

  [[nodiscard]] bool VolumeFitsBeside(const Rect& popup,
                                      const Rect& viewport) const {
    return popup.x >= viewport.x && popup.Right() <= viewport.Right() &&
           popup.y >= viewport.y && popup.Bottom() <= viewport.Bottom() &&
           !layout_.IntersectsProviderReserved(popup) &&
           (!layout_.time_box.has_value() ||
            layout_.time_box->Intersected(popup).Empty()) &&
           (!layout_.secondary_time_box.has_value() ||
            layout_.secondary_time_box->Intersected(popup).Empty()) &&
           std::ranges::none_of(
               layout_.controls, [&popup](const ControlLayout& control) {
                 return !control.hit.Intersected(popup).Empty();
               });
  }

  [[nodiscard]] Rect VerticalVolumeTarget(const Rect& button,
                                          const Rect& viewport,
                                          const VolumeGeometry& geometry,
                                          float target_width) const {
    const float left = std::clamp(button.Centre().x - target_width / 2, 0.0F,
                                  viewport.width - target_width);
    const float above = button.y - geometry.up_gap;
    const float below = button.Bottom() + geometry.up_gap;
    float top = viewport.y;
    float bottom = viewport.Bottom();
    for (const ControlLayout& control : layout_.controls) {
      const Rect& hit = control.hit;
      if (control.id == ControlId::kMute || control.id == ControlId::kSeekBar ||
          hit.Right() <= left || hit.x >= left + target_width) {
        continue;
      }
      if (hit.y < button.y) {
        top = std::max(top, hit.Bottom());
      }
      if (hit.Bottom() > button.Bottom()) {
        bottom = std::min(bottom, hit.y);
      }
    }
    const float upper_room = above - top;
    const float lower_room = bottom - below;
    const bool goes_down = upper_room < target_width && lower_room > upper_room;
    const float height = std::clamp(goes_down ? lower_room : upper_room, 0.0F,
                                    geometry.up_height);
    return Rect{left, goes_down ? below : above - height, target_width, height};
  }

  struct VolumePlacement {
    Rect body;
    Rect hit;
    bool vertical;
  };

  [[nodiscard]] VolumePlacement MeasureVolume(
      const Rect& button, const VolumeGeometry& geometry) const {
    const Rect viewport{0, 0, input_->viewport.width, input_->viewport.height};
    const Point centre = button.Centre();
    const Rect side{rtl_ ? button.Right() + geometry.side_gap
                         : button.x - geometry.side_gap - geometry.side_length,
                    centre.y - (geometry.side_height / 2), geometry.side_length,
                    geometry.side_height};
    const float side_target_height =
        std::max(side.height, std::min(style_->target, viewport.height));
    const Rect side_target{side.x, centre.y - (side_target_height / 2),
                           side.width, side_target_height};
    const bool vertical = !VolumeFitsBeside(side_target, viewport);
    const float width = std::min(geometry.up_width, viewport.width);
    const float target_width =
        std::max(width, std::min(style_->target, viewport.width));
    const Rect hit = vertical ? VerticalVolumeTarget(button, viewport, geometry,
                                                     target_width)
                              : side_target;
    const Rect body = vertical ? Rect{std::clamp(centre.x - width / 2, 0.0F,
                                                 viewport.width - width),
                                      hit.y, width, hit.height}
                               : side;
    return VolumePlacement{.body = body, .hit = hit, .vertical = vertical};
  }

  [[nodiscard]] bool UsableVolumeTarget(const Rect& hit) const {
    return hit.height >= std::min(style_->target, input_->viewport.height) &&
           !layout_.IntersectsProviderReserved(hit);
  }

  bool PlaceVolume() {
    const ControlLayout* mute = layout_.Find(ControlId::kMute);
    const ControlView* volume = Visible(ControlId::kVolume);
    if (view_model_->modes.ad_active || mute == nullptr || volume == nullptr ||
        view_model_->modes.layout == umbra::ui::Layout::kTv) {
      return true;
    }
    const VolumeGeometry& geometry =
        input_->volume_touch ? kTouchVolume : kMouseVolume;
    const Rect button = mute->hit;
    const VolumePlacement mouse = MeasureVolume(button, kMouseVolume);
    const VolumePlacement touch = MeasureVolume(button, kTouchVolume);
    if (!UsableVolumeTarget(mouse.hit) || !UsableVolumeTarget(touch.hit)) {
      return false;
    }
    if (view_model_->menu.open) {
      return true;
    }
    const auto& [body, hit, vertical] = input_->volume_touch ? touch : mouse;
    layout_.volume_available = true;
    layout_.volume_body = body;
    ControlLayout placed = PlaceControl(*volume, hit, *style_, rtl_);
    placed.vertical = vertical;
    const bool knobless =
        view_model_->progress.knob == umbra::ui::ProgressKnob::kNever;
    placed.knob_diameter = knobless ? 0 : geometry.knob;
    const float thickness = knobless ? kVolumeKnoblessTrack : kVolumeTrack;
    if (vertical) {
      const float inset =
          std::min(kVolumeUpInset, body.height * kVolumeShortInsetRatio);
      placed.track = Rect{body.Centre().x - (thickness / 2), body.y + inset,
                          thickness, body.height - (2 * inset)};
    } else {
      const float inset = kVolumeSideInset;
      placed.track = Rect{body.x + inset, body.Centre().y - (thickness / 2),
                          body.width - (2 * inset), thickness};
    }
    if (!input_->volume_open) {
      layout_.closed_volume = std::move(placed);
      return true;
    }
    layout_.volume_hover = hit.United(button);
    layout_.controls.push_back(std::move(placed));
    return true;
  }

  [[nodiscard]] float ClockWidth(TimeSide side) const {
    const std::string text =
        TimeText(view_model_->seek_bar, view_model_->progress.time_mode, side,
                 layout_.combined_time, 0, *input_->catalogue, true,
                 layout_.elapsed_time_only, layout_.time_separator);
    if (text.empty()) {
      return 0;
    }
    const float margins = text.find(layout_.time_separator) == std::string::npos
                              ? 0
                              : 2 * layout_.time_separator_margin;
    return (input_->shaper->ShapeClock(text).advance * TimeFont()) + margins;
  }

  [[nodiscard]] float TimeFont() const {
    return spacing_.has_value() && spacing_->text.has_value()
               ? std::min(style_->font_body, *spacing_->text)
               : style_->font_body;
  }

  [[nodiscard]] static bool InStyledRegion(std::string_view name) {
    return name == "bottom" || name == "edge";
  }

  [[nodiscard]] float GapBetween(const Element& first, const Element& second,
                                 bool styled) const {
    if (!styled) {
      return style_->tight;
    }
    return IsButton(first) && IsButton(second) ? spacing_->button_gap
                                               : spacing_->gap;
  }

  [[nodiscard]] float RowGap(bool styled) const {
    return styled ? spacing_->gap : style_->tight;
  }

  [[nodiscard]] float Total(const std::vector<Element>& elements,
                            bool styled) const {
    float total = 0;
    for (std::size_t index = 0; index < elements.size(); ++index) {
      total += elements[index].width;
      if (index > 0) {
        total += GapBetween(elements[index - 1], elements[index], styled);
      }
    }
    return total;
  }

  [[nodiscard]] float RowHeight(const RowPlan& row) const {
    if (row.ad_status && UsesSmallAdBand()) {
      return LineHeight(metrics_, AdStatusFontSize());
    }
    if (!row.styled) {
      return style_->target;
    }
    const auto holds = [&row](ElementKind kind) {
      const auto is = [kind](const Element& element) {
        return element.kind == kind;
      };
      return std::ranges::any_of(row.start, is) ||
             std::ranges::any_of(row.end, is) ||
             (row.flex.has_value() && is(*row.flex));
    };
    if (holds(ElementKind::kControl)) {
      return spacing_->box;
    }
    if (holds(ElementKind::kTime)) {
      return TimeFont() * kTimeLineHeight;
    }
    const auto& progress = view_model_->progress.style;
    return progress.has_value()
               ? static_cast<float>(progress->rest_height_px) * spacing_->scale
               : style_->tight;
  }

  [[nodiscard]] std::vector<Element> Elements(
      const umbra::ui::LayoutItemView& item, bool styled) const {
    using umbra::theme::LayoutItemKind;
    std::vector<Element> elements;
    switch (item.kind) {
      case LayoutItemKind::kProgress:
      case LayoutItemKind::kSlot:
        for (const ControlId id : item.controls) {
          const ControlView* control = Placed(id);
          if (control == nullptr) {
            continue;
          }
          const bool seek = id == ControlId::kSeekBar;
          elements.push_back(ControlElement(
              seek ? ElementKind::kSeek : ElementKind::kControl, control,
              seek ? style_->target * kProgressTargets
                   : (styled && control->kind != ControlKind::kSlider &&
                              !ShowsLabel(id, input_->viewport.width)
                          ? spacing_->box
                          : ControlWidth(*control, *input_, *style_))));
        }
        break;
      case LayoutItemKind::kTimePrimary:
      case LayoutItemKind::kTimeSecondary: {
        const TimeSide side =
            layout_.combined_time || item.kind == LayoutItemKind::kTimePrimary
                ? TimeSide::kPrimary
                : TimeSide::kSecondary;
        const float width = has_clock_ ? ClockWidth(side) : 0.0F;
        if (width > 0) {
          elements.push_back(Element{.kind = ElementKind::kTime,
                                     .control = nullptr,
                                     .side = side,
                                     .width = width});
        }
        break;
      }
      case LayoutItemKind::kSpacer:
        if (!item.grow) {
          elements.push_back(
              ControlElement(ElementKind::kSpace, nullptr, style_->small));
        }
        break;
      case LayoutItemKind::kTitle:
        break;
    }
    return elements;
  }

  [[nodiscard]] RowPlan PlanRow(const umbra::ui::LayoutRowView& row,
                                bool styled) const {
    using umbra::theme::LayoutItemKind;
    const bool grows = std::ranges::any_of(
        row.items, [](const auto& item) { return item.grow; });
    RowPlan plan;
    plan.styled = styled;
    for (const umbra::ui::LayoutItemView& item : row.items) {
      std::vector<Element> elements = Elements(item, styled);
      const bool flexes =
          !plan.split &&
          (grows ? item.grow : item.kind == LayoutItemKind::kProgress);
      std::vector<Element>& side = plan.split ? plan.end : plan.start;
      if (!flexes) {
        side.insert(side.end(), elements.begin(), elements.end());
        continue;
      }
      plan.split = true;
      if (item.kind == LayoutItemKind::kProgress && !elements.empty()) {
        plan.flex = elements.front();
      } else if (item.kind == LayoutItemKind::kSlot) {
        plan.start.insert(plan.start.end(), elements.begin(), elements.end());
      } else {
        plan.end.insert(plan.end.end(), elements.begin(), elements.end());
      }
    }
    return plan;
  }

  [[nodiscard]] RegionPlan Plan(
      const std::vector<umbra::ui::LayoutRegionView>& regions,
      std::string_view name) const {
    RegionPlan plan;
    plan.styled = spacing_.has_value() && InStyledRegion(name);
    for (const umbra::ui::LayoutRegionView& region : regions) {
      if (region.name != name) {
        continue;
      }
      plan.surface = region.surface;
      for (const umbra::ui::LayoutRowView& row : region.rows) {
        if (HoldsContent(row)) {
          plan.rows.push_back(PlanRow(row, plan.styled));
        }
      }
    }
    return plan;
  }

  void PlaceAdBand(RegionPlan& region) const {
    for (const ControlId id : view_model_->layout.ad_band) {
      const ControlView* control = Visible(id);
      if (control == nullptr) {
        continue;
      }
      if (region.rows.empty()) {
        RowPlan row;
        row.split = true;
        region.rows.push_back(std::move(row));
      }
      std::vector<Element>& side = id == ControlId::kSkipAd
                                       ? region.rows.back().end
                                       : region.rows.back().start;
      side.push_back(ControlElement(ElementKind::kControl, control,
                                    ControlWidth(*control, *input_, *style_)));
    }
    ReserveAdStatusRow(region);
  }

  void ReserveAdStatusRow(RegionPlan& region) const {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    if (!modes.ad_active) {
      return;
    }
    std::erase_if(region.rows, [](const RowPlan& row) {
      return row.start.empty() && row.end.empty() && !row.flex.has_value();
    });
    if (ShowsAdCountdown(modes) ||
        ShowsAdPosition(modes, input_->viewport.width)) {
      RowPlan status;
      status.ad_status = true;
      region.rows.insert(region.rows.begin(), std::move(status));
    }
  }

  [[nodiscard]] bool UsesSmallAdBand() const {
    return view_model_->modes.ad_active &&
           input_->viewport.width < kSmallPlayerWidth;
  }

  [[nodiscard]] float AdStatusFontSize() const {
    return UsesSmallAdBand() ? kSmallAdFontSize : style_->font_body;
  }

  [[nodiscard]] float RowInset() const {
    if (view_model_->modes.ad_active &&
        input_->viewport.width < kMinimalPlayerWidth) {
      return std::min(style_->medium, static_cast<float>(kMinimalBarInset));
    }
    return UsesSmallAdBand()
               ? std::min(style_->medium, static_cast<float>(kSmallAdInset))
               : style_->medium;
  }

  [[nodiscard]] float BandPadding() const {
    if (view_model_->modes.ad_active &&
        input_->viewport.width < kMinimalPlayerWidth) {
      return std::min(style_->small, static_cast<float>(kMinimalAdPadding));
    }
    return UsesSmallAdBand()
               ? std::min(style_->small, static_cast<float>(kSmallAdPadding))
               : style_->small;
  }

  [[nodiscard]] float RowsHeight(const RegionPlan& region) const {
    float height = 0;
    for (const RowPlan& row : region.rows) {
      height += RowHeight(row);
    }
    if (region.styled && region.rows.size() > 1) {
      height += spacing_->row_gap * static_cast<float>(region.rows.size() - 1);
    }
    return height;
  }

  [[nodiscard]] float TopPad(const RegionPlan& region, float pad) const {
    if (!region.styled) {
      return pad;
    }
    const auto surface = style_->surfaces.find(region.surface);
    return surface != style_->surfaces.end() &&
                   surface->second.kind == umbra::theme::SurfaceKind::kGlass
               ? spacing_->glass_top
               : 0;
  }

  [[nodiscard]] float PaddedHeight(const RegionPlan& region, float pad) const {
    return region.rows.empty() ? 0.0F
                               : TopPad(region, pad) + RowsHeight(region) +
                                     (region.styled ? spacing_->bottom : pad);
  }

  void AddSurface(const RegionPlan& region, Rect area, std::string_view name) {
    float radius = 0;
    if (region.styled && name == "bottom" && !area.Empty()) {
      area.x += spacing_->glass_side;
      area.width -= 2 * spacing_->glass_side;
      area.height -= spacing_->glass_bottom;
      radius = spacing_->glass_radius;
    }
    if (!region.surface.empty() && !area.Empty()) {
      layout_.surfaces.push_back(SurfaceArea{.area = area,
                                             .surface = region.surface,
                                             .region = name,
                                             .radius = radius});
    }
  }

  void PlaceRows(const RegionPlan& region, float top, bool centred, bool flush,
                 std::string_view name) {
    region_ = name;
    for (const RowPlan& row : region.rows) {
      if (!row.ad_status) {
        PlaceRow(row, top, centred, flush);
      }
      top += RowHeight(row) + (region.styled ? spacing_->row_gap : 0);
    }
  }

  [[nodiscard]] bool CentreFits(const RegionPlan& top, const RegionPlan& centre,
                                const RegionPlan& bottom,
                                const RegionPlan& edge) const {
    if (centre.rows.empty()) {
      return true;
    }
    const float above =
        top.rows.empty() ? 0.0F : style_->small + RowsHeight(top);
    const float below =
        (edge_overlay_ ? 0 : RowsHeight(edge)) +
        (bottom.rows.empty()
             ? 0.0F
             : RowsHeight(bottom) +
                   (bottom.styled ? spacing_->bottom : BandPadding()));
    const float gap = (input_->viewport.height - RowsHeight(centre)) / 2;
    return gap >= std::max(above, below);
  }

  void FoldIntoBottom(RegionPlan& centre, RegionPlan& bottom) const {
    auto row = std::ranges::find_if(bottom.rows, [](const RowPlan& plan) {
      return !plan.start.empty() || !plan.end.empty();
    });
    if (row == bottom.rows.end()) {
      RowPlan added;
      added.split = true;
      added.styled = bottom.styled;
      row = bottom.rows.insert(bottom.rows.end(), std::move(added));
    }
    std::vector<Element> moved;
    for (const RowPlan& plan : centre.rows) {
      moved.insert(moved.end(), plan.start.begin(), plan.start.end());
      if (plan.flex.has_value()) {
        moved.push_back(*plan.flex);
      }
      moved.insert(moved.end(), plan.end.begin(), plan.end.end());
    }
    row->start.insert(row->start.begin(), moved.begin(), moved.end());
    centre.rows.clear();
    Wrap(bottom);
  }

  void PlaceRegions(const RegionPlan& top, const RegionPlan& centre,
                    const RegionPlan& bottom, const RegionPlan& edge) {
    const float width = input_->viewport.width;
    const float height = input_->viewport.height;
    const float edge_height = edge_overlay_ ? 0 : RowsHeight(edge);
    const float padding = BandPadding();
    const float bottom_height = PaddedHeight(bottom, padding);
    const float bottom_pad = TopPad(bottom, padding);
    const float bottom_y =
        std::max(height - edge_height - bottom_height, -bottom_pad);
    layout_.band = Rect{0, bottom_y, width, bottom_height + edge_height};
    const float inset = RowInset();
    const float status_y = bottom_y + (bottom.rows.empty() ? 0 : padding);
    RowPlan status;
    status.ad_status = true;
    PlaceAdElements(
        layout_, *input_, metrics_,
        Rect{inset, status_y, width - (2 * inset), RowHeight(status)},
        AdStatusFontSize());
    const Rect top_area{0, 0, width, PaddedHeight(top, style_->small)};
    const float centre_height = RowsHeight(centre);
    const Rect centre_area{0, (height - centre_height) / 2, width,
                           centre_height};
    AddSurface(top, top_area, "top");
    AddSurface(centre, centre_area, "centre");
    AddSurface(bottom, Rect{0, bottom_y, width, bottom_height}, "bottom");
    AddSurface(edge, Rect{0, height - edge_height, width, edge_height}, "edge");
    if (view_model_->modes.ad_active && bottom.surface.empty() &&
        edge.surface.empty() && !layout_.band.Empty()) {
      layout_.surfaces.push_back(
          SurfaceArea{.area = layout_.band, .surface = {}, .region = "bottom"});
    }
    for (const Rect& area : {top_area, centre_area}) {
      if (!area.Empty()) {
        layout_.areas.push_back(area);
      }
    }
    PlaceRows(top, style_->small, false, false, "top");
    PlaceRows(centre, centre_area.y, true, false, "centre");
    PlaceRows(bottom, bottom_y + bottom_pad, false, false, "bottom");
    PlaceRows(edge, height - RowsHeight(edge), false, true, "edge");
    if (spacing_.has_value()) {
      AddSeekArea();
    }
  }

  void AddSeekArea() {
    const auto seek = std::ranges::find(layout_.controls, ControlId::kSeekBar,
                                        &ControlLayout::id);
    if (seek != layout_.controls.end()) {
      layout_.areas.push_back(seek->hit);
    }
  }

  [[nodiscard]] float RowWidth(const RowPlan& row) const {
    const float gap = RowGap(row.styled);
    float width = Total(row.start, row.styled);
    if (!row.end.empty()) {
      width += Total(row.end, row.styled) + gap;
    }
    if (row.flex.has_value()) {
      width += row.flex->width + gap;
    }
    return width;
  }

  [[nodiscard]] bool Shrink(RowPlan& row, float budget) const {
    RowPlan narrowed = row;
    float excess = RowWidth(narrowed) - budget;
    for (std::vector<Element>* side : {&narrowed.start, &narrowed.end}) {
      for (Element& element : *side) {
        if (excess > 0 && element.control != nullptr &&
            element.control->kind == ControlKind::kSlider) {
          const float cut = std::min(excess, element.width - style_->target);
          element.width -= cut;
          excess -= cut;
        }
      }
    }
    if (excess > 0) {
      return false;
    }
    row = std::move(narrowed);
    return true;
  }

  void WrapControls(const RowPlan& row, float budget,
                    std::vector<RowPlan>& lines) const {
    RowPlan line;
    line.split = row.split;
    line.styled = row.styled;
    const auto add = [&](std::vector<Element> RowPlan::* side,
                         const Element& element) {
      RowPlan longer = line;
      (longer.*side).push_back(element);
      if (Shrink(longer, budget) || (line.start.empty() && line.end.empty())) {
        line = std::move(longer);
        return;
      }
      lines.push_back(std::move(line));
      line = RowPlan{};
      line.split = row.split;
      line.styled = row.styled;
      (line.*side).push_back(element);
    };
    for (const Element& element : row.start) {
      add(&RowPlan::start, element);
    }
    for (const Element& element : row.end) {
      add(&RowPlan::end, element);
    }
    lines.push_back(std::move(line));
  }

  void WrapRow(RowPlan row, float budget, std::vector<RowPlan>& lines) const {
    const bool alone = row.start.empty() && row.end.empty();
    const bool separate_live_seek =
        view_model_->seek_bar.live && ContentWidth() < kCompactPlayerWidth;
    if (alone || (!(separate_live_seek && row.flex.has_value()) &&
                  Shrink(row, budget))) {
      lines.push_back(std::move(row));
      return;
    }
    if (row.flex.has_value()) {
      RowPlan progress;
      progress.flex = row.flex;
      progress.split = true;
      progress.styled = row.styled;
      lines.push_back(std::move(progress));
      row.flex.reset();
      if (Shrink(row, budget)) {
        lines.push_back(std::move(row));
        return;
      }
    }
    for (std::vector<Element>* side : {&row.end, &row.start}) {
      const auto removed = std::erase_if(*side, [](const Element& element) {
        return element.kind == ElementKind::kTime;
      });
      if (removed > 0 && Shrink(row, budget)) {
        lines.push_back(std::move(row));
        return;
      }
    }
    WrapControls(row, budget, lines);
  }

  void Wrap(RegionPlan& region) const {
    const float side = region.styled ? spacing_->side : RowInset();
    const float budget = input_->viewport.width - (2 * side);
    std::vector<RowPlan> lines;
    for (RowPlan& row : region.rows) {
      WrapRow(std::move(row), budget, lines);
    }
    region.rows = std::move(lines);
  }

  [[nodiscard]] Rect Target(const Rect& place, bool widen) const {
    const float height = std::max(style_->target, place.height);
    const float width =
        widen ? std::max(style_->target, place.width) : place.width;
    return Rect{place.Centre().x - (width / 2), place.Centre().y - (height / 2),
                width, height};
  }

  void PlaceStyledSeek(const Element& element, const Rect& place, bool flush) {
    RowPlan alone;
    alone.styled = true;
    alone.flex = element;
    const float height = RowHeight(alone);
    Rect hit = Target(place, false);
    if (flush) {
      hit.y = place.Bottom() - hit.height;
    }
    ControlLayout placed = PlaceControl(*element.control, hit, *style_, rtl_);
    placed.track =
        Rect{place.x,
             flush ? place.Bottom() - height : place.Centre().y - (height / 2),
             place.width, height};
    placed.region = region_;
    placed.growth = flush ? TrackGrowth::kFromEdge : track_growth_;
    layout_.controls.push_back(std::move(placed));
  }

  void PlaceElement(const Element& element, const Rect& place, bool styled) {
    const Rect hit = styled && IsButton(element) ? Target(place, true) : place;
    switch (element.kind) {
      case ElementKind::kControl:
        layout_.controls.push_back(
            PlaceAny(*element.control, hit, *input_, *style_, metrics_));
        layout_.controls.back().region = region_;
        break;
      case ElementKind::kSeek:
        layout_.controls.push_back(
            PlaceControl(*element.control, hit, *style_, rtl_));
        layout_.controls.back().region = region_;
        break;
      case ElementKind::kTime: {
        const bool primary = element.side == TimeSide::kPrimary;
        (primary ? layout_.time_box : layout_.secondary_time_box) = hit;
        (primary ? layout_.time_baseline : layout_.secondary_time_baseline) =
            BaselineIn(metrics_, TimeFont(), hit.y, hit.height);
        layout_.time_font_size = TimeFont();
        (primary ? layout_.time_region : layout_.secondary_time_region) =
            region_;
        break;
      }
      case ElementKind::kSpace:
        break;
    }
  }

  void PlaceSide(const std::vector<Element>& elements, const Rect& row,
                 float cursor, bool styled) {
    for (std::size_t index = 0; index < elements.size(); ++index) {
      const Element& element = elements[index];
      if (index > 0) {
        cursor += GapBetween(elements[index - 1], element, styled);
      }
      PlaceElement(element,
                   Rect{row.FromStart(cursor, element.width, rtl_), row.y,
                        element.width, row.height},
                   styled);
      cursor += element.width;
    }
  }

  [[nodiscard]] float SidePad(const RowPlan& plan, bool flush) const {
    const bool seek_only =
        plan.flex.has_value() && plan.start.empty() && plan.end.empty();
    if (plan.styled) {
      return flush && edge_overlay_ ? spacing_->edge_inset : spacing_->side;
    }
    return flush && seek_only ? 0.0F : RowInset();
  }

  void PlaceRow(const RowPlan& plan, float y, bool centred, bool flush) {
    const bool styled = plan.styled;
    track_growth_ = styled && plan.start.empty() && plan.end.empty()
                        ? TrackGrowth::kUpwards
                        : TrackGrowth::kFromCentre;
    const Rect row{0, y, input_->viewport.width, RowHeight(plan)};
    const float pad = SidePad(plan, flush);
    const float gap = RowGap(styled);
    const float right = row.width - pad;
    const std::vector<Element>& start = plan.start;
    const std::vector<Element>& end = plan.end;
    const float end_width = Total(end, styled);
    const float start_width = Total(start, styled);
    if (centred && !plan.split) {
      PlaceSide(start, row, (row.width - start_width) / 2, styled);
      return;
    }
    PlaceSide(start, row, pad, styled);
    if (plan.flex.has_value()) {
      const float from = pad + start_width + (start.empty() ? 0.0F : gap);
      const float to = right - end_width - (end.empty() ? 0.0F : gap);
      const float width = std::max(0.0F, to - from);
      const Rect place{row.FromStart(from, width, rtl_), row.y, width,
                       row.height};
      if (styled) {
        PlaceStyledSeek(*plan.flex, place, flush);
      } else {
        PlaceElement(*plan.flex, place, false);
        if (flush) {
          Rect& track = layout_.controls.back().track;
          track.y = row.Bottom() - track.height;
        }
      }
    }
    PlaceSide(end, row, right - end_width, styled);
  }

  const LayoutInput* input_;
  const Style* style_;
  const umbra::ui::ViewModel* view_model_;
  FontMetrics metrics_;
  bool rtl_;
  bool inline_volume_;
  std::string_view region_;
  std::optional<BarSpacing> spacing_;
  bool edge_overlay_ = false;
  TrackGrowth track_growth_ = TrackGrowth::kFromCentre;
  bool has_clock_ = false;
  Layout layout_;
};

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
  if (MenuCoversChrome()) {
    return std::nullopt;
  }
  if (volume_hover.has_value()) {
    if (const ControlLayout* volume = Find(ControlId::kVolume);
        volume != nullptr && volume->hit.Contains(point)) {
      return volume->id;
    }
  }
  std::optional<ControlId> behind;
  for (const ControlLayout& control : controls) {
    if (!control.hit.Contains(point)) {
      continue;
    }
    if (control.id != ControlId::kSeekBar) {
      return control.id;
    }
    behind = control.id;
  }
  return behind;
}

bool Layout::MenuCoversChrome() const {
  return menu.has_value() && viewport_controls != ViewportControls::kWide;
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

double SliderFraction(const ControlLayout& control, Point point) {
  if (!control.vertical) {
    return SliderFraction(control, point.x);
  }
  if (control.track.height <= 0) {
    return 0;
  }
  return std::clamp(static_cast<double>((control.track.Bottom() - point.y) /
                                        control.track.height),
                    0.0, 1.0);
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
    ReserveDigits(text);
  }
  return text;
}

bool Layout::InBand(Point point) const {
  return band.Contains(point) ||
         (volume_hover.has_value() && volume_hover->Contains(point)) ||
         std::ranges::any_of(
             areas, [point](const Rect& area) { return area.Contains(point); });
}

std::string TimeText(const umbra::ui::SeekBarSection& seek_bar,
                     umbra::ui::TimeMode mode, TimeSide side, bool combined,
                     std::int64_t position_us, const StringCatalogue& catalogue,
                     bool reserve, bool elapsed_only,
                     std::string_view separator) {
  const bool primary = side == TimeSide::kPrimary;
  if (seek_bar.live) {
    return primary ? LiveClockText(seek_bar, position_us, catalogue, reserve)
                   : std::string();
  }
  const bool with_hours =
      seek_bar.duration_known && seek_bar.duration_us >= kMicrosecondsPerHour;
  const std::int64_t duration =
      seek_bar.duration_known ? seek_bar.duration_us : 0;
  if (elapsed_only) {
    return ElapsedOnlyText(primary, position_us, duration, with_hours, reserve);
  }
  const std::string elapsed = FormatClock(position_us, with_hours);
  const std::string total = FormatClock(duration, with_hours);
  const std::string remaining = absl::StrCat(
      "-", FormatClock(std::max<std::int64_t>(duration - position_us, 0),
                       with_hours));
  std::string text;
  switch (mode) {
    case umbra::ui::TimeMode::kElapsedTotal:
      text = primary ? absl::StrCat(elapsed, separator, total) : std::string();
      break;
    case umbra::ui::TimeMode::kElapsedRemaining:
      text =
          primary ? absl::StrCat(elapsed, separator, remaining) : std::string();
      break;
    case umbra::ui::TimeMode::kSplitTotal:
    case umbra::ui::TimeMode::kSplitRemaining: {
      const std::string& far_end =
          mode == umbra::ui::TimeMode::kSplitTotal ? total : remaining;
      if (!primary) {
        text = far_end;
      } else {
        text = combined ? absl::StrCat(elapsed, separator, far_end) : elapsed;
      }
      break;
    }
    case umbra::ui::TimeMode::kRemaining:
      text = primary ? remaining : std::string();
      break;
  }
  if (reserve) {
    ReserveDigits(text);
  }
  return text;
}

BarSpacing BarSpacingFor(const umbra::ui::ControlSpacing& spacing,
                         const BarConditions& conditions) {
  const auto pixels = [](std::int64_t value) {
    return static_cast<float>(value);
  };
  BarSpacing sizes;
  sizes.gap = pixels(spacing.gap_px);
  sizes.button_gap = pixels(spacing.button_gap_px);
  sizes.row_gap = pixels(spacing.row_gap_px);
  sizes.side = pixels(spacing.side_px);
  sizes.bottom = pixels(spacing.bottom_px);
  sizes.glass_top = kGlassBarTop;
  sizes.edge_inset = kEdgeTrackInset;
  const auto limit = [&sizes](const BarLimits& most) {
    sizes.gap = std::min(sizes.gap, most.gap);
    sizes.button_gap = std::min(sizes.button_gap, most.button_gap);
    sizes.side = std::min(sizes.side, most.side);
    sizes.bottom = std::min(sizes.bottom, most.bottom);
    sizes.text = most.text;
  };
  const float scale = conditions.tv ? kTvControlScale : 1.0F;
  const float width = conditions.viewport.width / scale;
  const bool portrait = conditions.viewport.height > conditions.viewport.width;
  const bool small = !portrait && width < kSmallBarWidth;
  if (portrait) {
    sizes.gap = kPortraitBar.gap;
    sizes.button_gap = kPortraitBar.button_gap;
    sizes.side = kPortraitBar.side;
    sizes.bottom = kPortraitBar.bottom;
    sizes.edge_inset = kPortraitEdgeTrackInset;
  } else if (small) {
    limit(kSmallBar);
  } else if (width < kCompactBarWidth) {
    limit(kCompactBar);
  }
  if (small) {
    sizes.row_gap = std::round(sizes.row_gap * kSmallRowGapScale);
  } else if (conditions.touch) {
    sizes.row_gap = std::max(sizes.row_gap, kTouchRowGap);
  }
  if (conditions.touch) {
    sizes.button_gap = std::max(sizes.button_gap, kTouchButtonGap);
    sizes.bottom += conditions.edge ? kTouchEdgeLift : 0;
  }
  const bool panel = conditions.glass != umbra::ui::ControlGlass::kFull;
  if (panel) {
    const GlassPanel& glass = portrait ? kPortraitGlassPanel
                              : small  ? kSmallGlassPanel
                                       : kWideGlassPanel;
    sizes.side = glass.side + glass.inline_side;
    sizes.bottom = glass.bottom + glass.block;
    sizes.glass_top = glass.block;
    sizes.glass_side = glass.side;
    sizes.glass_bottom = glass.bottom;
    sizes.glass_radius = glass.radius;
  }
  sizes.box = kControlBox * scale;
  for (float* size :
       {&sizes.gap, &sizes.button_gap, &sizes.row_gap, &sizes.side,
        &sizes.bottom, &sizes.glass_top, &sizes.glass_side, &sizes.glass_bottom,
        &sizes.glass_radius}) {
    *size *= scale;
  }
  if (sizes.text.has_value()) {
    sizes.text = *sizes.text * scale;
  }
  sizes.edge_inset = conditions.fullscreen ? 0 : sizes.edge_inset * scale;
  sizes.button_gap = std::max(sizes.button_gap, conditions.target - sizes.box);
  const float reach = (conditions.target - sizes.box) / 2;
  sizes.row_gap = std::max(sizes.row_gap, conditions.touch ? reach : 0);
  sizes.side = std::max(sizes.side, reach);
  sizes.bottom =
      std::max(sizes.bottom,
               conditions.touch && conditions.edge ? conditions.target : reach);
  sizes.scale = scale;
  return sizes;
}

Layout ComputeLayout(const LayoutInput& input) { return Packer(input).Run(); }

ViewportControls ViewportControlsFor(float width) {
  if (width < kMinimalPlayerWidth) {
    return ViewportControls::kMinimal;
  }
  if (width < kNarrowPlayerWidth) {
    return ViewportControls::kNarrow;
  }
  return width < kCompactPlayerWidth ? ViewportControls::kCompact
                                     : ViewportControls::kWide;
}

}
