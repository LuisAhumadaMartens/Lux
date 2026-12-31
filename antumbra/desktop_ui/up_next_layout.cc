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
#include "umbra/theme/replay_defaults.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlView;

constexpr float kLeading = 1.2F;
constexpr float kArtWidthToHeight = 16.0F / 9.0F;
constexpr std::int64_t kMicrosecondsPerSecond = 1'000'000;
constexpr std::int64_t kSecondsPerHour = 3600;
constexpr std::uint32_t kPosterDimensionLimit = 8192;
constexpr std::uint32_t kPosterWidthLimit = 448;

struct CardMetrics {
  bool small = false;
  bool narrow = false;
  bool minimal = false;
  float title_size = kUpNextTitleSize;
  float button_height = 0;
  float button_padding = 0;
};

CardMetrics MetricsFor(const LayoutInput& input) {
  const float width = input.viewport.width;
  CardMetrics metrics{.small = width < kSmallPlayerWidth,
                      .narrow = width < kNarrowPlayerWidth,
                      .minimal = width < kMinimalPlayerWidth};
  if (metrics.minimal) {
    metrics.title_size = kUpNextMinimalTitleSize;
  } else if (metrics.small) {
    metrics.title_size = kUpNextSmallTitleSize;
  }
  const bool touch = input.volume_touch;
  const float block =
      touch ? kUpNextTouchPaddingBlock : kUpNextButtonPaddingBlock;
  metrics.button_padding =
      touch ? kUpNextTouchPaddingInline : kUpNextButtonPaddingInline;
  metrics.button_height = (kUpNextButtonSize * kLeading) + (2 * block);
  if (touch) {
    metrics.button_height = std::max(metrics.button_height, kUpNextTouchTarget);
  }
  return metrics;
}

struct Lines {
  TextBlock* block = nullptr;
  float size = 0;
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
    if (!metrics_.minimal) {
      card.label = Block(
          seconds > 0
              ? input_->catalogue->Resolve(
                    "notice.up_next_in",
                    {umbra::ui::TextArg{.name = "seconds", .value = seconds}})
              : card.heading,
          kUpNextLabelSize);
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

  [[nodiscard]] static std::vector<Lines> TextLines(UpNextLayout& card) {
    std::vector<Lines> lines;
    if (card.label) {
      lines.push_back({.block = &*card.label, .size = card.label->font_size});
    }
    lines.push_back({.block = &card.title, .size = card.title.font_size});
    if (card.duration) {
      lines.push_back(
          {.block = &*card.duration, .size = card.duration->font_size});
    }
    return lines;
  }

  [[nodiscard]] static float TextHeight(const std::vector<Lines>& lines) {
    float height = 0;
    for (const Lines& line : lines) {
      height += line.size * kLeading;
    }
    return height + (kUpNextTextGap * static_cast<float>(lines.size() - 1));
  }

  void PlaceText(const std::vector<Lines>& lines, const Rect& column, float top,
                 bool centred) const {
    const FontMetrics font = input_->shaper->Metrics();
    for (const Lines& line : lines) {
      TextBlock& block = *line.block;
      block.shaped =
          ElideToWidth(*input_->shaper, input_->catalogue->Direction(),
                       block.text, line.size, column.width);
      const float width = block.shaped.advance * line.size;
      const float height = line.size * kLeading;
      const float box = (font.ascent + font.descent) * line.size;
      block.origin =
          Point{centred ? column.x + ((column.width - width) / 2)
                        : column.FromStart(0, width, rtl_),
                top + ((height - box) / 2) + (font.ascent * line.size)};
      top += height + kUpNextTextGap;
    }
  }

  [[nodiscard]] std::vector<ControlView> Buttons() const {
    std::vector<ControlView> buttons;
    for (const ControlId id :
         std::array{ControlId::kUpNextPlay, ControlId::kUpNextCancel}) {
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
                 kUpNextButtonSize);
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

  void PlacePanel(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    const Style& style = *input_->style;
    const float art_height = kUpNextThumbnail / kArtWidthToHeight;
    const std::vector<Lines> lines = TextLines(card);
    const float text_height = TextHeight(lines);
    const float row = std::max(art_height, text_height);
    const float tall =
        (2 * kUpNextPadding) + row + kUpNextGapRow + metrics_.button_height;
    const float bottom = (2 * style.target) + style.large;
    card.card =
        Rect{rtl_ ? kUpNextInset : width - kUpNextInset - kUpNextWidth,
             std::max(0.0F, height - bottom - tall), kUpNextWidth, tall};
    if (input_->view_model->modes.layout == umbra::ui::Layout::kMobile &&
        height > width) {
      card.card.x = kUpNextSmallInset;
      card.card.width = width - (2 * kUpNextSmallInset);
    }
    const Rect content{card.card.x + kUpNextPadding,
                       card.card.y + kUpNextPadding,
                       card.card.width - (2 * kUpNextPadding), row};
    card.art = Rect{content.FromStart(0, kUpNextThumbnail, rtl_),
                    content.y + ((row - art_height) / 2), kUpNextThumbnail,
                    art_height};
    const float column = content.width - kUpNextThumbnail - kUpNextGapColumn;
    PlaceText(lines,
              Rect{content.FromStart(kUpNextThumbnail + kUpNextGapColumn,
                                     column, rtl_),
                   content.y, column, row},
              content.y + ((row - text_height) / 2), false);
    const std::vector<ControlView> buttons = Buttons();
    if (buttons.empty()) {
      return;
    }
    const auto count = static_cast<float>(buttons.size());
    const float each =
        (content.width - (kUpNextActionsGap * (count - 1))) / count;
    float offset = 0;
    for (const ControlView& button : buttons) {
      AddButton(button, Rect{content.FromStart(offset, each, rtl_),
                             content.Bottom() + kUpNextGapRow, each,
                             metrics_.button_height});
      offset += each + kUpNextActionsGap;
    }
  }

  void PlaceStacked(UpNextLayout& card) {
    const auto [width, height] = input_->viewport;
    const Style& style = *input_->style;
    card.panel = false;
    card.centred = true;
    float bottom = (2 * style.target) + style.large;
    float gap = kUpNextSmallGap;
    float pad_block = kUpNextSmallPaddingBlock;
    float pad_inline = kUpNextSmallPaddingInline;
    if (metrics_.narrow) {
      bottom = style.target + style.large;
      gap = kUpNextNarrowGap;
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
    float top = card.card.y + pad_block + std::max(0.0F, (room - tall) / 2);
    const Rect column{card.card.x + pad_inline, top, inner, text_height};
    PlaceText(lines, column, top, true);
    top += text_height + gap;
    const std::vector<ControlView> buttons = Buttons();
    std::vector<float> widths;
    float total = 0;
    for (const ControlView& button : buttons) {
      const TextBlock text = ButtonText(button);
      widths.push_back((text.shaped.advance * text.font_size) +
                       (2 * metrics_.button_padding));
      total += widths.back();
    }
    if (buttons.empty()) {
      return;
    }
    const float gaps =
        kUpNextActionsGap * static_cast<float>(buttons.size() - 1);
    const float scale =
        total + gaps > inner ? std::max(0.0F, inner - gaps) / total : 1.0F;
    const Rect row{column.x + ((inner - (total * scale) - gaps) / 2), top,
                   (total * scale) + gaps, metrics_.button_height};
    float offset = 0;
    for (std::size_t index = 0; index < buttons.size(); ++index) {
      const float each = widths.at(index) * scale;
      AddButton(buttons.at(index), Rect{row.FromStart(offset, each, rtl_), top,
                                        each, metrics_.button_height});
      offset += each + kUpNextActionsGap;
    }
  }

  Layout* layout_;
  const LayoutInput* input_;
  CardMetrics metrics_;
  bool rtl_;
};

float ReplayCentre(float width) {
  for (const umbra::theme::ReplaySize& size :
       umbra::theme::kNarrowReplaySizes) {
    if (width < size.below_width) {
      return size.centre_fraction;
    }
  }
  return umbra::theme::kDefaultReplaySize.centre_fraction;
}

struct NoticeSize {
  float font = kUpNextNoticeSize;
  float offset = kUpNextNoticeOffset;
  float rise = kUpNextNoticeAloneRise;
  float centre = 0;
};

NoticeSize NoticeSizeFor(float width) {
  NoticeSize size;
  size.centre = ReplayCentre(width);
  if (width < kMinimalPlayerWidth) {
    size.font = kUpNextMinimalNoticeSize;
    size.offset = kUpNextNoticeMinimalOffset;
    size.rise = kUpNextNoticeMinimalAloneRise;
    size.centre = 0.5F;
  } else if (width < kSmallPlayerWidth) {
    size.font = kUpNextSmallNoticeSize;
    size.offset = kUpNextNoticeSmallOffset;
    size.rise = kUpNextNoticeSmallAloneRise;
  } else if (width < kCompactPlayerWidth) {
    size.offset = kUpNextNoticeCompactOffset;
  }
  return size;
}

void PlaceEndedNotice(Layout& layout, const LayoutInput& input) {
  const auto [width, height] = input.viewport;
  const NoticeSize sizes = NoticeSizeFor(width);
  const float size = sizes.font;
  const float top = layout.Find(ControlId::kReplayCentre) == nullptr
                        ? (height / 2) - sizes.rise
                        : (height * sizes.centre) + sizes.offset;
  const float available = std::max(0.0F, width - (2 * kUpNextNoticeInset));
  EndedNoticeLayout notice;
  notice.message = input.catalogue->Resolve("notice.live_ended", {});
  const FontMetrics font = input.shaper->Metrics();
  const float line = size * kLeading;
  const float box = (font.ascent + font.descent) * size;
  float next = top;
  for (std::string& text : WrapText(*input.shaper, input.catalogue->Direction(),
                                    notice.message, size, available)) {
    TextBlock block;
    block.shaped = input.shaper->Shape(text, input.catalogue->Direction());
    block.text = std::move(text);
    block.font_size = size;
    block.origin = Point{(width - (block.shaped.advance * size)) / 2,
                         next + ((line - box) / 2) + (font.ascent * size)};
    next += line;
    notice.lines.push_back(std::move(block));
  }
  notice.box = Rect{kUpNextNoticeInset, top, available, next - top};
  layout.live_ended = std::move(notice);
}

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
    std::uint32_t height) {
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
      static_cast<float>(poster->width) * kUpNextArtRadius / kUpNextThumbnail;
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

void PlaceEnding(Layout& layout, const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (layout.error.has_value() || modes.ad_active ||
      (layout.statistics_panel.has_value() && layout.statistics_panel->small)) {
    return;
  }
  if (modes.live_ended) {
    PlaceEndedNotice(layout, input);
  }
  if (!UpNextCardWanted(input)) {
    return;
  }
  if (input.viewport.width < kNarrowPlayerWidth) {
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
