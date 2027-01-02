#include "lux/desktop_ui/menu_sheet.h"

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
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/ui/flat_menu.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;

constexpr float kNarrowWidth = 340;
constexpr float kFont = 13.5F;
constexpr float kSmallFont = 12.5F;
constexpr float kLabelFont = 11.5F;
constexpr float kPortraitSpeedFont = 11.5F;
constexpr float kTagFont = 10;
constexpr float kLineHeight = 1.35F;
constexpr float kLabelGap = 5;
constexpr float kLabelOpacity = 0.68F;
constexpr float kValueOpacity = 0.72F;
constexpr float kChipGap = 5;
constexpr float kTightChipGap = 3;
constexpr float kSegmentPad = 2;
constexpr float kSegmentCorner = 8;
constexpr float kSegmentOuterCorner = 10;
constexpr float kRowCorner = 9;
constexpr float kRowPadding = 10;
constexpr float kRowGap = 10;
constexpr float kRowContentGap = 6;
constexpr float kRow = 29;
constexpr float kDrawerRow = 26;
constexpr float kTouchRow = 42;
constexpr float kHeader = 32;
constexpr float kTouchHeader = 42;
constexpr float kHeaderGap = 8;
constexpr float kHeaderIcon = 18;
constexpr float kCheckColumn = 17;
constexpr float kIcon = 17;
constexpr float kPillIcon = 16;
constexpr float kPillGap = 6;
constexpr float kTouchPill = 44;
constexpr float kChevron = 15;
constexpr float kTagCorner = 5;
constexpr float kTagPaddingX = 5;
constexpr float kTagPaddingY = 2;
constexpr float kDividerSpace = 6;
constexpr float kColumnGap = 12;
constexpr float kPageColumnGap = 2;
constexpr float kDrawerWidth = 304;
constexpr float kDrawerSegments = 200;
constexpr float kDrawerLineGap = 12;
constexpr float kSheetWidth = 424;
constexpr float kTouchSheetWidth = 470;
constexpr float kSheetEnd = 20;
constexpr float kSheetBottom = 84;
constexpr float kSheetTallBottom = 98;
constexpr float kTelevisionBar = 1.5F;
constexpr float kSheetTop = 12;
constexpr float kCompactInset = 10;
constexpr float kPortraitInset = 8;
constexpr float kPortraitHeight = 0.84F;
constexpr float kCorner = 20;
constexpr float kClose = 26;
constexpr float kCloseIcon = 22;
constexpr float kCloseEnd = 14;
constexpr float kCloseReach = 10;
constexpr float kFade = 36;
constexpr float kFadeStrip = 2;
constexpr float kRing = 2;
constexpr float kRingOffset = 3;
constexpr float kTelevisionGrow = 1.07F;
constexpr float kShadowOffset = 14;
constexpr float kShadowSigma = 20;
constexpr float kShadowOpacity = 0.45F;
constexpr float kBlur = 26;
constexpr float kFitTolerance = 0.5F;
constexpr float kSubpixels = 64;

constexpr Rgba kInk{1, 1, 1, 1};
constexpr Rgba kInkOnLight{12.0F / 255, 16.0F / 255, 32.0F / 255, 1};
constexpr Rgba kGlassTint{16.0F / 255, 18.0F / 255, 30.0F / 255, 0.66F};
constexpr Rgba kSheetSolid{16.0F / 255, 18.0F / 255, 30.0F / 255, 0.92F};
constexpr Rgba kSheetSmall{16.0F / 255, 18.0F / 255, 30.0F / 255, 0.86F};
constexpr Rgba kDrawerFill{8.0F / 255, 10.0F / 255, 20.0F / 255, 0.94F};
constexpr float kEdge = 0.16F;
constexpr float kChipFill = 0.11F;
constexpr float kSegmentFill = 0.1F;
constexpr float kPillFill = 0.14F;
constexpr float kTagFill = 0.16F;
constexpr float kHoverFill = 0.1F;
constexpr float kRuleFill = 0.13F;
constexpr float kQuietSelected = 0.3F;

constexpr CubicBezier kEnterEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
constexpr CubicBezier kLeaveEase{.x1 = 0.4, .y1 = 0, .x2 = 0.9, .y2 = 0.6};
constexpr float kSheetEnterMs = 180;
constexpr float kDrawerEnterMs = 220;
constexpr float kLeaveMs = 110;
constexpr float kSheetEnterScale = 0.96F;
constexpr float kSheetEnterRise = 14;
constexpr float kSheetLeaveScale = 0.97F;
constexpr float kSheetLeaveRise = 8;

constexpr std::string_view kQualitySection = "quality";
constexpr std::string_view kPictureSection = "picture";
constexpr std::string_view kCodecSection = "codec";
constexpr std::string_view kAudioSection = "audio";
constexpr std::string_view kCaptionsSection = "captions";
constexpr std::string_view kSpeedSection = "speed";
constexpr std::string_view kAutomaticItem = "quality:auto";
constexpr std::string_view kPipItem = "control:pip";
constexpr std::string_view kMuteItem = "control:mute";
constexpr std::string_view kStatisticsItem = "control:statistics";

constexpr int kFourK = 2160;
constexpr int kFullHighDefinition = 1080;

float WidthOf(const TextBlock& block) {
  return block.shaped.advance * block.font_size;
}

float Snapped(float value) {
  return std::round(value * kSubpixels) / kSubpixels;
}

std::string_view WithoutTimes(std::string_view rate) {
  constexpr std::string_view kTimes = "\u00d7";
  if (rate.ends_with(kTimes)) {
    rate.remove_suffix(kTimes.size());
  }
  return rate;
}

struct Where {
  std::int32_t section = -1;
  std::int32_t item = 0;
};

class SheetMenu {
 public:
  explicit SheetMenu(const LayoutInput& input)
      : input_(&input),
        view_model_(input.view_model),
        drawer_(input.style->settings_menu == "drawer"),
        television_(view_model_->modes.layout == umbra::ui::Layout::kTv),
        mirrored_(view_model_->modes.rtl),
        touch_(input.volume_touch ||
               view_model_->modes.layout == umbra::ui::Layout::kMobile),
        portrait_(input.viewport.height > input.viewport.width),
        small_(!portrait_ && input.viewport.width < kSmallPlayerWidth),
        compact_(!portrait_ && input.viewport.width < kCompactPlayerWidth) {}

  std::optional<MenuLayout> Place() {
    const umbra::ui::MenuSection& menu = view_model_->menu;
    if (!menu.open || menu.root == nullptr) {
      return std::nullopt;
    }
    const MenuNode* level = menu.root.get();
    bool first_page = !menu.plugin;
    for (std::size_t depth = 0; depth < menu.path.size(); ++depth) {
      const std::uint32_t index = menu.path[depth];
      if (index >= level->children.size()) {
        return std::nullopt;
      }
      level = &level->children[index];
      first_page = depth == 0 && !menu.plugin && umbra::ui::ShownInline(*level);
    }
    if (level->children.empty()) {
      return std::nullopt;
    }
    PlaceSides();
    y_ = pad_top_;
    const MenuNode& shown = first_page ? *menu.root : *level;
    menu_.page = Shared(shown);
    if (!first_page) {
      PlacePage(shown);
    } else if (drawer_) {
      PlaceDrawer(shown);
    } else {
      PlaceSections(shown);
    }
    Settle();
    return std::move(menu_);
  }

 private:
  [[nodiscard]] std::shared_ptr<const MenuNode> Shared(
      const MenuNode& node) const {
    return {view_model_->menu.root, &node};
  }

  [[nodiscard]] bool Full() const { return small_; }

  [[nodiscard]] bool Headed() const { return drawer_ || compact_; }

  void PlaceSides() {
    const auto [width, height] = input_->viewport;
    if (Full()) {
      width_ = width;
    } else if (portrait_) {
      width_ = width - (2 * kPortraitInset);
    } else if (drawer_) {
      width_ = std::min(kDrawerWidth, width);
    } else {
      width_ = std::min(touch_ ? kTouchSheetWidth : kSheetWidth,
                        width - (2 * kSheetEnd));
    }
    if (drawer_) {
      pad_x_ = 12.0F;
      pad_top_ = 14.0F;
      pad_bottom_ = 16.0F;
      return;
    }
    pad_x_ = Full() || touch_ ? 14.0F : 16.0F;
    float top = touch_ ? 12.0F : 14.0F;
    if (Full()) {
      top = 10.0F;
    }
    pad_top_ = top;
    pad_bottom_ = pad_top_;
  }

  [[nodiscard]] float Content() const { return width_ - (2 * pad_x_); }

  [[nodiscard]] float BlockGap() const { return touch_ ? 8.0F : 10.0F; }

  [[nodiscard]] TextBlock Text(std::string text, float size) const {
    TextBlock block;
    block.shaped = input_->shaper->Shape(text, input_->catalogue->Direction());
    block.text = std::move(text);
    block.font_size = size;
    return block;
  }

  void Fit(TextBlock& block, float budget) const {
    if (WidthOf(block) > budget + kFitTolerance) {
      block.shaped =
          ElideToWidth(*input_->shaper, input_->catalogue->Direction(),
                       block.text, block.font_size, std::max(0.0F, budget));
    }
  }

  void Set(TextBlock& block, float x, float top, float height) const {
    const FontMetrics font = input_->shaper->Metrics();
    const float line = (font.ascent + font.descent) * block.font_size;
    block.origin = {
        x, top + ((height - line) / 2) + (font.ascent * block.font_size)};
  }

  [[nodiscard]] std::string Resolved(const MenuNode& node) const {
    return input_->catalogue->Resolve(node.label_key, node.label_args);
  }

  [[nodiscard]] std::string Answer(const MenuNode& node) const {
    if (node.answer == umbra::ui::MenuAnswerState::kCorrect) {
      return input_->catalogue->Resolve("menu.plugin.correct", {});
    }
    if (node.answer == umbra::ui::MenuAnswerState::kWrong) {
      return input_->catalogue->Resolve("menu.plugin.wrong", {});
    }
    return {};
  }

  [[nodiscard]] std::string ChoiceLabel(const MenuNode& node,
                                        const MenuNode& section) const {
    if (section.id == kQualitySection && node.id != kAutomaticItem &&
        node.video.has_value() && node.video->height == kFourK && !drawer_) {
      return "4K";
    }
    return Resolved(node);
  }

  [[nodiscard]] bool Highlighted(Where where) const {
    const umbra::ui::MenuSection& menu = view_model_->menu;
    const auto item = static_cast<std::uint32_t>(where.item);
    if (menu.highlighted != item) {
      return false;
    }
    if (where.section < 0) {
      return menu.path.empty() ||
             menu.path.front() >= menu.root->children.size() ||
             !umbra::ui::ShownInline(menu.root->children[menu.path.front()]);
    }
    return menu.path.size() == 1 &&
           std::cmp_equal(menu.path.front(), where.section);
  }

  [[nodiscard]] MenuRowLayout Row(const MenuNode& node, Where where,
                                  MenuRowShape shape) const {
    MenuRowLayout row;
    row.target = Shared(node);
    row.item = where.item;
    row.section = where.section;
    row.shape = shape;
    row.selected = node.selected && node.kind == MenuItemKind::kChoice;
    row.action = node.action;
    row.disabled = node.disabled;
    row.highlighted = Highlighted(where);
    return row;
  }

  void Plate(const Rect& box, float radius, float alpha) {
    menu_.plates.push_back({.box = box, .radius = radius, .alpha = alpha});
  }

  void Label(std::string text, float x, float width, bool emphasis = false) {
    TextBlock block = Text(std::move(text), kLabelFont);
    Fit(block, width);
    const float height = kLabelFont * kLineHeight;
    Set(block, x, y_, height);
    menu_.texts.push_back({.text = std::move(block),
                           .alpha = kLabelOpacity,
                           .emphasis = emphasis});
    y_ += height + kLabelGap;
  }

  void Paragraph(std::string_view text, float x, float width) {
    const float height = kLabelFont * kLineHeight;
    for (auto& line : WrapText(*input_->shaper, input_->catalogue->Direction(),
                               text, kLabelFont, width)) {
      TextBlock block = Text(std::move(line), kLabelFont);
      Fit(block, width);
      Set(block, x, y_, height);
      menu_.texts.push_back({.text = std::move(block), .alpha = kLabelOpacity});
      y_ += height;
    }
    y_ += kLabelGap;
  }

  [[nodiscard]] std::string SectionTitle(const MenuNode& section) const {
    if (section.id != kQualitySection || drawer_ || section.children.empty()) {
      return Resolved(section);
    }
    const auto& video = section.children.front().video;
    if (!video.has_value() || video->height <= 0) {
      return Resolved(section);
    }
    const std::string now =
        std::to_string(video->height) + "p " +
        (video->range == umbra::ui::QualityRange::kSdr ? "SDR" : "HDR");
    return input_->catalogue->Resolve(
        "menu.quality.now",
        {umbra::ui::TextArg{.name = "value", .value = now}});
  }

  struct ChipMetrics {
    float font = kSmallFont;
    float pad_x = 9;
    float pad_y = 4;
    float gap = kChipGap;
  };

  [[nodiscard]] ChipMetrics ChipsFor(bool footer) const {
    ChipMetrics chip;
    if (portrait_ && footer) {
      chip = {.font = kPortraitSpeedFont,
              .pad_x = 6,
              .pad_y = 4,
              .gap = kTightChipGap};
    }
    if (touch_) {
      chip.pad_x = portrait_ ? 11.0F : 13.0F;
      chip.pad_y = 13;
    }
    return chip;
  }

  [[nodiscard]] static float ChipHeight(const ChipMetrics& chip) {
    return (chip.font * kLineHeight) + (2.0F * chip.pad_y);
  }

  [[nodiscard]] std::vector<MenuRowLayout> Chips(const MenuNode& section,
                                                 std::int32_t at,
                                                 const ChipMetrics& chip) {
    std::vector<MenuRowLayout> chips;
    for (std::size_t index = 0; index < section.children.size(); ++index) {
      const MenuNode& node = section.children[index];
      MenuRowLayout row =
          Row(node, {.section = at, .item = static_cast<std::int32_t>(index)},
              MenuRowShape::kChip);
      row.label = Text(ChoiceLabel(node, section), chip.font);
      Fit(row.label, Content() - (2 * (chip.pad_x)));
      row.hit = {0, 0, WidthOf(row.label) + (2 * (chip.pad_x)),
                 ChipHeight(chip)};
      chips.push_back(std::move(row));
    }
    return chips;
  }

  static float RunWidth(const std::vector<MenuRowLayout>& chips, float gap) {
    float width = 0;
    for (const MenuRowLayout& chip : chips) {
      width += chip.hit.width + gap;
    }
    return chips.empty() ? 0 : width - gap;
  }

  void Put(MenuRowLayout row, float x, float y) {
    row.hit.x = x;
    row.hit.y = y;
    Set(row.label, x + ((row.hit.width - WidthOf(row.label)) / 2), y,
        row.hit.height);
    menu_.rows.push_back(std::move(row));
  }

  void Flow(std::vector<MenuRowLayout> chips, float left, float width,
            float gap) {
    float x = left;
    float y = y_;
    float height = 0;
    for (MenuRowLayout& chip : chips) {
      height = chip.hit.height;
      if (x > left && x + chip.hit.width > left + width + kFitTolerance) {
        x = left;
        y += height + gap;
      }
      const float used = chip.hit.width;
      Put(std::move(chip), x, y);
      x += used + gap;
    }
    y_ = y + height;
  }

  [[nodiscard]] static float SegmentFont() { return kSmallFont; }

  [[nodiscard]] float SegmentHeight() const {
    float pad_y = drawer_ ? 3.0F : 4.0F;
    if (touch_) {
      pad_y = 13.0F;
    }
    return (SegmentFont() * kLineHeight) + (2.0F * pad_y) +
           (2.0F * kSegmentPad);
  }

  void Segments(const MenuNode& section, std::int32_t at, const Rect& box) {
    Plate(box, kSegmentOuterCorner, kSegmentFill);
    const auto count = static_cast<float>(section.children.size());
    const float gap = kSegmentPad;
    const float width = (box.width - (2 * gap) - (gap * (count - 1))) / count;
    float x = box.x + gap;
    for (std::size_t index = 0; index < section.children.size(); ++index) {
      const MenuNode& node = section.children[index];
      MenuRowLayout row =
          Row(node, {.section = at, .item = static_cast<std::int32_t>(index)},
              MenuRowShape::kSegment);
      std::string label = Resolved(node);
      if (drawer_ && section.id == kSpeedSection) {
        label = std::string(WithoutTimes(label));
      }
      row.label = Text(std::move(label), SegmentFont());
      Fit(row.label, width - gap);
      row.hit = {0, 0, width, box.height - (2 * gap)};
      Put(std::move(row), x, box.y + gap);
      x += width + gap;
    }
  }

  void Opener(const MenuNode& section, std::int32_t at, const Rect& box) {
    Plate(box, kSegmentOuterCorner, kSegmentFill);
    const float gap = kSegmentPad;
    MenuRowLayout row =
        Row(section, {.section = -1, .item = at}, MenuRowShape::kOpener);
    row.hit = box.Inflated(-gap);
    std::string chosen;
    for (const MenuNode& child : section.children) {
      if (child.selected) {
        chosen = Resolved(child);
      }
    }
    row.label = Text(std::move(chosen), SegmentFont());
    const float inset = 8.0F;
    const float side = kChevron;
    Fit(row.label, row.hit.width - (2 * inset) - side - kHeaderGap);
    Set(row.label, row.hit.x + inset, row.hit.y, row.hit.height);
    row.trailing =
        MenuGlyph{.box = {row.hit.Right() - inset - side,
                          row.hit.Centre().y - (side / 2), side, side},
                  .icon = mirrored_ ? IconId::kBack : IconId::kChevron};
    menu_.rows.push_back(std::move(row));
  }

  void Field(const MenuNode& section, std::int32_t at, const Rect& box) {
    if (umbra::ui::OpensPage(section)) {
      Opener(section, at, box);
    } else {
      Segments(section, at, box);
    }
  }

  struct Sections {
    std::optional<std::int32_t> quality;
    std::optional<std::int32_t> picture;
    std::optional<std::int32_t> codec;
    std::optional<std::int32_t> audio;
    std::optional<std::int32_t> captions;
    std::optional<std::int32_t> speed;
    std::vector<std::int32_t> other;
    std::vector<std::int32_t> extra;
    std::vector<std::int32_t> footer;
  };

  static Sections Sorted(const MenuNode& root) {
    Sections sections;
    for (std::size_t index = 0; index < root.children.size(); ++index) {
      const MenuNode& node = root.children[index];
      const auto at = static_cast<std::int32_t>(index);
      if (node.id == kPipItem || node.id == kMuteItem) {
        sections.extra.push_back(at);
      } else if (node.kind != MenuItemKind::kSubmenu) {
        sections.footer.push_back(at);
      } else if (node.id == kQualitySection) {
        sections.quality = at;
      } else if (node.id == kPictureSection) {
        sections.picture = at;
      } else if (node.id == kCodecSection) {
        sections.codec = at;
      } else if (node.id == kAudioSection) {
        sections.audio = at;
      } else if (node.id == kCaptionsSection) {
        sections.captions = at;
      } else if (node.id == kSpeedSection) {
        sections.speed = at;
      } else {
        sections.other.push_back(at);
      }
    }
    return sections;
  }

  void Header(std::string text, float inset) {
    const float height = touch_ ? kTouchHeader : kHeader;
    TextBlock title = Text(std::move(text), kFont);
    Fit(title, Content() - (2 * inset) - kClose);
    Set(title, pad_x_ + inset, y_, height);
    menu_.title = std::move(title);
    y_ += height;
  }

  void Pair(const MenuNode& root, const std::optional<std::int32_t>& first,
            const std::optional<std::int32_t>& second) {
    std::vector<std::int32_t> present;
    for (const auto& at : {first, second}) {
      if (at.has_value()) {
        present.push_back(*at);
      }
    }
    if (present.empty()) {
      return;
    }
    const bool stacked = portrait_ || input_->viewport.width < kNarrowWidth;
    const auto columns = static_cast<std::size_t>(stacked ? 1 : present.size());
    const float gap = kColumnGap;
    const float width = (Content() - (gap * static_cast<float>(columns - 1))) /
                        static_cast<float>(columns);
    const float top = y_;
    float bottom = y_;
    for (std::size_t index = 0; index < present.size(); ++index) {
      const std::int32_t at = present[index];
      const MenuNode& section = root.children[static_cast<std::size_t>(at)];
      const std::size_t column = columns == 1 ? 0 : index;
      const float x = pad_x_ + (static_cast<float>(column) * (width + gap));
      if (columns == 1 && index > 0) {
        y_ = bottom + BlockGap();
      } else {
        y_ = columns == 1 ? y_ : top;
      }
      Label(Resolved(section), x, width);
      Field(section, at, {x, y_, width, SegmentHeight()});
      bottom = std::max(bottom, y_ + SegmentHeight());
    }
    y_ = bottom + BlockGap();
  }

  [[nodiscard]] MenuRowLayout Pill(const MenuNode& node, std::int32_t at) {
    MenuRowLayout row =
        Row(node, {.section = -1, .item = at}, MenuRowShape::kPill);
    row.command = node.id == kMuteItem || node.id == kStatisticsItem;
    row.label = Text(node.id == kStatisticsItem
                         ? input_->catalogue->Resolve("statistics.short", {})
                         : Resolved(node),
                     kSmallFont);
    const std::optional<IconId> icon = ItemIcon(node);
    const float pad = touch_ ? 14.0F : 11.0F;
    const float side = icon.has_value() ? kPillIcon + kPillGap : 0;
    Fit(row.label, Content() - (2 * pad) - side);
    const float height = std::max(
        ((kSmallFont * kLineHeight) + (2.0F * (touch_ ? 11.0F : 5.0F))),
        touch_ ? kTouchPill : 0.0F);
    row.hit = {0, 0, WidthOf(row.label) + (2 * pad) + side, height};
    if (icon.has_value()) {
      row.leading =
          MenuGlyph{.box = {0, 0, kPillIcon, kPillIcon}, .icon = *icon};
    }
    return row;
  }

  [[nodiscard]] std::optional<IconId> ItemIcon(const MenuNode& node) const {
    if (view_model_->menu.plugin) {
      return std::nullopt;
    }
    if (node.id == kStatisticsItem) {
      return IconId::kStats;
    }
    if (node.id == kPipItem) {
      return IconId::kPip;
    }
    if (node.id == kMuteItem) {
      return node.label_key == "control.unmute" ? IconId::kVolumeOff
                                                : IconId::kVolumeOn;
    }
    return std::nullopt;
  }

  void PutPill(MenuRowLayout row, float x, float y) {
    row.hit.x = x;
    row.hit.y = y;
    float label = x + ((row.hit.width - WidthOf(row.label)) / 2);
    if (row.leading.has_value()) {
      const float pad = touch_ ? 14.0F : 11.0F;
      row.leading->box.x = x + pad;
      row.leading->box.y = row.hit.Centre().y - (row.leading->box.height / 2);
      label = row.leading->box.Right() + kPillGap;
    }
    Set(row.label, label, y, row.hit.height);
    menu_.rows.push_back(std::move(row));
  }

  void Footer(const MenuNode& root, const Sections& sections) {
    if (!sections.speed.has_value() && sections.footer.empty()) {
      return;
    }
    const ChipMetrics chip = ChipsFor(true);
    std::vector<MenuRowLayout> pills;
    pills.reserve(sections.footer.size());
    for (const std::int32_t at : sections.footer) {
      pills.push_back(Pill(root.children[static_cast<std::size_t>(at)], at));
    }
    std::vector<MenuRowLayout> speeds;
    std::optional<TextBlock> label;
    if (sections.speed.has_value()) {
      const MenuNode& speed =
          root.children[static_cast<std::size_t>(*sections.speed)];
      speeds = Chips(speed, *sections.speed, chip);
      label = Text(Resolved(speed), kLabelFont);
    }
    const float gap = chip.gap;
    const float run = RunWidth(speeds, gap);
    const float leading = label.has_value() ? WidthOf(*label) : 0;
    const float trailing = RunWidth(pills, gap);
    const float spare = Content() - leading - run - trailing;
    const bool wraps = spare < 2 * kHeaderGap;
    float height = speeds.empty() ? 0 : ChipHeight(chip);
    for (const MenuRowLayout& pill : pills) {
      height = std::max(height, pill.hit.height);
    }
    if (label.has_value()) {
      const float line = wraps ? (kLabelFont * kLineHeight) : height;
      Set(*label, pad_x_, y_, line);
      menu_.texts.push_back(
          {.text = std::move(*label), .alpha = kLabelOpacity});
      if (wraps) {
        y_ += line + kHeaderGap;
      }
    }
    const float top = y_;
    float x = wraps ? pad_x_ : pad_x_ + leading + (spare / 2);
    for (MenuRowLayout& speed : speeds) {
      const float used = speed.hit.width;
      const float rows = speed.hit.height;
      if (x > pad_x_ && x + used > pad_x_ + Content() + kFitTolerance) {
        x = pad_x_;
        y_ += rows + gap;
      }
      Put(std::move(speed), x, y_ + ((height - rows) / 2));
      x += used + gap;
    }
    if (!pills.empty() && wraps && !speeds.empty()) {
      y_ += height + kHeaderGap;
    }
    float end = pad_x_ + Content() - trailing;
    for (MenuRowLayout& pill : pills) {
      const float used = pill.hit.width;
      const float rows = pill.hit.height;
      PutPill(std::move(pill), end, y_ + ((height - rows) / 2));
      end += used + gap;
    }
    y_ = std::max(y_, top) + height + BlockGap();
  }

  void Extras(const MenuNode& root, const Sections& sections) {
    if (sections.extra.empty()) {
      return;
    }
    const float gap = kPillGap;
    float x = pad_x_;
    float height = 0;
    for (const std::int32_t at : sections.extra) {
      MenuRowLayout pill =
          Pill(root.children[static_cast<std::size_t>(at)], at);
      height = pill.hit.height;
      if (x > pad_x_ && x + pill.hit.width > pad_x_ + Content()) {
        x = pad_x_;
        y_ += height + gap;
      }
      const float used = pill.hit.width;
      PutPill(std::move(pill), x, y_);
      x += used + gap;
    }
    y_ += height + BlockGap();
  }

  void PlaceSections(const MenuNode& root) {
    const Sections sections = Sorted(root);
    if (Headed()) {
      Header(input_->catalogue->Resolve("control.settings", {}), 4.0F);
      y_ += BlockGap();
    }
    const auto chips = [&](std::int32_t at) {
      const MenuNode& section = root.children[static_cast<std::size_t>(at)];
      const ChipMetrics chip = ChipsFor(false);
      Label(SectionTitle(section), pad_x_, Content());
      Flow(Chips(section, at, chip), pad_x_, Content(), (chip.gap));
      y_ += BlockGap();
    };
    if (sections.quality.has_value()) {
      chips(*sections.quality);
    }
    Pair(root, sections.picture, sections.codec);
    Pair(root, sections.audio, sections.captions);
    for (const std::int32_t at : sections.other) {
      chips(at);
    }
    Footer(root, sections);
    Extras(root, sections);
    y_ -= BlockGap();
  }

  [[nodiscard]] float RowHeight() const {
    if (touch_) {
      return kTouchRow;
    }
    return drawer_ ? kDrawerRow : kRow;
  }

  void Tag(MenuRowLayout& row, std::string text, float x) const {
    MenuTagLayout tag;
    tag.text = Text(std::move(text), kTagFont);
    tag.box = {x, 0, WidthOf(tag.text) + (2 * kTagPaddingX),
               ((kTagFont * 1.1F) + (2.0F * kTagPaddingY))};
    tag.box.y = row.hit.Centre().y - (tag.box.height / 2);
    Set(tag.text, x + kTagPaddingX, tag.box.y, tag.box.height);
    row.tag = std::move(tag);
  }

  void Item(MenuRowLayout row, const Rect& box, const std::string& label,
            std::string value, std::string tag) {
    row.hit = box;
    const float inset = kRowPadding;
    const float lead = inset + kCheckColumn + kRowGap;
    const float side = kIcon;
    const Rect mark{box.x + inset, box.Centre().y - (side / 2), side, side};
    if (const std::optional<IconId> icon = ItemIcon(*row.target)) {
      row.leading = MenuGlyph{.box = mark, .icon = *icon};
    } else if (row.selected) {
      row.leading = MenuGlyph{.box = mark, .icon = IconId::kCheck};
    }
    float room = box.width - lead - inset;
    if (!value.empty()) {
      TextBlock block = Text(std::move(value), kFont);
      Fit(block, room / 2);
      Set(block, box.Right() - inset - WidthOf(block), box.y, box.height);
      room -= WidthOf(block) + kRowGap;
      row.value = std::move(block);
    }
    row.label = Text(label, kFont);
    const float tagged = tag.empty() ? 0
                                     : WidthOf(Text(tag, kTagFont)) +
                                           (2 * kTagPaddingX) + kRowContentGap;
    Fit(row.label, room - tagged);
    Set(row.label, box.x + lead, box.y, box.height);
    if (row.action) {
      Set(row.label, box.Centre().x - (WidthOf(row.label) / 2), box.y,
          box.height);
    }
    if (!tag.empty()) {
      Tag(row, std::move(tag),
          box.x + lead + WidthOf(row.label) + kRowContentGap);
    }
    menu_.rows.push_back(std::move(row));
  }

  void Quality(const MenuNode& section, std::int32_t at) {
    y_ += 6.0F;
    Label(Resolved(section), pad_x_ + kRowPadding,
          Content() - (2 * kRowPadding));
    for (std::size_t index = 0; index < section.children.size(); ++index) {
      const MenuNode& node = section.children[index];
      const int height = node.video.has_value() ? node.video->height : 0;
      const bool automatic = index == 0;
      std::string value =
          automatic && height > 0 ? std::to_string(height) + "p" : "";
      std::string tag;
      if (!automatic && height == kFourK) {
        tag = "4K";
      } else if (!automatic && height == kFullHighDefinition) {
        tag = "HD";
      }
      Item(Row(node, {.section = at, .item = static_cast<std::int32_t>(index)},
               MenuRowShape::kRow),
           {pad_x_, y_, Content(), RowHeight()}, Resolved(node),
           std::move(value), std::move(tag));
      y_ += RowHeight();
    }
  }

  void Divider() {
    y_ += kDividerSpace;
    Plate({pad_x_ + kRowPadding, y_, Content() - (2 * kRowPadding), 1}, 0,
          kRuleFill);
    y_ += 1 + kDividerSpace;
  }

  void Line(const MenuNode& section, std::int32_t at) {
    const float inset = kRowPadding;
    const float height = SegmentHeight() + (2 * 3.0F);
    const float width =
        std::min(kDrawerSegments, Content() - (2 * inset) - 60.0F);
    TextBlock label = Text(Resolved(section), kLabelFont);
    Fit(label, Content() - (2 * inset) - width - kDrawerLineGap);
    Set(label, pad_x_ + inset, y_, height);
    menu_.texts.push_back({.text = std::move(label), .alpha = kLabelOpacity});
    Field(section, at,
          {pad_x_ + Content() - inset - width, y_ + 3.0F, width,
           SegmentHeight()});
    y_ += height;
  }

  void PlaceDrawer(const MenuNode& root) {
    const Sections sections = Sorted(root);
    Header(input_->catalogue->Resolve("control.settings", {}), kRowPadding);
    if (sections.quality.has_value()) {
      Quality(root.children[static_cast<std::size_t>(*sections.quality)],
              *sections.quality);
      Divider();
    }
    std::vector<std::int32_t> lines;
    for (const auto& at : {sections.picture, sections.codec, sections.audio,
                           sections.captions, sections.speed}) {
      if (at.has_value()) {
        lines.push_back(*at);
      }
    }
    lines.insert(lines.end(), sections.other.begin(), sections.other.end());
    for (const std::int32_t at : lines) {
      Line(root.children[static_cast<std::size_t>(at)], at);
    }
    std::vector<std::int32_t> rows = sections.extra;
    rows.insert(rows.end(), sections.footer.begin(), sections.footer.end());
    if (!rows.empty()) {
      Divider();
      for (const std::int32_t at : rows) {
        const MenuNode& node = root.children[static_cast<std::size_t>(at)];
        MenuRowLayout row =
            Row(node, {.section = -1, .item = at}, MenuRowShape::kRow);
        row.command = node.id == kMuteItem || node.id == kStatisticsItem;
        Item(std::move(row), {pad_x_, y_, Content(), RowHeight()},
             Resolved(node), "", "");
        y_ += RowHeight();
      }
    }
  }

  void PlacePage(const MenuNode& page) {
    const float height = touch_ ? kTouchHeader : kHeader;
    const float inset = drawer_ ? kRowPadding : 4.0F;
    MenuRowLayout header;
    header.header = true;
    header.target = Shared(page);
    header.hit = {pad_x_, y_, Content() - kClose, height};
    const float side = kHeaderIcon;
    header.leading = MenuGlyph{
        .box = {pad_x_ + inset, y_ + ((height - side) / 2), side, side},
        .icon = mirrored_ ? IconId::kChevron : IconId::kBack};
    header.label = Text(Resolved(page), kFont);
    const float lead = inset + side + kHeaderGap;
    Fit(header.label, header.hit.width - lead);
    Set(header.label, pad_x_ + lead, y_, height);
    menu_.rows.push_back(std::move(header));
    y_ += height + (drawer_ ? 0.0F : 4.0F);
    if (!page.body.empty()) {
      Paragraph(page.body, pad_x_, Content());
    }
    if (page.percentage.has_value()) {
      Label(MenuPercent(*input_->catalogue, *page.percentage), pad_x_,
            Content(), true);
    }
    const bool stacked = drawer_ || portrait_;
    const std::size_t columns = stacked ? 1 : 2;
    const float gap = kPageColumnGap;
    const float width = (Content() - (gap * static_cast<float>(columns - 1))) /
                        static_cast<float>(columns);
    for (std::size_t index = 0; index < page.children.size(); ++index) {
      const MenuNode& node = page.children[index];
      const std::size_t column = index % columns;
      MenuRowLayout row;
      row.target = Shared(node);
      row.item = static_cast<std::int32_t>(index);
      row.shape = MenuRowShape::kRow;
      row.selected = node.selected && (node.kind == MenuItemKind::kChoice ||
                                       node.kind == MenuItemKind::kToggle);
      row.action = node.action;
      row.disabled = node.disabled;
      row.highlighted = index == view_model_->menu.highlighted;
      Item(std::move(row),
           {pad_x_ + (static_cast<float>(column) * (width + gap)), y_, width,
            RowHeight()},
           Resolved(node), Answer(node), "");
      if (column == columns - 1 || index + 1 == page.children.size()) {
        y_ += RowHeight() + gap;
      }
    }
    y_ -= gap;
  }

  [[nodiscard]] float BottomOffset() const {
    const auto& regions = view_model_->layout.regions;
    const auto bottom = std::ranges::find(regions, "bottom",
                                          &umbra::ui::LayoutRegionView::name);
    const std::size_t rows = bottom == regions.end() ? 0 : bottom->rows.size();
    const auto& seek_bar = view_model_->seek_bar;
    const bool fixed_live =
        seek_bar.live &&
        seek_bar.window_end_us - seek_bar.window_start_us < kRewindWindowUs;
    return rows >= 2 && !fixed_live ? kSheetTallBottom : kSheetBottom;
  }

  [[nodiscard]] Rect Frame(float content) const {
    const auto [width, height] = input_->viewport;
    if (Full()) {
      return {0, 0, width, height};
    }
    if (portrait_) {
      const float inset = kPortraitInset;
      const float tall = std::min(content, height * kPortraitHeight);
      return {inset, height - inset - tall, width_, tall};
    }
    const float x = mirrored_ ? 0 : width - width_;
    if (drawer_) {
      return {x, 0, width_, height};
    }
    const float bar = television_ ? kTelevisionBar : 1.0F;
    const float end = kSheetEnd * bar;
    const float rest = compact_ ? kCompactInset : BottomOffset() * bar;
    const float room = height - rest - (compact_ ? kCompactInset : kSheetTop);
    const float tall = std::min(content, std::max(0.0F, room));
    return {mirrored_ ? end : width - end - width_, height - rest - tall,
            width_, tall};
  }

  [[nodiscard]] float ScrollFor(float content, float view) const {
    float offset = 0;
    for (const MenuRowLayout& row : menu_.rows) {
      if (row.highlighted) {
        offset = std::max(offset, row.hit.Bottom() + pad_bottom_ - view);
      }
    }
    return std::clamp(offset, 0.0F, std::max(0.0F, content - view));
  }

  void Move(Rect& box, Point by) const {
    if (mirrored_) {
      box.x = width_ - box.x - box.width;
    }
    box = {Snapped(box.x + by.x), Snapped(box.y + by.y), Snapped(box.width),
           Snapped(box.height)};
  }

  void Move(TextBlock& block, Point by) const {
    if (mirrored_) {
      block.origin.x = width_ - block.origin.x - WidthOf(block);
    }
    block.origin = {block.origin.x + by.x, block.origin.y + by.y};
  }

  void Settle() {
    const float content = y_ + pad_bottom_;
    const Rect panel = Frame(content);
    const float scroll = ScrollFor(content, panel.height);
    const Point by{panel.x, panel.y - scroll};
    for (MenuRowLayout& row : menu_.rows) {
      Move(row.hit, by);
      Move(row.label, by);
      if (row.value) {
        Move(*row.value, by);
      }
      if (row.tag) {
        Move(row.tag->box, by);
        Move(row.tag->text, by);
      }
      if (row.leading) {
        Move(row.leading->box, by);
      }
      if (row.trailing) {
        Move(row.trailing->box, by);
      }
      const float top = std::max(row.hit.y, panel.y);
      const float bottom = std::min(row.hit.Bottom(), panel.Bottom());
      row.hit.y = top;
      row.hit.height = std::max(0.0F, bottom - top);
    }
    for (MenuPlate& plate : menu_.plates) {
      Move(plate.box, by);
    }
    for (MenuText& text : menu_.texts) {
      Move(text.text, by);
    }
    if (menu_.title) {
      Move(*menu_.title, by);
    }
    menu_.panel = panel;
    menu_.full_player = Full();
    menu_.more_below = content - scroll > panel.height + kFitTolerance;
    const bool covers = Full() || portrait_;
    float aside = drawer_ ? kDrawerWidth : kSheetWidth;
    if (covers) {
      aside = 0;
    }
    menu_.look = MenuPanelLook{
        .kind = drawer_ ? MenuLookKind::kDrawer : MenuLookKind::kSheet,
        .scale = 1,
        .corner = Full() || (drawer_ && !portrait_) ? 0 : kCorner,
        .captions_aside = aside,
        .television = television_};
    if (Headed()) {
      const float side = kClose;
      const float icon = kCloseIcon;
      const Rect box{
          mirrored_ ? panel.x + kCloseEnd : panel.Right() - kCloseEnd - side,
          panel.y + kCloseEnd - scroll, side, side};
      menu_.close = MenuCloseLayout{.hit = box.Inflated(kCloseReach),
                                    .glyph = {},
                                    .icon = box.Inflated((icon - side) / 2)};
    }
  }

  const LayoutInput* input_;
  const umbra::ui::ViewModel* view_model_;
  bool drawer_;
  bool television_;
  bool mirrored_;
  bool touch_;
  bool portrait_;
  bool small_;
  bool compact_;
  float width_ = 0;
  float pad_x_ = 0;
  float pad_top_ = 0;
  float pad_bottom_ = 0;
  float y_ = 0;
  MenuLayout menu_;
};

struct Painting {
  const MenuPanelLook* look = nullptr;
  const Style* style = nullptr;
  const Interaction* interaction = nullptr;
  float alpha = 1;
};

void PaintBlock(DrawList& list, const TextBlock& block, const Rgba& colour,
                bool bold = false) {
  float x = block.origin.x;
  for (const ShapedGlyph& glyph : block.shaped.glyphs) {
    list.DrawGlyph(
        glyph.glyph,
        Point{x + (glyph.x_offset * block.font_size),
              block.origin.y - (glyph.y_offset * block.font_size)},
        block.font_size, colour, glyph.face_id,
        GlyphStyle{.bold = bold, .italic = false, .sideways = false});
    x += glyph.x_advance * block.font_size;
  }
}

float Radius(const MenuRowLayout& row, float scale) {
  if (row.shape == MenuRowShape::kChip || row.shape == MenuRowShape::kPill) {
    return row.hit.height / 2;
  }
  if (row.shape == MenuRowShape::kRow) {
    return kRowCorner * scale;
  }
  return kSegmentCorner * scale;
}

const ButtonColours& RowButton(const Style& style, bool disabled, bool focused,
                               bool hovered) {
  if (disabled) {
    return style.disabled;
  }
  if (focused) {
    return style.focus;
  }
  if (hovered) {
    return style.hover;
  }
  return style.idle;
}

void PaintFill(DrawList& list, const MenuRowLayout& row, const Painting& paint,
               bool hovered, bool focused) {
  const float radius = Radius(row, paint.look->scale);
  const float alpha =
      paint.alpha * (row.disabled ? paint.style->disabled_opacity : 1.0F);
  if (row.action) {
    const ButtonColours& button =
        RowButton(*paint.style, row.disabled, focused, hovered);
    list.FillRoundedRect(row.hit, radius, Scaled(button.background, alpha));
    list.StrokeRoundedRect(row.hit, radius, 1,
                           Scaled(button.foreground, alpha));
    return;
  }
  if (focused && paint.look->television) {
    list.FillRoundedRect(row.hit, radius, Scaled(kInk, alpha));
    return;
  }
  switch (row.shape) {
    case MenuRowShape::kChip:
      list.FillRoundedRect(
          row.hit, radius,
          Scaled(kInk, alpha * (row.selected ? 1.0F : kChipFill)));
      break;
    case MenuRowShape::kSegment:
      if (row.selected) {
        list.FillRoundedRect(
            row.hit, radius,
            Scaled(kInk,
                   alpha * (paint.look->television ? kQuietSelected : 1.0F)));
      }
      break;
    case MenuRowShape::kPill:
      list.FillRoundedRect(row.hit, radius, Scaled(kInk, alpha * kPillFill));
      break;
    case MenuRowShape::kRow:
    case MenuRowShape::kOpener:
    case MenuRowShape::kBar:
      if (hovered) {
        list.FillRoundedRect(row.hit, radius, Scaled(kInk, alpha * kHoverFill));
      }
      break;
  }
}

Rgba RowInk(const MenuRowLayout& row, const Painting& paint, bool hovered,
            bool focused, bool television) {
  const bool filled = (row.shape == MenuRowShape::kChip ||
                       (row.shape == MenuRowShape::kSegment && !television)) &&
                      row.selected;
  if (row.action) {
    return RowButton(*paint.style, row.disabled, focused, hovered).foreground;
  }
  if (row.disabled) {
    return paint.style->plugin_choice_disabled;
  }
  return filled || (focused && television) ? kInkOnLight : kInk;
}

void PaintLeadingIcon(DrawList& list, const MenuRowLayout& row,
                      const MenuPageMotion& motion, const Rgba& ink,
                      float alpha) {
  if (!row.leading) {
    return;
  }
  const bool pops = row.selected && motion.check_scale != 1 &&
                    row.leading->icon == IconId::kCheck;
  if (pops) {
    const Point centre = row.leading->box.Centre();
    list.PushMotion(Affine{.a = motion.check_scale,
                           .b = 0,
                           .c = 0,
                           .d = motion.check_scale,
                           .e = centre.x * (1 - motion.check_scale),
                           .f = centre.y * (1 - motion.check_scale)},
                    motion.check_opacity);
  }
  list.DrawIcon(row.leading->box, row.leading->icon, Scaled(ink, alpha));
  if (pops) {
    list.PopMotion();
  }
}

Rgba RowAnswerColour(const MenuRowLayout& row, const Style& style,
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

void PaintRowText(DrawList& list, const MenuRowLayout& row,
                  const Painting& paint, const MenuPageMotion& motion,
                  const Rgba& ink, float alpha, float scale) {
  PaintLeadingIcon(list, row, motion, ink, alpha);
  PaintBlock(list, row.label, Scaled(ink, alpha), row.header);
  if (row.value) {
    const Rgba answer = RowAnswerColour(row, *paint.style, ink);
    PaintBlock(list, *row.value, Scaled(answer, alpha * kValueOpacity));
  }
  if (row.tag) {
    list.FillRoundedRect(row.tag->box, kTagCorner * scale,
                         Scaled(ink, alpha * kTagFill));
    PaintBlock(list, row.tag->text, Scaled(ink, alpha), true);
  }
  if (row.trailing) {
    list.DrawIcon(row.trailing->box, row.trailing->icon,
                  Scaled(ink, alpha * kValueOpacity));
  }
}

void PaintRow(DrawList& list, const MenuRowLayout& row, const Painting& paint,
              bool hovered, bool focused, const MenuPageMotion& motion) {
  if (row.hit.Empty()) {
    return;
  }
  const bool television = paint.look->television;
  const float alpha =
      paint.alpha * (row.disabled ? paint.style->disabled_opacity : 1.0F);
  const float scale = paint.look->scale;
  const bool grows =
      television && focused &&
      (row.shape == MenuRowShape::kChip || row.shape == MenuRowShape::kPill);
  if (grows) {
    const Point centre = row.hit.Centre();
    list.PushMotion(Affine{.a = kTelevisionGrow,
                           .b = 0,
                           .c = 0,
                           .d = kTelevisionGrow,
                           .e = centre.x * (1 - kTelevisionGrow),
                           .f = centre.y * (1 - kTelevisionGrow)},
                    1);
  }
  PaintFill(list, row, paint, hovered, focused);
  const Rgba ink = RowInk(row, paint, hovered, focused, television);
  PaintRowText(list, row, paint, motion, ink, alpha, scale);
  if (focused && !television) {
    const float reach = (kRingOffset + kRing) * scale;
    list.StrokeRoundedRect(row.hit.Inflated(reach), Radius(row, scale) + reach,
                           kRing * scale,
                           Scaled(paint.style->focus_ring, alpha));
  }
  if (grows) {
    list.PopMotion();
  }
}

void PaintContent(DrawList& list, const MenuLayout& menu, const Painting& paint,
                  const MenuPageMotion& motion) {
  for (const MenuPlate& plate : menu.plates) {
    list.FillRoundedRect(plate.box, plate.radius,
                         Scaled(kInk, paint.alpha * plate.alpha));
  }
  for (const MenuText& text : menu.texts) {
    PaintBlock(list, text.text,
               Scaled(text.emphasis ? paint.style->plugin_result : kInk,
                      paint.alpha * text.alpha));
  }
  if (menu.title) {
    PaintBlock(list, *menu.title, Scaled(kInk, paint.alpha), true);
  }
  const bool hovering = paint.interaction->menu_row.has_value();
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    PaintRow(list, row, paint,
             hovering && *paint.interaction->menu_row == index,
             !hovering && row.highlighted &&
                 (paint.look->television || paint.interaction->keyboard),
             motion);
  }
}

void PaintBackground(DrawList& list, const MenuLayout& menu, const Rect& panel,
                     const MenuPanelLook& look, float alpha, bool glass) {
  if (look.kind == MenuLookKind::kDrawer) {
    list.FillRoundedRect(panel, look.corner, Scaled(kDrawerFill, alpha));
    return;
  }
  if (menu.full_player) {
    list.FillRoundedRect(panel, 0, Scaled(kSheetSmall, alpha));
    return;
  }
  list.DrawSoftShadow(SoftShadowCommand{.rect = panel,
                                        .radius = look.corner,
                                        .offset = kShadowOffset * look.scale,
                                        .sigma = kShadowSigma * look.scale,
                                        .alpha = kShadowOpacity * alpha});
  if (glass) {
    list.DrawGlass(GlassCommand{.rect = panel,
                                .filter = {},
                                .blur_radius = kBlur * look.scale,
                                .tint = kGlassTint,
                                .fallback = kSheetSolid,
                                .opacity = alpha,
                                .radius = look.corner});
  } else {
    list.FillRoundedRect(panel, look.corner, Scaled(kSheetSolid, alpha));
  }
  list.StrokeRoundedRect(panel, look.corner, look.scale,
                         Scaled(kInk, alpha * kEdge));
}

void PaintFadeBelow(DrawList& list, const Rect& panel, const Rgba& colour,
                    float alpha, float height) {
  const float fade = std::min(panel.height, height);
  const float top = panel.Bottom() - fade;
  for (int step = 0; static_cast<float>(step) * kFadeStrip < fade; ++step) {
    const float offset = static_cast<float>(step) * kFadeStrip;
    const float strip = std::min(kFadeStrip, fade - offset);
    list.FillRoundedRect(
        Rect{panel.x, top + offset, panel.width, strip}, 0,
        Scaled(colour, alpha * 0.8F * ((offset + (strip / 2)) / fade)));
  }
}

float Progress(const CubicBezier& curve, float ms, float duration) {
  return EvaluateEasing(curve, std::clamp(ms / duration, 0.0F, 1.0F));
}

float Between(float from, float to, float progress) {
  return from + ((to - from) * progress);
}

}

bool IsSheetMenu(const std::optional<MenuLayout>& menu) {
  return menu.has_value() && menu->look.has_value() &&
         (menu->look->kind == MenuLookKind::kSheet ||
          menu->look->kind == MenuLookKind::kDrawer);
}

std::optional<MenuLayout> PlaceSheetMenu(const LayoutInput& input) {
  return SheetMenu(input).Place();
}

void PoseSheetOpening(float ms, const MenuLayout& menu, float way,
                      MenuPose& pose) {
  if (!menu.look.has_value()) {
    return;
  }
  const MenuPanelLook& look = *menu.look;
  if (look.kind == MenuLookKind::kDrawer) {
    pose.scale = 1;
    pose.opacity = 1;
    pose.shift_x =
        way * menu.panel.width * (1 - Progress(kEnterEase, ms, kDrawerEnterMs));
    return;
  }
  const float entered = Progress(kEnterEase, ms, kSheetEnterMs);
  pose.opacity = entered;
  pose.scale = Between(kSheetEnterScale, 1, entered);
  pose.shift_y = kSheetEnterRise * look.scale * (1 - entered);
}

void PoseSheetClosing(float ms, const MenuLayout& menu, float way,
                      MenuPose& pose) {
  if (!menu.look.has_value()) {
    return;
  }
  const MenuPanelLook& look = *menu.look;
  const float left = Progress(kLeaveEase, ms, kLeaveMs);
  if (look.kind == MenuLookKind::kDrawer) {
    pose.scale = 1;
    pose.opacity = 1;
    pose.shift_x = way * menu.panel.width * left;
    return;
  }
  pose.opacity = 1 - left;
  pose.scale = Between(1, kSheetLeaveScale, left);
  pose.shift_y = kSheetLeaveRise * look.scale * left;
}

void PaintSheetMenu(DrawList& list, const MenuLayout& menu, const Style& style,
                    const Interaction& interaction, float alpha,
                    const MenuPageMotion& motion, bool glass) {
  if (!menu.look.has_value()) {
    return;
  }
  const MenuPanelLook& look = *menu.look;
  Rect panel = menu.panel;
  if (motion.height.has_value() && look.kind == MenuLookKind::kSheet &&
      !menu.full_player) {
    panel.y = panel.Bottom() - *motion.height;
    panel.height = *motion.height;
  }
  PaintBackground(list, menu, panel, look, alpha, glass);
  list.PushClip(panel);
  const float lift = panel.y - menu.panel.y;
  const Painting paint{.look = &look,
                       .style = &style,
                       .interaction = &interaction,
                       .alpha = alpha};
  if (motion.past != nullptr && motion.past->look.has_value()) {
    Interaction calm = interaction;
    calm.menu_row.reset();
    calm.keyboard = false;
    list.PushMotion(
        Affine::Translation(motion.past_shift, panel.y - motion.past->panel.y),
        motion.past_opacity);
    PaintContent(list, *motion.past,
                 Painting{.look = &*motion.past->look,
                          .style = &style,
                          .interaction = &calm,
                          .alpha = alpha},
                 MenuPageMotion{});
    list.PopMotion();
  }
  list.PushMotion(Affine::Translation(motion.shift, lift), motion.opacity);
  PaintContent(list, menu, paint, motion);
  list.PopMotion();
  if (menu.more_below) {
    PaintFadeBelow(
        list, panel,
        look.kind == MenuLookKind::kDrawer ? kDrawerFill : kSheetSolid, alpha,
        kFade * look.scale);
  }
  if (menu.close && menu.close->icon) {
    Rect close = *menu.close->icon;
    close.y += lift;
    list.DrawIcon(close, IconId::kClose, Scaled(kInk, alpha));
  }
  list.PopClip();
}

}
