#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "lux/desktop_ui/up_next.h"
#include "lux/desktop_ui/up_next_style.h"
#include "umbra/player/text_track.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlView;

constexpr float kPlainLeading = 1.2F;
constexpr float kArtWidthToHeight = 16.0F / 9.0F;
constexpr std::int64_t kMicrosecondsPerSecond = 1'000'000;
constexpr std::int64_t kSecondsPerHour = 3600;
constexpr std::uint32_t kPosterDimensionLimit = 8192;
constexpr std::uint32_t kPosterWidthLimit = 448;

constexpr float kButtonHitMinimum = 24;
constexpr float kArtSmallestHeight = 40;

enum class Align { kStart, kCentre, kEnd };

struct CardMetrics {
  CardStyle style = CardStyle::kPanel;
  bool small = false;
  bool narrow = false;
  bool minimal = false;
  bool upright = false;
  bool list = false;
  float leading = kUpNextLeading;
  float title_size = kUpNextTitleSize;
  float text_gap = kUpNextTextGap;
  float button_size = kUpNextButtonSize;
  float button_height = 0;
  float button_padding = 0;
};

CardMetrics MetricsFor(const LayoutInput& input) {
  const float width = input.viewport.width;
  const bool upright = ThemedUpright(input);
  CardMetrics metrics{.style = CardStyleOf(input.style->settings_menu),
                      .small = !upright && width < kSmallPlayerWidth,
                      .narrow = !upright && width < kNarrowPlayerWidth,
                      .minimal = width < kMinimalPlayerWidth,
                      .upright = upright};
  metrics.list = metrics.style == CardStyle::kList;
  if (input.style->settings_menu.empty()) {
    metrics.leading = kPlainLeading;
  }
  if (metrics.minimal) {
    metrics.title_size = kUpNextMinimalTitleSize;
  } else if (metrics.small) {
    metrics.title_size = kUpNextSmallTitleSize;
  } else if (metrics.list) {
    metrics.title_size = kUpNextListTitleSize;
    metrics.text_gap = kUpNextListTextGap;
  }
  const bool touch = input.volume_touch;
  float block = touch ? kUpNextTouchPaddingBlock : kUpNextButtonPaddingBlock;
  metrics.button_padding =
      touch ? kUpNextTouchPaddingInline : kUpNextButtonPaddingInline;
  if (metrics.list) {
    const bool television =
        input.view_model->modes.layout == umbra::ui::Layout::kTv;
    metrics.button_size = kUpNextListButtonSize;
    block = television ? kUpNextTelevisionPaddingBlock
                       : kUpNextListButtonPaddingBlock;
    metrics.button_padding = television ? kUpNextTelevisionPaddingInline : 0;
  }
  metrics.button_height = (metrics.button_size * metrics.leading) + (2 * block);
  if (touch) {
    metrics.button_height = std::max(metrics.button_height, kUpNextTouchTarget);
  }
  return metrics;
}

struct Lines {
  TextBlock* block = nullptr;
  float size = 0;
  float tracking = 0;
};

class Card {
 public:
  Card(Layout& layout, const LayoutInput& input)
      : layout_(&layout),
        input_(&input),
        metrics_(MetricsFor(input)),
        rtl_(input.view_model->modes.rtl) {}

  void Place(std::int64_t seconds) {
    UpNextLayout card;
    const NextVideoCard& next = *input_->next_video;
    card.heading = input_->catalogue->Resolve("notice.up_next", {});
    card.poster = next.poster;
    card.style = metrics_.style;
    card.text_buttons = metrics_.list;
    card.rtl = rtl_;
    card.ring = kUpNextRing;
    card.ring_icon = kUpNextRingIcon;
    if (metrics_.style == CardStyle::kDrawer) {
      card.ring = kUpNextDrawerRing;
      card.ring_icon = kUpNextDrawerRingIcon;
    }
    if (!metrics_.minimal) {
      std::string label = card.heading;
      if (seconds > 0) {
        label = input_->catalogue->Resolve(
            "notice.up_next_in",
            {umbra::ui::TextArg{.name = "seconds", .value = seconds}});
      }
      card.label = Block(std::move(label), kUpNextLabelSize);
    }
    card.title = Block(next.title, metrics_.title_size);
    if (!metrics_.narrow && next.duration_us > 0) {
      const std::int64_t rounded =
          (next.duration_us + (kMicrosecondsPerSecond / 2)) /
          kMicrosecondsPerSecond * kMicrosecondsPerSecond;
      card.duration =
          Block(FormatClock(rounded, rounded >= kSecondsPerHour *
                                                    kMicrosecondsPerSecond),
                kUpNextDurationSize);
    }
    if (metrics_.small) {
      PlaceStacked(card);
    } else if (!metrics_.upright && metrics_.style == CardStyle::kDrawer) {
      PlaceDrawer(card);
    } else if (!metrics_.upright && metrics_.list) {
      PlaceList(card);
    } else {
      PlacePanel(card);
    }
    layout_->up_next = std::move(card);
  }

 private:
  [[nodiscard]] TextBlock Block(std::string text, float size) const {
    TextBlock block;
    block.shaped = input_->shaper->Shape(text, input_->catalogue->Direction());
    block.text = std::move(text);
    block.font_size = size;
    return block;
  }

  [[nodiscard]] std::vector<Lines> TextLines(UpNextLayout& card) const {
    std::vector<Lines> lines;
    if (card.label) {
      lines.push_back({.block = &*card.label,
                       .size = card.label->font_size,
                       .tracking = 0});
    }
    lines.push_back(
        {.block = &card.title,
         .size = card.title.font_size,
         .tracking = metrics_.list ? kUpNextListTitleTracking : 0.0F});
    if (card.duration) {
      lines.push_back({.block = &*card.duration,
                       .size = card.duration->font_size,
                       .tracking = 0});
    }
    return lines;
  }

  [[nodiscard]] float TextHeight(const std::vector<Lines>& lines) const {
    float height = 0;
    for (const Lines& line : lines) {
      height += line.size * metrics_.leading;
    }
    return height + (metrics_.text_gap * static_cast<float>(lines.size() - 1));
  }

  [[nodiscard]] float Aligned(const Rect& column, float width,
                              Align align) const {
    if (align == Align::kCentre) {
      return column.x + ((column.width - width) / 2);
    }
    const float offset = align == Align::kEnd ? column.width - width : 0.0F;
    return column.FromStart(offset, width, rtl_);
  }

  void PlaceText(const std::vector<Lines>& lines, const Rect& column, float top,
                 Align align) const {
    const FontMetrics font = input_->shaper->Metrics();
    for (const Lines& line : lines) {
      TextBlock& block = *line.block;
      block.shaped =
          ElideToWidth(*input_->shaper, input_->catalogue->Direction(),
                       block.text, line.size, column.width);
      for (ShapedGlyph& glyph : block.shaped.glyphs) {
        glyph.x_advance += line.tracking;
        block.shaped.advance += line.tracking;
      }
      const float width = block.shaped.advance * line.size;
      const float height = line.size * metrics_.leading;
      const float box = (font.ascent + font.descent) * line.size;
      block.origin =
          Point{Aligned(column, width, align),
                top + ((height - box) / 2) + (font.ascent * line.size)};
      top += height + metrics_.text_gap;
    }
  }

  [[nodiscard]] std::vector<ControlView> Buttons() const {
    std::vector<ControlView> buttons;
    for (const ControlId id : umbra::ui::ActionPair(
             ControlId::kUpNextPlay, ControlId::kUpNextCancel,
             input_->view_model->modes.main_action_at_start)) {
      const ControlView* control =
          umbra::ui::FindControl(input_->view_model->controls.controls, id);
      if (control != nullptr && control->visible &&
          (!metrics_.minimal || id != ControlId::kUpNextCancel)) {
        buttons.push_back(*control);
      }
    }
    return buttons;
  }

  [[nodiscard]] TextBlock ButtonText(const ControlView& control) const {
    return Block(input_->catalogue->Resolve(control.label_key, {}),
                 metrics_.button_size);
  }

  void AddButton(const ControlView& control, const Rect& hit) {
    ControlLayout placed;
    placed.id = control.id;
    placed.kind = control.kind;
    placed.hit = hit;
    placed.rtl = rtl_;
    TextBlock text = ButtonText(control);
    text.shaped =
        ElideToWidth(*input_->shaper, input_->catalogue->Direction(), text.text,
                     text.font_size,
                     std::max(0.0F, hit.width - (2 * metrics_.button_padding)));
    const FontMetrics font = input_->shaper->Metrics();
    const float box = (font.ascent + font.descent) * text.font_size;
    text.origin =
        Point{hit.Centre().x - (text.shaped.advance * text.font_size / 2),
              hit.Centre().y - (box / 2) + (font.ascent * text.font_size)};
    placed.label = std::move(text);
    layout_->controls.push_back(std::move(placed));
  }

  void ShareButtons(const Rect& column, float top) {
    const std::vector<ControlView> buttons = Buttons();
    if (buttons.empty()) {
      return;
    }
    const auto count = static_cast<float>(buttons.size());
    const float each =
        (column.width - (kUpNextActionsGap * (count - 1))) / count;
    float offset = 0;
    for (const ControlView& button : buttons) {
      AddButton(button, Rect{column.FromStart(offset, each, rtl_), top, each,
                             metrics_.button_height});
      offset += each + kUpNextActionsGap;
    }
  }

  void FitButtons(const Rect& column, float top, Align align) {
    const std::vector<ControlView> buttons = Buttons();
    if (buttons.empty()) {
      return;
    }
    float gap = kUpNextActionsGap;
    if (metrics_.list) {
      gap = input_->view_model->modes.layout == umbra::ui::Layout::kTv
                ? kUpNextListTelevisionActionsGap
                : kUpNextListActionsGap;
    }
    std::vector<float> widths;
    float total = 0;
    for (const ControlView& button : buttons) {
      const TextBlock text = ButtonText(button);
      widths.push_back(
          std::max(kButtonHitMinimum, (text.shaped.advance * text.font_size) +
                                          (2 * metrics_.button_padding)));
      total += widths.back();
    }
    const float gaps = gap * static_cast<float>(buttons.size() - 1);
    const float scale = total + gaps > column.width
                            ? std::max(0.0F, column.width - gaps) / total
                            : 1.0F;
    const float used = (total * scale) + gaps;
    const Rect row{Aligned(column, used, align), top, used,
                   metrics_.button_height};
    float offset = 0;
    for (std::size_t index = 0; index < buttons.size(); ++index) {
      const float each = widths.at(index) * scale;
      AddButton(buttons.at(index), Rect{row.FromStart(offset, each, rtl_), top,
                                        each, metrics_.button_height});
      offset += each + gap;
    }
  }

  [[nodiscard]] float BarHeight() const {
    if (layout_->captions.has_value()) {
      return layout_->captions->card;
    }
    const float rows = metrics_.narrow ? 1 : 2;
    return (rows * input_->style->target) + input_->style->large;
  }

  void PlacePanel(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    const bool sheet = metrics_.style == CardStyle::kSheet;
    const bool side_style =
        metrics_.style == CardStyle::kDrawer || metrics_.list;
    float inset = sheet ? kUpNextSheetInset : kUpNextInset;
    float panel = sheet ? kUpNextSheetWidth : kUpNextWidth;
    float padding = sheet ? kUpNextSheetPadding : kUpNextPadding;
    float bottom = BarHeight();
    float gap = kUpNextGapRow;
    float art_gap = kUpNextGapColumn;
    card.radius = sheet ? kUpNextSheetRadius : kUpNextRadius;
    const bool stretched =
        metrics_.upright ||
        (input_->view_model->modes.layout == umbra::ui::Layout::kMobile &&
         height > width);
    if (metrics_.upright) {
      bottom += kUpNextUprightLift;
      if (side_style) {
        padding = kUpNextUprightPadding;
        card.radius = kUpNextUprightRadius;
        gap = metrics_.list ? kUpNextListGap : kUpNextDrawerGap;
        art_gap = kUpNextDrawerGap;
      }
    }
    if (stretched) {
      inset = kUpNextSmallInset;
      panel = width - (2 * kUpNextSmallInset);
    }
    const float border = sheet ? kUpNextSheetBorderWidth : 0.0F;
    const bool art = !metrics_.list;
    const float art_height = kUpNextThumbnail / kArtWidthToHeight;
    const std::vector<Lines> lines = TextLines(card);
    const float text_height = TextHeight(lines);
    const float row = art ? std::max(art_height, text_height) : text_height;
    const float tall =
        (2 * (padding + border)) + row + gap + metrics_.button_height;
    card.card = Rect{rtl_ ? inset : width - inset - panel,
                     std::max(0.0F, height - bottom - tall), panel, tall};
    const Rect content{card.card.x + padding + border,
                       card.card.y + padding + border,
                       card.card.width - (2 * (padding + border)), row};
    Rect text = content;
    if (art) {
      card.art = Rect{content.FromStart(0, kUpNextThumbnail, rtl_),
                      content.y + ((row - art_height) / 2), kUpNextThumbnail,
                      art_height};
      const float column = content.width - kUpNextThumbnail - art_gap;
      text = Rect{content.FromStart(kUpNextThumbnail + art_gap, column, rtl_),
                  content.y, column, row};
    }
    PlaceText(lines, text, content.y + ((row - text_height) / 2),
              Align::kStart);
    const float top = content.Bottom() + gap;
    if (metrics_.upright && side_style) {
      FitButtons(content, top, Align::kStart);
    } else {
      ShareButtons(content, top);
    }
  }

  void PlaceDrawer(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    const bool compact = width < kCompactPlayerWidth;
    const float drawer =
        compact ? kUpNextDrawerCompactWidth : kUpNextDrawerWidth;
    const float inline_padding = compact ? kUpNextDrawerCompactPaddingInline
                                         : kUpNextDrawerPaddingInline;
    const float top_padding =
        compact ? kUpNextDrawerCompactPaddingTop : kUpNextDrawerPaddingBlock;
    float bottom_padding = compact ? BarHeight() : kUpNextDrawerPaddingBlock;
    if (compact && input_->volume_touch) {
      bottom_padding += kUpNextDrawerTouchLift;
    }
    card.full_height = true;
    card.poster = input_->next_video->drawer_poster;
    card.card = Rect{rtl_ ? 0.0F : width - drawer, 0, drawer, height};
    const Rect content{card.card.x + inline_padding, top_padding,
                       drawer - (2 * inline_padding),
                       std::max(0.0F, height - top_padding - bottom_padding)};
    const std::vector<Lines> lines = TextLines(card);
    const float text_height = TextHeight(lines);
    const float rest = text_height + kUpNextDrawerGap + metrics_.button_height;
    float art_height = std::min(content.width / kArtWidthToHeight,
                                content.height - rest - kUpNextDrawerGap);
    if (art_height < kArtSmallestHeight) {
      art_height = 0;
    }
    const float tall =
        rest + (art_height > 0 ? art_height + kUpNextDrawerGap : 0.0F);
    float top = content.y + std::max(0.0F, (content.height - tall) / 2);
    if (art_height > 0) {
      const float art_width = art_height * kArtWidthToHeight;
      card.art = Rect{content.x + ((content.width - art_width) / 2), top,
                      art_width, art_height};
      top += art_height + kUpNextDrawerGap;
    }
    PlaceText(lines, content, top, Align::kStart);
    ShareButtons(content, top + text_height + kUpNextDrawerGap);
  }

  void PlaceList(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    const float list = std::round(width * kUpNextListWidth);
    const float padding = width < kCompactPlayerWidth
                              ? kUpNextListCompactPaddingInline
                              : kUpNextListPaddingInline;
    card.full_height = true;
    card.card = Rect{rtl_ ? 0.0F : std::round(width) - list, 0, list, height};
    const std::vector<Lines> lines = TextLines(card);
    const float text_height = TextHeight(lines);
    const float tall = text_height + kUpNextListGap + metrics_.button_height;
    const Rect column{card.card.x + padding,
                      std::max(0.0F, (height - tall) / 2),
                      std::max(0.0F, list - (2 * padding)), tall};
    PlaceText(lines, column, column.y, Align::kEnd);
    FitButtons(column, column.y + text_height + kUpNextListGap, Align::kEnd);
  }

  void PlaceStacked(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    card.panel = false;
    card.centred = true;
    float bottom = BarHeight();
    float gap = kUpNextSmallGap;
    float pad_block = kUpNextSmallPaddingBlock;
    float pad_inline = kUpNextSmallPaddingInline;
    if (metrics_.narrow) {
      gap = kUpNextNarrowGap;
    }
    if (layout_->compact_ending) {
      bottom = kCompactNextBottom;
      pad_block = 0;
      pad_inline = kCompactNextInset;
      card.title.font_size = kCompactNextTitle;
    }
    if (metrics_.minimal) {
      bottom = kUpNextMinimalBottom;
      pad_block = kUpNextMinimalPadding;
      pad_inline = kUpNextMinimalPadding;
    }
    card.card = Rect{0, 0, width, std::max(0.0F, height - bottom)};
    if (input_->view_model->modes.layout == umbra::ui::Layout::kMobile &&
        height > width) {
      card.card.x = kUpNextSmallInset;
      card.card.width = width - (2 * kUpNextSmallInset);
    }
    const float inner = std::max(0.0F, card.card.width - (2 * pad_inline));
    const std::vector<Lines> lines = TextLines(card);
    const float text_height = TextHeight(lines);
    const float tall = text_height + gap + metrics_.button_height;
    const float room = card.card.height - (2 * pad_block);
    const float top =
        card.card.y + pad_block + std::max(0.0F, (room - tall) / 2);
    const Rect column{card.card.x + pad_inline, top, inner, text_height};
    PlaceText(lines, column, top, Align::kCentre);
    FitButtons(column, top + text_height + gap, Align::kCentre);
  }

  Layout* layout_;
  const LayoutInput* input_;
  CardMetrics metrics_;
  bool rtl_;
};

void HideSeek(Layout& layout) {
  std::erase_if(layout.controls, [](const ControlLayout& control) {
    return control.id == ControlId::kSeekBar;
  });
  layout.minimal_track.reset();
  layout.resting_seek_visible = false;
  layout.seek_hidden = true;
}

struct PosterCrop {
  std::uint32_t left = 0;
  std::uint32_t top = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
};

PosterCrop CropToArt(std::uint32_t width, std::uint32_t height) {
  PosterCrop crop{.left = 0, .top = 0, .width = width, .height = height};
  const std::uint64_t across = std::uint64_t{width} * 9;
  const std::uint64_t down = std::uint64_t{height} * 16;
  if (across > down) {
    crop.width = std::max(1U, static_cast<std::uint32_t>(down / 9));
    crop.left = (width - crop.width) / 2;
  } else {
    crop.height = std::max(1U, static_cast<std::uint32_t>(across / 16));
    crop.top = (height - crop.height) / 2;
  }
  return crop;
}

float CornerCoverage(float x, float y, float width, float height,
                     float radius) {
  const float across = std::max({radius - x, x - (width - radius), 0.0F});
  const float down = std::max({radius - y, y - (height - radius), 0.0F});
  if (across <= 0 || down <= 0) {
    return 1;
  }
  return std::clamp(radius - std::hypot(across, down) + 0.5F, 0.0F, 1.0F);
}

std::array<std::uint8_t, 4> AverageOf(std::span<const std::uint8_t> rgba,
                                      std::uint32_t stride,
                                      const PosterCrop& area) {
  std::array<std::uint64_t, 3> colour{};
  std::uint64_t alpha = 0;
  for (std::uint32_t y = area.top; y < area.top + area.height; ++y) {
    for (std::uint32_t x = area.left; x < area.left + area.width; ++x) {
      const std::size_t at = ((std::size_t{y} * stride) + x) * 4;
      const std::uint64_t weight = rgba[at + 3];
      for (std::size_t channel = 0; channel < colour.size(); ++channel) {
        colour.at(channel) += rgba[at + channel] * weight;
      }
      alpha += weight;
    }
  }
  std::array<std::uint8_t, 4> pixel{};
  if (alpha == 0) {
    return pixel;
  }
  for (std::size_t channel = 0; channel < colour.size(); ++channel) {
    pixel.at(channel) =
        static_cast<std::uint8_t>((colour.at(channel) + (alpha / 2)) / alpha);
  }
  const std::uint64_t count = std::uint64_t{area.width} * area.height;
  pixel[3] = static_cast<std::uint8_t>((alpha + (count / 2)) / count);
  return pixel;
}

}

std::shared_ptr<const umbra::player::BitmapCue> UpNextPoster(
    std::span<const std::uint8_t> rgba, std::uint32_t width,
    std::uint32_t height, float shown_width) {
  if (width == 0 || height == 0 || width > kPosterDimensionLimit ||
      height > kPosterDimensionLimit ||
      rgba.size() != std::size_t{width} * height * 4) {
    return nullptr;
  }
  const PosterCrop crop = CropToArt(width, height);
  auto poster = std::make_shared<umbra::player::BitmapCue>();
  poster->width = std::min(crop.width, kPosterWidthLimit);
  poster->height =
      std::max(1U, static_cast<std::uint32_t>(std::uint64_t{crop.height} *
                                              poster->width / crop.width));
  poster->rgba.reserve(std::size_t{poster->width} * poster->height * 4);
  const float radius =
      static_cast<float>(poster->width) * kUpNextArtRadius / shown_width;
  const auto edge = [](std::uint32_t index, std::uint32_t from,
                       std::uint32_t to) {
    return static_cast<std::uint32_t>(std::uint64_t{index} * from / to);
  };
  for (std::uint32_t y = 0; y < poster->height; ++y) {
    const std::uint32_t top = edge(y, crop.height, poster->height);
    const std::uint32_t bottom =
        std::max(top + 1, edge(y + 1, crop.height, poster->height));
    for (std::uint32_t x = 0; x < poster->width; ++x) {
      const std::uint32_t left = edge(x, crop.width, poster->width);
      const std::uint32_t right =
          std::max(left + 1, edge(x + 1, crop.width, poster->width));
      std::array<std::uint8_t, 4> pixel =
          AverageOf(rgba, width,
                    PosterCrop{.left = crop.left + left,
                               .top = crop.top + top,
                               .width = right - left,
                               .height = bottom - top});
      pixel[3] = static_cast<std::uint8_t>(std::lround(
          static_cast<float>(pixel[3]) *
          CornerCoverage(static_cast<float>(x) + 0.5F,
                         static_cast<float>(y) + 0.5F,
                         static_cast<float>(poster->width),
                         static_cast<float>(poster->height), radius)));
      poster->rgba.insert(poster->rgba.end(), pixel.begin(), pixel.end());
    }
  }
  return poster;
}

bool UpNextCardWanted(const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  return input.next_video != nullptr && modes.up_next_seconds.has_value() &&
         !modes.ad_active && !modes.suspended && !modes.error.has_value();
}

void PlaceUpNext(Layout& layout, const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (layout.error.has_value() || modes.ad_active ||
      (layout.statistics_panel.has_value() && layout.statistics_panel->small)) {
    return;
  }
  if (!UpNextCardWanted(input)) {
    return;
  }
  if (input.viewport.width < kNarrowPlayerWidth && !ThemedUpright(input)) {
    HideSeek(layout);
  }
  Card(layout, input).Place(modes.up_next_seconds.value_or(0));
}

void UpNextClock::Update(std::optional<std::int64_t> seconds, bool held,
                         std::int64_t now_us) {
  if (!seconds.has_value() || *seconds <= 0) {
    running_ = false;
    elapsed_us_ = 0;
    return;
  }
  if (running_ && !held) {
    elapsed_us_ += std::max<std::int64_t>(0, now_us - updated_us_);
  }
  running_ = true;
  updated_us_ = now_us;
  const std::int64_t counted =
      std::max<std::int64_t>(0, umbra::ui::kUpNextCountdownSeconds - *seconds) *
      umbra::ui::kUpNextStepUs;
  elapsed_us_ =
      std::clamp(elapsed_us_, counted, counted + umbra::ui::kUpNextStepUs);
}

float UpNextClock::Progress() const {
  constexpr auto kTotalUs = static_cast<float>(
      umbra::ui::kUpNextCountdownSeconds * umbra::ui::kUpNextStepUs);
  return static_cast<float>(elapsed_us_) / kTotalUs;
}

}
