#include "lux/desktop_ui/compose.h"

#include <SheenBidi/SBAlgorithm.h>
#include <SheenBidi/SBBase.h>
#include <SheenBidi/SBCodepointSequence.h>
#include <SheenBidi/SBLine.h>
#include <SheenBidi/SBParagraph.h>
#include <SheenBidi/SBRun.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <ratio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lux/desktop_ui/ad_bar.h"
#include "lux/desktop_ui/ad_motion.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/caption_look.h"
#include "lux/desktop_ui/caption_motion.h"
#include "lux/desktop_ui/chapter_gaps.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/error_style.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/line_pointing.h"
#include "lux/desktop_ui/live_ended_style.h"
#include "lux/desktop_ui/loading_ring.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/seek_preview.h"
#include "lux/desktop_ui/skip_feedback.h"
#include "lux/desktop_ui/skip_style.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/statistics_style.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/theme_animator.h"
#include "lux/desktop_ui/up_next.h"
#include "lux/desktop_ui/up_next_style.h"
#include "lux/desktop_ui/vector_pose.h"
#include "lux/desktop_ui/volume_slider.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/system_fonts.h"
#include "umbra/observability/log.h"
#include "umbra/player/text_track.h"
#include "umbra/text/caption_avoidance.h"
#include "umbra/text/caption_layout.h"
#include "umbra/text/layout.h"
#include "umbra/text/vertical_orientation.h"
#include "umbra/theme/replay_defaults.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr float kErrorChevronTurn = std::numbers::pi_v<float> / 2;
constexpr std::string_view kListStyle = "list";
constexpr std::string_view kSheetStyle = "sheet";
constexpr std::string_view kDrawerStyle = "drawer";

using umbra::ui::ControlId;
using umbra::ui::ControlView;
using umbra::ui::Micros;

constexpr Rgba kReplayShade{
    umbra::theme::kReplayShade[0], umbra::theme::kReplayShade[1],
    umbra::theme::kReplayShade[2], umbra::theme::kReplayShade[3]};
constexpr Rgba kReplayForeground{1, 1, 1, 1};

struct Window {
  Micros start = 0;
  Micros end = 0;
};

int RegionId(const std::string& name, std::vector<std::string>& regions) {
  if (name.empty()) {
    return 0;
  }
  auto region = std::ranges::find(regions, name);
  if (region == regions.end()) {
    regions.push_back(name);
    region = std::prev(regions.end());
  }
  return static_cast<int>(region - regions.begin()) + 1;
}

Rgba CaptionColour(Rgba color,
                   const std::optional<penumbra::CaptionColor>& preference,
                   const std::optional<double>& opacity) {
  if (preference.has_value()) {
    constexpr auto kChannelMax =
        static_cast<float>(std::numeric_limits<std::uint8_t>::max());
    color.red = static_cast<float>(preference->red) / kChannelMax;
    color.green = static_cast<float>(preference->green) / kChannelMax;
    color.blue = static_cast<float>(preference->blue) / kChannelMax;
  }
  if (opacity.has_value() && std::isfinite(*opacity) && *opacity >= 0 &&
      *opacity <= 1) {
    color.alpha = static_cast<float>(*opacity);
  } else if (opacity.has_value()) {
    LUX_LOG_EVERY_MS(kText, kWarning, kCaptionDiagnosticIntervalMs)
        << "Invalid caption opacity preference";
  }
  return color;
}

std::vector<const umbra::player::TextCue*> ActiveCaptions(
    const FrameInput& input) {
  std::vector<const umbra::player::TextCue*> active_cues;
  const double media_time = static_cast<double>(input.media_time_us) / 1.0e6;
  for (const auto& cue : *input.captions) {
    if (media_time < cue.start_time || media_time >= cue.end_time) {
      continue;
    }
    active_cues.push_back(&cue);
  }
  return active_cues;
}

std::string_view CueLanguage(const FrameInput& input,
                             const umbra::player::TextCue& cue) {
  const auto index = static_cast<std::size_t>(&cue - input.captions->data());
  return index < input.caption_languages.size()
             ? std::string_view(input.caption_languages[index])
             : std::string_view();
}

double RunSizeFactor(const umbra::player::TextCue& cue, const Rect& ass_area) {
  if (!std::isfinite(ass_area.height) || ass_area.height <= 0) {
    return 1.0;
  }
  if (cue.ass_placement != umbra::player::AssCuePlacement::kNotAss &&
      std::isfinite(cue.ass_script_height) && cue.ass_script_height > 0) {
    return static_cast<double>(ass_area.height) / cue.ass_script_height;
  }
  if (std::isfinite(cue.font_size_basis_height) &&
      cue.font_size_basis_height > 0) {
    return static_cast<double>(ass_area.height) / cue.font_size_basis_height;
  }
  return 1.0;
}

float CaptionFontSize(const FrameInput& input, const Style& style) {
  const auto& placement = input.layout->captions;
  return placement.has_value()
             ? std::min(style.font_caption,
                        placement->text.value_or(style.font_caption))
             : style.font_caption;
}

double LargestCaptionSize(
    const std::vector<const umbra::player::TextCue*>& active_cues,
    const Style& style, double max_size, const Rect& ass_area) {
  double largest_size =
      std::max(static_cast<double>(style.font_caption),
               static_cast<double>(style.large + style.medium));
  for (const auto* cue : active_cues) {
    const double factor = RunSizeFactor(*cue, ass_area);
    for (const auto& run : cue->runs) {
      const double size = run.font_size * factor;
      if (std::isfinite(size) && size > 0 && size <= max_size) {
        largest_size = std::max(largest_size, size);
      }
    }
  }
  return largest_size;
}

float CaptionScale(const penumbra::CaptionPreferences& preferences,
                   double largest_size, double max_size) {
  if (!preferences.font_size_scale.has_value()) {
    return 1.0F;
  }
  const double requested_scale = *preferences.font_size_scale;
  if (std::isfinite(requested_scale) &&
      requested_scale >= std::numeric_limits<float>::min() &&
      requested_scale <= max_size / largest_size) {
    return static_cast<float>(requested_scale);
  }
  LUX_LOG_EVERY_MS(kText, kWarning, kCaptionDiagnosticIntervalMs)
      << "Invalid or unsupported caption font size scale";
  return 1.0F;
}

float ArgbChannel(std::uint32_t argb, int shift) {
  constexpr auto kChannelMax =
      static_cast<float>(std::numeric_limits<std::uint8_t>::max());
  const auto channel =
      (argb >> shift) & std::numeric_limits<std::uint8_t>::max();
  return static_cast<float>(channel) / kChannelMax;
}

Rgba CaptionRunColour(const umbra::player::StyledTextRun& run, const Rgba& base,
                      const penumbra::CaptionPreferences& preferences) {
  constexpr int kChannelBits = std::numeric_limits<std::uint8_t>::digits;
  constexpr int kBlueShift = 0;
  constexpr int kGreenShift = kChannelBits;
  constexpr int kRedShift = kGreenShift + kChannelBits;
  constexpr int kAlphaShift = kRedShift + kChannelBits;
  const std::uint32_t argb = run.foreground_argb;
  const Rgba author_colour =
      run.has_foreground_color
          ? Rgba{ArgbChannel(argb, kRedShift), ArgbChannel(argb, kGreenShift),
                 ArgbChannel(argb, kBlueShift), ArgbChannel(argb, kAlphaShift)}
          : base;
  return CaptionColour(author_colour, preferences.text_color,
                       preferences.text_opacity);
}

std::optional<Rgba> CaptionRunBackground(
    const umbra::player::StyledTextRun& run,
    const penumbra::CaptionPreferences& preferences) {
  constexpr int kChannelBits = std::numeric_limits<std::uint8_t>::digits;
  constexpr int kBlueShift = 0;
  constexpr int kGreenShift = kChannelBits;
  constexpr int kRedShift = kGreenShift + kChannelBits;
  constexpr int kAlphaShift = kRedShift + kChannelBits;
  if (!run.has_background_color || preferences.background_color.has_value() ||
      preferences.background_opacity.has_value()) {
    return std::nullopt;
  }
  const std::uint32_t argb = run.background_argb;
  return Rgba{ArgbChannel(argb, kRedShift), ArgbChannel(argb, kGreenShift),
              ArgbChannel(argb, kBlueShift), ArgbChannel(argb, kAlphaShift)};
}

Rgba RgbaOfArgb(std::uint32_t argb) {
  constexpr int kChannelBits = std::numeric_limits<std::uint8_t>::digits;
  constexpr int kBlueShift = 0;
  constexpr int kGreenShift = kChannelBits;
  constexpr int kRedShift = kGreenShift + kChannelBits;
  constexpr int kAlphaShift = kRedShift + kChannelBits;
  return Rgba{ArgbChannel(argb, kRedShift), ArgbChannel(argb, kGreenShift),
              ArgbChannel(argb, kBlueShift), ArgbChannel(argb, kAlphaShift)};
}

struct CaptionMark {
  umbra::player::TextEmphasisStyle style =
      umbra::player::TextEmphasisStyle::kFilled;
  umbra::player::TextEmphasisSymbol symbol =
      umbra::player::TextEmphasisSymbol::kCircle;
  umbra::player::TextEmphasisPosition position =
      umbra::player::TextEmphasisPosition::kOutside;
  std::optional<Rgba> colour;
};

std::optional<CaptionMark> CaptionMarkOf(
    const umbra::player::StyledTextRun& run) {
  using umbra::player::TextEmphasisStyle;
  const umbra::player::TextEmphasis& emphasis = run.emphasis;
  if (emphasis.style == TextEmphasisStyle::kNone) {
    return std::nullopt;
  }
  CaptionMark mark{.style = emphasis.style,
                   .symbol = emphasis.symbol,
                   .position = emphasis.position,
                   .colour = std::nullopt};
  if (emphasis.has_color) {
    mark.colour = RgbaOfArgb(emphasis.color_argb);
  }
  return mark;
}

struct MarkSlot {
  float start = 0;
  float width = 0;
};

bool IsMarkable(char32_t code) {
  const auto within = [code](char32_t first, char32_t last) {
    return code >= first && code <= last;
  };
  if (code < kAsciiEnd) {
    const auto ascii = static_cast<unsigned char>(code);
    return std::isgraph(ascii) != 0 && std::ispunct(ascii) == 0;
  }
  return code != kNoBreakSpace &&
         !within(kGeneralPunctuationBegin, kGeneralPunctuationEnd) &&
         !within(kCjkSymbolsBegin, kCjkPunctuationEnd) &&
         !within(kCjkBracketsBegin, kCjkBracketsEnd) &&
         !within(kFullwidthPunctuationBegin, kFullwidthPunctuationEnd) &&
         !within(kFullwidthColonBegin, kFullwidthColonEnd) &&
         !within(kFullwidthBracketBegin, kFullwidthBracketEnd) &&
         !within(kFullwidthBraceBegin, kFullwidthBraceEnd);
}

char32_t CodepointAt(std::string_view text, std::size_t offset) {
  if (offset >= text.size()) {
    return U' ';
  }
  const auto lead = static_cast<unsigned char>(text[offset]);
  std::size_t extra = 0;
  unsigned value = lead;
  if (lead >= kUtf8FourByteLead && lead < kUtf8FiveByteLead) {
    extra = 3;
    value = lead & kUtf8FourByteMask;
  } else if (lead >= kUtf8ThreeByteLead) {
    extra = 2;
    value = lead & kUtf8ThreeByteMask;
  } else if (lead >= kUtf8TwoByteLead) {
    extra = 1;
    value = lead & kUtf8TwoByteMask;
  }
  for (std::size_t index = 1; index <= extra; ++index) {
    if (offset + index >= text.size()) {
      return U' ';
    }
    value = (value << kUtf8ContinuationBits) |
            (static_cast<unsigned char>(text[offset + index]) &
             kUtf8ContinuationMask);
  }
  return value;
}

std::vector<MarkSlot> MarkSlotsOf(const ShapedText& shaped,
                                  std::string_view text) {
  std::vector<MarkSlot> slots;
  std::optional<std::uint32_t> cluster;
  bool markable = false;
  float pen = 0;
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    const float advance = glyph.x_advance + glyph.y_advance;
    if (!cluster.has_value() || glyph.cluster != *cluster) {
      cluster = glyph.cluster;
      markable = IsMarkable(CodepointAt(text, glyph.cluster));
      if (markable) {
        slots.push_back({.start = pen, .width = 0});
      }
    }
    if (markable) {
      slots.back().width += advance;
    }
    pen += advance;
  }
  return slots;
}

struct CaptionPaintContext {
  const FrameInput* input;
  const Style* style;
  float scale;
  double max_size;
  float font;
  const CaptionLook* look;
};

float CaptionPadding(const CaptionPaintContext& context) {
  return std::round(context.look->padding_em * context.font * context.scale);
}

float CaptionRadius(const CaptionPaintContext& context) {
  return std::round(context.look->radius_em * context.font * context.scale);
}

struct CaptionRun {
  ShapedText shaped;
  float size = 0;
  Rgba colour;
  std::optional<Rgba> background;
  bool underline = false;
  GlyphStyle emphasis;
  std::optional<CaptionMark> mark;
  std::vector<MarkSlot> mark_slots;
};

struct CaptionLine {
  std::vector<CaptionRun> runs;
  float width = 0;
  float height = 0;
  float extra_depth = 0;
  float mark_lead = 0;
  float mark_trail = 0;
};

struct CaptionPaint {
  std::vector<CaptionLine> lines;
  Size size;
  float opacity = 1;
  bool vertical = false;
  bool growing_right = false;
};

struct CaptionGroup {
  std::vector<umbra::text::CaptionCueLayout> layouts;
  std::vector<std::size_t> indices;
};

struct CaptionItem {
  const umbra::player::TextCue* cue = nullptr;
  CaptionPaint paint;
  Rect box;
  std::optional<Rect> clip;
  std::optional<Rect> region_fill;
  bool placed = false;
};

umbra::text::CaptionAlignment CaptionAlignmentOf(std::string_view value,
                                                 bool right_to_left) {
  using umbra::text::CaptionAlignment;
  if (value == "left" || value == "line-left") {
    return CaptionAlignment::kStart;
  }
  if (value == "right" || value == "line-right") {
    return CaptionAlignment::kEnd;
  }
  if (value == "start" || value == "end") {
    return (value == "start") != right_to_left ? CaptionAlignment::kStart
                                               : CaptionAlignment::kEnd;
  }
  return CaptionAlignment::kCentre;
}

float CaptionOpacity(const umbra::player::TextCue& cue, double media_time) {
  double opacity = 1.0;
  if (cue.fade_in_seconds > 0) {
    opacity =
        std::min(opacity, (media_time - cue.start_time) / cue.fade_in_seconds);
  }
  if (cue.fade_out_seconds > 0) {
    opacity =
        std::min(opacity, (cue.end_time - media_time) / cue.fade_out_seconds);
  }
  return static_cast<float>(std::clamp(opacity, 0.0, 1.0));
}

bool IsCaptionSpace(char character) {
  return character == ' ' || character == '\t';
}

struct StyledSpan {
  std::size_t begin;
  std::size_t end;
  const CaptionFonts::Face* face;
  const TextShaper* shaper;
  float size;
  Rgba colour;
  std::optional<Rgba> background;
  bool underline;
  GlyphStyle emphasis;
  std::optional<CaptionMark> mark;
  std::string_view language;
  const SystemFallback* system = nullptr;
  std::optional<penumbra::GenericFontFamily> generic;

  [[nodiscard]] ShapedText Shape(std::string_view text,
                                 TextDirection direction) const {
    if (face != nullptr) {
      return face->Shape(text, direction, *shaper, language);
    }
    if (system != nullptr && generic.has_value()) {
      if (auto shaped = system->ShapeGeneric(*generic, text, direction,
                                             language, *shaper)) {
        return *std::move(shaped);
      }
    }
    return shaper->Shape(text, direction, language);
  }
};

struct CaptionText {
  std::string text;
  std::vector<StyledSpan> spans;
  bool vertical = false;
};

void AppendShaped(CaptionLine& line, ShapedText shaped, const StyledSpan& style,
                  std::vector<MarkSlot> mark_slots) {
  line.width += shaped.advance * style.size;
  line.height = std::max(line.height, style.size);
  if (style.underline && shaped.advance > 0) {
    line.extra_depth = std::max(
        line.extra_depth,
        style.size * (kCaptionUnderlineOffset + kCaptionUnderlineThickness));
  }
  line.runs.push_back({.shaped = std::move(shaped),
                       .size = style.size,
                       .colour = style.colour,
                       .background = style.background,
                       .underline = style.underline,
                       .emphasis = style.emphasis,
                       .mark = style.mark,
                       .mark_slots = std::move(mark_slots)});
}

struct LineShaping {
  const CaptionText* caption;
  CaptionLine* line;
  std::span<float> advances;
  std::size_t begin;
};

void ShapePiece(const LineShaping& target, const StyledSpan& style,
                std::size_t start, std::size_t length, TextDirection direction,
                bool sideways) {
  const std::string_view piece =
      std::string_view(target.caption->text).substr(start, length);
  auto shaped = style.Shape(piece, direction);
  if (!target.advances.empty()) {
    for (const ShapedGlyph& glyph : shaped.glyphs) {
      target.advances[start - target.begin + glyph.cluster] +=
          (glyph.x_advance + glyph.y_advance) * style.size;
    }
  }
  StyledSpan oriented = style;
  oriented.emphasis.sideways = sideways;
  std::vector<MarkSlot> slots;
  if (style.mark.has_value()) {
    slots = MarkSlotsOf(shaped, piece);
  }
  AppendShaped(*target.line, std::move(shaped), oriented, std::move(slots));
}

void ShapeStyledSpan(const LineShaping& target, const StyledSpan& style,
                     const SBRun& run) {
  const bool rtl = (run.level & 1U) != 0;
  const TextDirection flow =
      rtl ? TextDirection::kRightToLeft : TextDirection::kLeftToRight;
  const std::size_t start = std::max(style.begin, run.offset);
  const std::size_t length =
      std::min(style.end, run.offset + run.length) - start;
  if (!target.caption->vertical) {
    ShapePiece(target, style, start, length, flow, false);
    return;
  }
  std::vector<umbra::text::OrientedRun> pieces =
      umbra::text::SegmentVerticalOrientation(
          std::string_view(target.caption->text).substr(start, length));
  if (rtl) {
    std::ranges::reverse(pieces);
  }
  for (const umbra::text::OrientedRun& piece : pieces) {
    ShapePiece(target, style, start + piece.offset, piece.length,
               piece.upright ? TextDirection::kTopToBottom : flow,
               !piece.upright);
  }
}

CaptionLine ShapeLine(const CaptionText& caption, SBParagraphRef paragraph,
                      std::size_t begin, std::size_t end,
                      std::span<float> advances) {
  CaptionLine line;
  const std::unique_ptr<const _SBLine, decltype(&SBLineRelease)> visual(
      SBParagraphCreateLine(paragraph, begin, end - begin), SBLineRelease);
  if (!visual) {
    return line;
  }
  const LineShaping target{
      .caption = &caption, .line = &line, .advances = advances, .begin = begin};
  for (const SBRun& run : std::span(SBLineGetRunsPtr(visual.get()),
                                    SBLineGetRunCount(visual.get()))) {
    const std::size_t run_end = run.offset + run.length;
    const bool rtl = (run.level & 1U) != 0;
    const auto first = std::ranges::upper_bound(caption.spans, run.offset, {},
                                                &StyledSpan::end);
    const auto last = std::ranges::lower_bound(caption.spans, run_end, {},
                                               &StyledSpan::begin);
    const auto shape = [&](const StyledSpan& style) {
      ShapeStyledSpan(target, style, run);
    };
    if (rtl) {
      std::for_each(std::make_reverse_iterator(last),
                    std::make_reverse_iterator(first), shape);
    } else {
      std::for_each(first, last, shape);
    }
  }
  return line;
}

void WrapParagraph(CaptionPaint& paint, const CaptionText& caption,
                   SBParagraphRef paragraph, std::size_t begin, std::size_t end,
                   float max_width) {
  if (begin == end) {
    paint.lines.emplace_back();
    return;
  }
  std::vector<float> advances(std::isfinite(max_width) ? end - begin : 0);
  if (auto whole = ShapeLine(caption, paragraph, begin, end, advances);
      whole.width <= max_width) {
    paint.lines.push_back(std::move(whole));
    return;
  }
  std::vector<bool> may_break(end - begin + 1, false);
  for (const std::size_t offset :
       umbra::text::AnalyzeText(
           std::string_view(caption.text).substr(begin, end - begin))
           .break_offsets) {
    may_break[offset] = true;
  }
  std::size_t line_begin = begin;
  std::size_t word_end = begin;
  float used = 0;
  for (std::size_t pos = begin; pos < end;) {
    const std::size_t start = pos;
    const bool space = IsCaptionSpace(caption.text[pos]);
    float width = 0;
    do {
      width += advances[pos - begin];
      ++pos;
    } while (pos < end && IsCaptionSpace(caption.text[pos]) == space &&
             (space || !may_break[pos - begin]));
    if (used + width > max_width && word_end > line_begin) {
      paint.lines.push_back(
          ShapeLine(caption, paragraph, line_begin, word_end, {}));
      line_begin = space ? pos : start;
      word_end = line_begin;
      used = 0;
    }
    if (line_begin < pos) {
      used += width;
      if (!space) {
        word_end = pos;
      }
    }
  }
  if (line_begin < end) {
    paint.lines.push_back(ShapeLine(caption, paragraph, line_begin, end, {}));
  }
}

void ShapeParagraphs(CaptionPaint& paint, const CaptionText& caption,
                     SBLevel base_level, float max_width) {
  const SBCodepointSequence sequence{.stringEncoding = SBStringEncodingUTF8,
                                     .stringBuffer = caption.text.data(),
                                     .stringLength = caption.text.size()};
  const std::unique_ptr<const _SBAlgorithm, decltype(&SBAlgorithmRelease)>
      algorithm(SBAlgorithmCreate(&sequence), SBAlgorithmRelease);
  std::size_t offset = 0;
  while (algorithm && offset < caption.text.size()) {
    SBUInteger length = 0;
    SBUInteger separator = 0;
    SBAlgorithmGetParagraphBoundary(algorithm.get(), offset,
                                    caption.text.size() - offset, &length,
                                    &separator);
    const std::unique_ptr<const _SBParagraph, decltype(&SBParagraphRelease)>
        paragraph(SBAlgorithmCreateParagraph(algorithm.get(), offset, length,
                                             base_level),
                  SBParagraphRelease);
    if (!paragraph || length == 0) {
      break;
    }
    offset += length;
    WrapParagraph(paint, caption, paragraph.get(), offset - length,
                  offset - separator, max_width);
    if (offset == caption.text.size() && separator != 0) {
      paint.lines.emplace_back();
    }
  }
  if (paint.lines.empty()) {
    paint.lines.emplace_back();
  }
}

const CaptionFonts::Face* AttachedFaceForRun(
    const FrameInput& input, const umbra::player::StyledTextRun& run,
    bool is_ass) {
  if (!is_ass || input.caption_fonts == nullptr ||
      input.caption_preferences.font_family.has_value()) {
    return nullptr;
  }
  const auto* face =
      input.caption_fonts->Match(run.font_family, run.bold, run.italic);
  return face != nullptr && face->SupportsRun(run.text) ? face : nullptr;
}

std::optional<penumbra::GenericFontFamily> PreferredGenericFamily(
    penumbra::CaptionFontFamily preference) {
  switch (preference) {
    case penumbra::CaptionFontFamily::kMonospaceSerif:
    case penumbra::CaptionFontFamily::kMonospaceSans:
      return penumbra::GenericFontFamily::kMonospace;
    case penumbra::CaptionFontFamily::kProportionalSerif:
      return penumbra::GenericFontFamily::kSerif;
    case penumbra::CaptionFontFamily::kProportionalSans:
      return penumbra::GenericFontFamily::kSansSerif;
    case penumbra::CaptionFontFamily::kDefault:
    case penumbra::CaptionFontFamily::kCasual:
    case penumbra::CaptionFontFamily::kCursive:
    case penumbra::CaptionFontFamily::kSmallCaps:
      break;
  }
  return std::nullopt;
}

std::optional<penumbra::GenericFontFamily> GenericFamilyForRun(
    const FrameInput& input, const umbra::player::StyledTextRun& run,
    bool is_ass,
    const std::optional<penumbra::CaptionFontFamily>& style_family) {
  const auto preference = input.caption_preferences.font_family;
  if (preference.has_value()) {
    return PreferredGenericFamily(*preference);
  }
  if (is_ass) {
    return std::nullopt;
  }
  const std::optional<penumbra::GenericFontFamily> authored =
      CssGenericFamily(run.font_family);
  if (authored.has_value() || !style_family.has_value()) {
    return authored;
  }
  return PreferredGenericFamily(*style_family);
}

float AuthoredLinePitch(const umbra::player::TextCue& cue, double scale) {
  if (cue.ass_placement != umbra::player::AssCuePlacement::kNotAss ||
      !std::isfinite(cue.line_height) || cue.line_height <= 0 ||
      cue.font_size_basis_height <= 0) {
    return 0.0F;
  }
  const auto pitch = static_cast<float>(cue.line_height * scale);
  return std::isfinite(pitch) ? pitch : 0.0F;
}

bool MarkLeads(umbra::player::TextEmphasisPosition position,
               std::size_t line_index, const CaptionPaint& paint) {
  using umbra::player::TextEmphasisPosition;
  const bool before =
      position == TextEmphasisPosition::kBefore ||
      (position == TextEmphasisPosition::kOutside && line_index == 0);
  return paint.vertical && !paint.growing_right ? !before : before;
}

struct GlyphSpan {
  float lead = 0;
  float trail = 0;
};

GlyphSpan RunGlyphSpan(const CaptionRun& run, const CaptionLine& line,
                       const CaptionPaint& paint, const FontMetrics& metrics) {
  if (!paint.vertical) {
    const float baseline = line.height * metrics.ascent;
    return {.lead = baseline - (metrics.ascent * run.size),
            .trail = std::max(baseline + (metrics.descent * run.size),
                              line.height + line.extra_depth)};
  }
  if (!run.emphasis.sideways) {
    return {.lead = 0, .trail = line.height};
  }
  const float baseline =
      (line.height / 2) - ((metrics.ascent + metrics.descent) / 2 * run.size);
  return {.lead = baseline - (metrics.descent * run.size),
          .trail = baseline + (metrics.ascent * run.size)};
}

void MeasureMarks(CaptionLine& line, std::size_t line_index,
                  const CaptionPaint& paint, const FontMetrics& metrics) {
  for (const CaptionRun& run : line.runs) {
    if (!run.mark.has_value() || run.mark_slots.empty()) {
      continue;
    }
    const float size = run.size * kCaptionMarkScale;
    const GlyphSpan span = RunGlyphSpan(run, line, paint, metrics);
    if (MarkLeads(run.mark->position, line_index, paint)) {
      line.mark_lead =
          std::max(line.mark_lead, size - std::min(0.0F, span.lead));
    } else {
      const float edge =
          paint.vertical ? line.height : line.height + line.extra_depth;
      line.mark_trail =
          std::max(line.mark_trail, size + std::max(0.0F, span.trail - edge));
    }
  }
}

void MeasureCaption(CaptionPaint& paint, const CaptionPaintContext& context,
                    float authored_pitch) {
  const float minimum_height = context.font * context.scale;
  const FontMetrics metrics = context.input->shaper->Metrics();
  for (std::size_t index = 0; index < paint.lines.size(); ++index) {
    CaptionLine& line = paint.lines[index];
    line.height = authored_pitch > 0 ? authored_pitch
                                     : std::max(line.height, minimum_height);
    if (paint.vertical || authored_pitch > 0) {
      line.extra_depth = 0;
    } else if (line.extra_depth > 0) {
      const float baseline =
          line.height * context.input->shaper->Metrics().ascent;
      line.extra_depth =
          std::max(0.0F, baseline + line.extra_depth - line.height);
    }
    MeasureMarks(line, index, paint, metrics);
    const float marks = line.mark_lead + line.mark_trail;
    if (paint.vertical) {
      paint.size.width += line.height + marks;
      paint.size.height = std::max(paint.size.height, line.width);
    } else {
      paint.size.width = std::max(paint.size.width, line.width);
      paint.size.height += line.height + line.extra_depth + marks;
    }
  }
}

CaptionPaint ShapeCaption(const umbra::player::TextCue& cue,
                          const CaptionPaintContext& context, double media_time,
                          float max_width, double run_size_factor,
                          std::string_view cue_language) {
  const bool is_ass =
      cue.ass_placement != umbra::player::AssCuePlacement::kNotAss;
  CaptionPaint paint;
  paint.opacity = CaptionOpacity(cue, media_time);
  CaptionText caption;
  for (const umbra::player::StyledTextRun& run : cue.runs) {
    const double requested_size =
        (run.font_size > 0 ? run.font_size * run_size_factor : context.font) *
        context.scale;
    if (!std::isfinite(requested_size) || requested_size <= 0 ||
        requested_size > context.max_size) {
      LUX_LOG_EVERY_MS(kText, kWarning, kCaptionDiagnosticIntervalMs)
          << "Invalid or unsupported caption glyph size";
      continue;
    }
    if (run.text.empty()) {
      continue;
    }
    const CaptionFonts::Face* const face =
        AttachedFaceForRun(*context.input, run, is_ass);
    const auto begin = caption.text.size();
    caption.text += run.text;
    caption.spans.push_back(
        {.begin = begin,
         .end = caption.text.size(),
         .face = face,
         .shaper = context.input->shaper,
         .size = static_cast<float>(requested_size),
         .colour = CaptionRunColour(run, context.look->text,
                                    context.input->caption_preferences),
         .background =
             CaptionRunBackground(run, context.input->caption_preferences),
         .underline = run.underline,
         .emphasis = {.bold = run.bold &&
                              (face == nullptr || !face->rasteriser->Bold()),
                      .italic = run.italic && (face == nullptr ||
                                               !face->rasteriser->Italic())},
         .mark = CaptionMarkOf(run),
         .language = {},
         .system = context.input->system_fallback,
         .generic = GenericFamilyForRun(*context.input, run, is_ass,
                                        context.look->style_font_family)});
  }
  const std::string_view language =
      cue_language.empty() ? ScriptLanguageOf(caption.text) : cue_language;
  for (StyledSpan& span : caption.spans) {
    span.language = language;
  }
  caption.vertical = cue.vertical && !is_ass;
  paint.vertical = caption.vertical;
  paint.growing_right = caption.vertical && cue.vertical_growing_right;
  SBLevel base_level = is_ass ? SBLevelDefaultLTR : 0;
  if (cue.right_to_left) {
    base_level = 1;
  }
  ShapeParagraphs(paint, caption, base_level, max_width);
  MeasureCaption(paint, context,
                 AuthoredLinePitch(cue, run_size_factor * context.scale));
  return paint;
}

float CuePercent(double value, float fallback) {
  constexpr double kFullPercent = std::centi::den;
  if (!std::isfinite(value)) {
    return fallback;
  }
  return static_cast<float>(std::clamp(value, 0.0, kFullPercent));
}

float CuePositionPercent(const umbra::player::TextCue& cue,
                         umbra::text::CaptionAlignment alignment) {
  constexpr float kFullPercent = std::centi::den;
  constexpr float kCentrePercent = kFullPercent / 2;
  if (cue.position_alignment == "auto" && cue.position == kCentrePercent) {
    if (alignment == umbra::text::CaptionAlignment::kStart) {
      return 0.0F;
    }
    if (alignment == umbra::text::CaptionAlignment::kEnd) {
      return kFullPercent;
    }
  }
  return CuePercent(cue.position, kCentrePercent);
}

float CueMaximumSizePercent(float position,
                            umbra::text::CaptionAlignment alignment) {
  constexpr float kFullPercent = std::centi::den;
  switch (alignment) {
    case umbra::text::CaptionAlignment::kStart:
      return kFullPercent - position;
    case umbra::text::CaptionAlignment::kCentre:
      return 2 * std::min(position, kFullPercent - position);
    case umbra::text::CaptionAlignment::kEnd:
      return position;
  }
  return kFullPercent;
}

int CueSnapLine(const umbra::player::TextCue& cue) {
  constexpr int kBottomLine = -1;
  constexpr double kMaxLine = std::kilo::num;
  if (cue.line_auto || !std::isfinite(cue.line)) {
    return kBottomLine;
  }
  return static_cast<int>(
      std::lround(std::clamp(cue.line, -kMaxLine, kMaxLine)));
}

umbra::text::CaptionCueLayout CaptionLayoutOf(
    const umbra::player::TextCue& cue, const CaptionPaintContext& context) {
  const float padding = CaptionPadding(context);
  const bool ass = cue.ass_placement != umbra::player::AssCuePlacement::kNotAss;
  umbra::text::CaptionCueLayout layout;
  layout.line_height = context.font * context.scale;
  layout.size_percent = CuePercent(cue.size, std::centi::den);
  layout.line_alignment = CaptionAlignmentOf(cue.line_alignment, false);
  if (ass) {
    layout.position_percent = static_cast<float>(cue.position);
    layout.alignment = CaptionAlignmentOf(cue.position_alignment == "auto"
                                              ? cue.alignment
                                              : cue.position_alignment,
                                          false);
    layout.line_percent = static_cast<float>(cue.line);
    layout.fixed_position =
        cue.ass_placement == umbra::player::AssCuePlacement::kPositioned;
    if (!layout.fixed_position) {
      layout.shift_toward_start = cue.line_alignment != "start";
    }
    return layout;
  }
  if (cue.vertical) {
    layout.writing_mode = cue.vertical_growing_right
                              ? umbra::text::CaptionWritingMode::kVerticalLr
                              : umbra::text::CaptionWritingMode::kVerticalRl;
  }
  layout.alignment = CaptionAlignmentOf(
      cue.position_alignment == "auto" ? cue.alignment : cue.position_alignment,
      cue.right_to_left);
  layout.box_spans_size = cue.constrain_size_to_anchor && !cue.vertical;
  layout.text_alignment = CaptionAlignmentOf(cue.alignment, cue.right_to_left);
  layout.position_percent = CuePositionPercent(cue, layout.alignment);
  if (cue.size_is_region_extent && cue.position_alignment == "line-left" &&
      !cue.vertical) {
    layout.region_extent_percent = layout.size_percent;
  }
  layout.line_height = (context.font * context.scale) + (2 * padding);
  if (cue.snap_to_lines) {
    layout.snap_line = CueSnapLine(cue);
  } else {
    layout.line_percent = CuePercent(cue.line, 0.0F);
  }
  if (cue.snap_to_lines || cue.constrain_size_to_anchor) {
    layout.size_percent = std::min(
        layout.size_percent,
        CueMaximumSizePercent(layout.position_percent, layout.alignment));
  }
  return layout;
}

bool AllRunsHaveBackground(const CaptionPaint& paint) {
  bool any = false;
  for (const CaptionLine& line : paint.lines) {
    for (const CaptionRun& run : line.runs) {
      if (!run.background.has_value()) {
        return false;
      }
      any = true;
    }
  }
  return any;
}

void PaintCaptionBackground(DrawList* list, const CaptionItem& item,
                            const CaptionPaintContext& context) {
  const auto& preferences = context.input->caption_preferences;
  const float opacity = item.paint.opacity;
  if (AllRunsHaveBackground(item.paint)) {
    return;
  }
  list->FillRoundedRect(
      item.box, CaptionRadius(context),
      Scaled(CaptionColour(context.look->box, preferences.background_color,
                           preferences.background_opacity),
             opacity));
}

struct EdgeLayer {
  Point direction;
  Rgba colour;
  bool in_em = false;
  float blur = 0;
  bool device_edge = true;
};

std::vector<EdgeLayer> EdgeLayersOf(
    const std::optional<penumbra::CaptionEdgeStyle>& edge, const Style& style) {
  constexpr float kDiagonal = kCaptionEdgeDiagonal;
  Rgba dark = style.scrim;
  dark.alpha = 1.0F;
  Rgba light = style.text_primary;
  light.alpha = 1.0F;
  if (!edge.has_value()) {
    return {};
  }
  switch (*edge) {
    case penumbra::CaptionEdgeStyle::kUniform:
      return {{Point{-1, 0}, dark},
              {Point{1, 0}, dark},
              {Point{0, -1}, dark},
              {Point{0, 1}, dark},
              {Point{-kDiagonal, -kDiagonal}, dark},
              {Point{kDiagonal, -kDiagonal}, dark},
              {Point{-kDiagonal, kDiagonal}, dark},
              {Point{kDiagonal, kDiagonal}, dark}};
    case penumbra::CaptionEdgeStyle::kDropShadow:
      return {{Point{kCaptionDropShadowReach, kCaptionDropShadowReach}, dark}};
    case penumbra::CaptionEdgeStyle::kRaised:
      return {{Point{-1, -1}, light}, {Point{1, 1}, dark}};
    case penumbra::CaptionEdgeStyle::kDepressed:
      return {{Point{-1, -1}, dark}, {Point{1, 1}, light}};
    case penumbra::CaptionEdgeStyle::kNone:
      break;
  }
  return {};
}

std::vector<EdgeLayer> CaptionEdgeLayers(const CaptionPaintContext& context) {
  const CaptionLook& look = *context.look;
  if (!look.styled_edge) {
    return EdgeLayersOf(look.edge_style, *context.style);
  }
  constexpr float kDiagonal = kCaptionEdgeDiagonal;
  std::vector<EdgeLayer> layers;
  for (const CaptionLookShadow& shadow :
       std::ranges::reverse_view(look.shadows)) {
    layers.push_back(EdgeLayer{.direction = Point{shadow.x, shadow.y},
                               .colour = shadow.colour,
                               .in_em = !shadow.in_pixels,
                               .blur = shadow.blur,
                               .device_edge = false});
  }
  if (look.outline.has_value()) {
    const float width = look.outline->width_em;
    for (const Point direction :
         {Point{-1, 0}, Point{1, 0}, Point{0, -1}, Point{0, 1},
          Point{-kDiagonal, -kDiagonal}, Point{kDiagonal, -kDiagonal},
          Point{-kDiagonal, kDiagonal}, Point{kDiagonal, kDiagonal}}) {
      layers.push_back(EdgeLayer{
          .direction = Point{direction.x * width, direction.y * width},
          .colour = look.outline->colour,
          .in_em = true});
    }
  }
  return layers;
}

void PaintCaptionWindow(DrawList* list, const CaptionItem& item,
                        const CaptionPaintContext& context) {
  const auto& preferences = context.input->caption_preferences;
  const Rgba colour =
      CaptionColour(context.look->window, preferences.window_color,
                    preferences.window_opacity);
  if (!(colour.alpha > 0)) {
    return;
  }
  const float margin = CaptionPadding(context);
  list->FillRoundedRect(
      Rect{item.box.x - margin, item.box.y - margin,
           item.box.width + (2 * margin), item.box.height + (2 * margin)},
      CaptionRadius(context), Scaled(colour, item.paint.opacity));
}

float CaptionLineStart(const CaptionItem& item,
                       const CaptionPaintContext& context,
                       const CaptionLine& line) {
  const float padding = CaptionPadding(context);
  const float available = std::max(0.0F, item.box.width - (2 * padding));
  const auto alignment =
      CaptionAlignmentOf(item.cue->alignment, item.cue->right_to_left);
  float start = item.box.x + padding;
  if (alignment == umbra::text::CaptionAlignment::kCentre) {
    start += std::max(0.0F, (available - line.width) / 2);
  } else if (alignment == umbra::text::CaptionAlignment::kEnd) {
    start += std::max(0.0F, available - line.width);
  }
  return start;
}

float CaptionLineTop(const CaptionItem& item,
                     const CaptionPaintContext& context,
                     const CaptionLine& line) {
  const float padding = CaptionPadding(context);
  const float available = std::max(0.0F, item.box.height - (2 * padding));
  const auto alignment =
      CaptionAlignmentOf(item.cue->alignment, item.cue->right_to_left);
  float start = item.box.y + padding;
  if (alignment == umbra::text::CaptionAlignment::kCentre) {
    start += std::max(0.0F, (available - line.width) / 2);
  } else if (alignment == umbra::text::CaptionAlignment::kEnd) {
    start += std::max(0.0F, available - line.width);
  }
  return start;
}

class CaptionColumns {
 public:
  CaptionColumns(const CaptionItem& item, float padding)
      : growing_right_(item.paint.growing_right),
        cursor_(item.paint.growing_right ? item.box.x + padding
                                         : item.box.Right() - padding) {}

  float Next(const CaptionLine& line) {
    const float width = line.height + line.mark_lead + line.mark_trail;
    if (growing_right_) {
      const float left = cursor_;
      cursor_ += width;
      return left + line.mark_lead;
    }
    cursor_ -= width;
    return cursor_ + line.mark_lead;
  }

 private:
  bool growing_right_;
  float cursor_;
};

void PaintVerticalRunBackgrounds(DrawList* list, const CaptionItem& item,
                                 const CaptionPaintContext& context) {
  CaptionColumns columns(item, CaptionPadding(context));
  for (const CaptionLine& line : item.paint.lines) {
    const float left = columns.Next(line);
    float run_y = CaptionLineTop(item, context, line);
    for (const CaptionRun& run : line.runs) {
      const float length = run.shaped.advance * run.size;
      if (run.background.has_value() && run.background->alpha > 0 &&
          length > 0) {
        list->FillRoundedRect(Rect{left, run_y, line.height, length}, 0.0F,
                              Scaled(*run.background, item.paint.opacity));
      }
      run_y += length;
    }
  }
}

void PaintCaptionRunBackgrounds(DrawList* list, const CaptionItem& item,
                                const CaptionPaintContext& context) {
  if (item.paint.vertical) {
    PaintVerticalRunBackgrounds(list, item, context);
    return;
  }
  const float padding = CaptionPadding(context);
  float line_y = item.box.y + padding;
  for (const CaptionLine& line : item.paint.lines) {
    line_y += line.mark_lead;
    float run_x = CaptionLineStart(item, context, line);
    for (const CaptionRun& run : line.runs) {
      const float width = run.shaped.advance * run.size;
      if (run.background.has_value() && run.background->alpha > 0 &&
          width > 0) {
        list->FillRoundedRect(Rect{run_x, line_y, width, line.height}, 0.0F,
                              Scaled(*run.background, item.paint.opacity));
      }
      run_x += width;
    }
    line_y += line.height + line.extra_depth + line.mark_trail;
  }
}

Rgba CaptionEdgeColour(const CaptionRun& run, const EdgeLayer* layer,
                       Point* shift) {
  constexpr float kMinimumEdgeThickness = 1.0F;
  *shift = Point{0, 0};
  if (layer == nullptr) {
    return run.colour;
  }
  float thickness = 1.0F;
  if (layer->in_em) {
    thickness = run.size;
  } else if (layer->device_edge) {
    thickness = std::max(kMinimumEdgeThickness,
                         run.size * kCaptionEdgeThicknessFraction);
  }
  Rgba colour = layer->colour;
  colour.alpha *= run.colour.alpha;
  *shift =
      Point{layer->direction.x * thickness, layer->direction.y * thickness};
  return colour;
}

struct MarkPlace {
  float pen = 0;
  float across = 0;
  Point shift;
  bool vertical = false;
};

Affine RotationAbout(Point centre, float radians) {
  const float cosine = std::cos(radians);
  const float sine = std::sin(radians);
  return Affine{.a = cosine,
                .b = sine,
                .c = -sine,
                .d = cosine,
                .e = centre.x - (cosine * centre.x) + (sine * centre.y),
                .f = centre.y - (sine * centre.x) - (cosine * centre.y)};
}

Affine ScaleAbout(Point centre, float scale) {
  return Affine{.a = scale,
                .b = 0,
                .c = 0,
                .d = scale,
                .e = centre.x * (1 - scale),
                .f = centre.y * (1 - scale)};
}

void PaintMark(DrawList* list, const CaptionMark& mark, Point centre,
               float size, bool vertical, const Rgba& colour) {
  using umbra::player::TextEmphasisStyle;
  using umbra::player::TextEmphasisSymbol;
  TextEmphasisSymbol symbol = mark.symbol;
  if (mark.style == TextEmphasisStyle::kAuto) {
    symbol =
        vertical ? TextEmphasisSymbol::kSesame : TextEmphasisSymbol::kCircle;
  }
  const bool open = mark.style == TextEmphasisStyle::kOpen;
  const float stroke = size * kCaptionMarkStroke;
  const auto draw = [&](const Rect& rect, float radius) {
    if (open) {
      list->StrokeRoundedRect(rect, radius, stroke, colour);
    } else {
      list->FillRoundedRect(rect, radius, colour);
    }
  };
  if (symbol == TextEmphasisSymbol::kSesame) {
    const float width = size * kCaptionMarkSesameWidth;
    const float length = size * kCaptionMarkSesameLength;
    list->PushMotion(RotationAbout(centre, kCaptionMarkSesameTurn), 1.0F);
    draw(Rect{centre.x - (width / 2), centre.y - (length / 2), width, length},
         width / 2);
    list->PopMotion();
    return;
  }
  const float diameter =
      size * (symbol == TextEmphasisSymbol::kDot ? kCaptionMarkDot
                                                 : kCaptionMarkCircle);
  draw(Rect{centre.x - (diameter / 2), centre.y - (diameter / 2), diameter,
            diameter},
       diameter / 2);
}

Rgba MarkColour(const CaptionRun& run, const CaptionMark& mark,
                const EdgeLayer* layer, float opacity) {
  if (layer == nullptr && mark.colour.has_value()) {
    return Scaled(*mark.colour, opacity);
  }
  Point shift{0, 0};
  return Scaled(CaptionEdgeColour(run, layer, &shift), opacity);
}

void PaintRunMarks(DrawList* list, const CaptionRun& run,
                   const MarkPlace& place, const EdgeLayer* layer,
                   float opacity) {
  if (!run.mark.has_value()) {
    return;
  }
  const CaptionMark& mark = *run.mark;
  const float size = run.size * kCaptionMarkScale;
  const Rgba colour = MarkColour(run, mark, layer, opacity);
  for (const MarkSlot& slot : run.mark_slots) {
    const float along =
        place.pen + ((slot.start + (slot.width / 2)) * run.size);
    const Point centre =
        place.vertical
            ? Point{place.across + place.shift.x, along + place.shift.y}
            : Point{along + place.shift.x, place.across + place.shift.y};
    PaintMark(list, mark, centre, size, place.vertical, colour);
  }
}

float MarkAcross(const CaptionRun& run, const CaptionLine& line,
                 std::size_t line_index, const CaptionPaint& paint,
                 const FontMetrics& metrics, float line_start) {
  const float half = run.size * kCaptionMarkScale / 2;
  const GlyphSpan span = RunGlyphSpan(run, line, paint, metrics);
  const auto position = run.mark.has_value()
                            ? run.mark->position
                            : umbra::player::TextEmphasisPosition::kOutside;
  if (MarkLeads(position, line_index, paint)) {
    return line_start + span.lead - half;
  }
  return line_start + span.trail + half;
}

void DrawCaptionGlyph(DrawList* list, const ShapedGlyph& glyph, Point at,
                      const CaptionRun& run, const Rgba& colour,
                      const EdgeLayer* layer) {
  if (layer != nullptr && layer->blur > 0) {
    const float scale = layer->in_em ? run.size : 1.0F;
    list->DrawBlurredGlyph(glyph.glyph, at, run.size, colour, glyph.face_id,
                           layer->blur * scale / 2, run.emphasis);
    return;
  }
  list->DrawGlyph(glyph.glyph, at, run.size, colour, glyph.face_id,
                  run.emphasis);
}

void PaintVerticalCaptionGlyphs(DrawList* list, const CaptionItem& item,
                                const CaptionPaintContext& context,
                                const EdgeLayer* layer) {
  const CaptionPaint& paint = item.paint;
  const FontMetrics metrics = context.input->shaper->Metrics();
  const float sideways_shift = (metrics.ascent + metrics.descent) / 2;
  CaptionColumns columns(item, CaptionPadding(context));
  for (std::size_t index = 0; index < paint.lines.size(); ++index) {
    const CaptionLine& line = paint.lines[index];
    const float left = columns.Next(line);
    const float centre = left + (line.height / 2);
    float pen = CaptionLineTop(item, context, line);
    for (const CaptionRun& run : line.runs) {
      Point shift{0, 0};
      const Rgba faded =
          Scaled(CaptionEdgeColour(run, layer, &shift), paint.opacity);
      const float length = run.shaped.advance * run.size;
      if (run.mark.has_value()) {
        PaintRunMarks(list, run,
                      MarkPlace{.pen = pen,
                                .across = MarkAcross(run, line, index, paint,
                                                     metrics, left),
                                .shift = shift,
                                .vertical = true},
                      layer, paint.opacity);
      }
      if (run.underline && length > 0) {
        const float thickness = run.size * kCaptionUnderlineThickness;
        list->FillRoundedRect(Rect{left + line.height - thickness + shift.x,
                                   pen + shift.y, thickness, length},
                              0.0F, faded);
      }
      const bool sideways = run.emphasis.sideways;
      const float baseline = centre - (sideways_shift * run.size);
      for (const ShapedGlyph& glyph : run.shaped.glyphs) {
        if (sideways) {
          DrawCaptionGlyph(
              list, glyph,
              Point{baseline + (glyph.y_offset * run.size) + shift.x,
                    pen + (glyph.x_offset * run.size) + shift.y},
              run, faded, layer);
          pen += glyph.x_advance * run.size;
        } else {
          DrawCaptionGlyph(list, glyph,
                           Point{centre + (glyph.x_offset * run.size) + shift.x,
                                 pen - (glyph.y_offset * run.size) + shift.y},
                           run, faded, layer);
          pen += glyph.y_advance * run.size;
        }
      }
    }
  }
}

void PaintCaptionGlyphs(DrawList* list, const CaptionItem& item,
                        const CaptionPaintContext& context,
                        const EdgeLayer* layer) {
  if (item.paint.vertical) {
    PaintVerticalCaptionGlyphs(list, item, context, layer);
    return;
  }
  const CaptionPaint& paint = item.paint;
  const float padding = CaptionPadding(context);
  float line_y = item.box.y + padding;
  for (std::size_t index = 0; index < paint.lines.size(); ++index) {
    const CaptionLine& line = paint.lines[index];
    line_y += line.mark_lead;
    float glyph_x = CaptionLineStart(item, context, line);
    const float baseline =
        line_y + (line.height * context.input->shaper->Metrics().ascent);
    for (const CaptionRun& run : line.runs) {
      Point shift{0, 0};
      const Rgba faded =
          Scaled(CaptionEdgeColour(run, layer, &shift), paint.opacity);
      if (run.mark.has_value()) {
        PaintRunMarks(list, run,
                      MarkPlace{.pen = glyph_x,
                                .across = MarkAcross(
                                    run, line, index, paint,
                                    context.input->shaper->Metrics(), line_y),
                                .shift = shift,
                                .vertical = false},
                      layer, paint.opacity);
      }
      if (run.underline && run.shaped.advance > 0) {
        list->FillRoundedRect(
            Rect{glyph_x + shift.x,
                 baseline + (run.size * kCaptionUnderlineOffset) + shift.y,
                 run.shaped.advance * run.size,
                 run.size * kCaptionUnderlineThickness},
            0.0F, faded);
      }
      for (const ShapedGlyph& glyph : run.shaped.glyphs) {
        DrawCaptionGlyph(
            list, glyph,
            Point{glyph_x + (glyph.x_offset * run.size) + shift.x,
                  baseline - (glyph.y_offset * run.size) + shift.y},
            run, faded, layer);
        glyph_x += glyph.x_advance * run.size;
      }
    }
    line_y += line.height + line.extra_depth + line.mark_trail;
  }
}

void PaintCaptionText(DrawList* list, const CaptionItem& item,
                      const CaptionPaintContext& context) {
  const CaptionPaint& paint = item.paint;
  const float padding = CaptionPadding(context);
  const bool clipped = paint.size.width + (2 * padding) > item.box.width ||
                       paint.size.height + (2 * padding) > item.box.height;
  if (clipped) {
    list->PushClip(item.box);
  }
  for (const EdgeLayer& layer : CaptionEdgeLayers(context)) {
    PaintCaptionGlyphs(list, item, context, &layer);
  }
  PaintCaptionGlyphs(list, item, context, nullptr);
  if (clipped) {
    list->PopClip();
  }
}

umbra::text::CaptionInsets CaptionInsetsOf(const FrameInput& input,
                                           const Rect& area) {
  constexpr int kMinimumSafeAreaPercent = kCaptionMinimumSafeAreaPercent;
  constexpr int kFullPercent = std::centi::den;
  const int percent = std::clamp(input.caption_layout.safe_area_percent,
                                 kMinimumSafeAreaPercent, kFullPercent);
  const float fraction = static_cast<float>(kFullPercent - percent) /
                         static_cast<float>(2 * kFullPercent);
  umbra::text::CaptionInsets insets;
  insets.left = area.width * fraction;
  insets.right = insets.left;
  insets.top = area.height * fraction;
  insets.bottom = insets.top;
  return insets;
}

void PlaceCaptions(std::vector<CaptionItem>& items, const Rect& area,
                   const umbra::text::CaptionInsets& insets,
                   std::span<const umbra::text::CaptionCueLayout> layouts,
                   const std::vector<std::size_t>& indices) {
  umbra::text::CaptionLayoutInput layout_input;
  layout_input.viewport_width = area.width;
  layout_input.viewport_height = area.height;
  layout_input.safe_area = insets;
  layout_input.cues = layouts;
  for (const umbra::text::PositionedCaption& positioned :
       umbra::text::LayoutCaptions(layout_input)) {
    CaptionItem& item = items[indices[positioned.cue_index]];
    item.box = {area.x + positioned.rect.x, area.y + positioned.rect.y,
                positioned.rect.width, positioned.rect.height};
    item.placed = true;
  }
}

float CaptionOffsetDelta(const FrameInput& input,
                         const std::vector<const CaptionItem*>& to_paint) {
  const auto offset =
      input.caption_preferences.position_offset_percent.value_or(0);
  constexpr auto kMaxOffsetPercent = std::centi::den / 2;
  if (offset < -kMaxOffsetPercent || offset > kMaxOffsetPercent) {
    LUX_LOG_EVERY_MS(kText, kWarning, kCaptionDiagnosticIntervalMs)
        << "Invalid caption position offset preference";
    return 0;
  }
  if (offset == 0 || to_paint.empty() ||
      !std::isfinite(input.viewport.height) || input.viewport.height <= 0) {
    return 0;
  }
  float min_y = to_paint.front()->box.y;
  float max_bottom = to_paint.front()->box.Bottom();
  for (const CaptionItem* item : to_paint) {
    min_y = std::min(min_y, item->box.y);
    max_bottom = std::max(max_bottom, item->box.Bottom());
  }
  const float requested = input.viewport.height * static_cast<float>(offset) /
                          static_cast<float>(std::centi::den);
  const float top_delta = -min_y;
  const float bottom_delta = input.viewport.height - max_bottom;
  if (top_delta <= bottom_delta) {
    return std::clamp(requested, top_delta, bottom_delta);
  }
  return std::clamp(requested, std::min(0.0F, bottom_delta),
                    std::max(0.0F, top_delta));
}

bool HasRegionFill(const umbra::player::TextCue& cue) {
  return cue.has_region_box && cue.has_region_background &&
         !cue.region.empty() &&
         cue.ass_placement == umbra::player::AssCuePlacement::kNotAss &&
         std::isfinite(cue.region_x_percent) &&
         std::isfinite(cue.region_y_percent) &&
         std::isfinite(cue.region_width_percent) &&
         std::isfinite(cue.region_height_percent);
}

Rgba RegionFillColour(const umbra::player::TextCue& cue,
                      const penumbra::CaptionPreferences& preferences) {
  constexpr int kChannelBits = std::numeric_limits<std::uint8_t>::digits;
  constexpr int kBlueShift = 0;
  constexpr int kGreenShift = kChannelBits;
  constexpr int kRedShift = kGreenShift + kChannelBits;
  constexpr int kAlphaShift = kRedShift + kChannelBits;
  const std::uint32_t argb = cue.region_background_argb;
  return CaptionColour(
      Rgba{ArgbChannel(argb, kRedShift), ArgbChannel(argb, kGreenShift),
           ArgbChannel(argb, kBlueShift), ArgbChannel(argb, kAlphaShift)},
      preferences.window_color, preferences.window_opacity);
}

void PaintRegionBackgrounds(DrawList* list, const FrameInput& input,
                            const std::vector<const CaptionItem*>& to_paint) {
  std::vector<const CaptionItem*> painted;
  for (const CaptionItem* item : to_paint) {
    const auto& cue = *item->cue;
    if (!item->region_fill.has_value() ||
        std::ranges::any_of(painted, [&](const CaptionItem* seen) {
          return seen->region_fill == item->region_fill &&
                 seen->cue->region == cue.region &&
                 seen->cue->region_background_argb ==
                     cue.region_background_argb;
        })) {
      continue;
    }
    painted.push_back(item);
    const Rect& rect = *item->region_fill;
    const Rgba colour = RegionFillColour(cue, input.caption_preferences);
    if (colour.alpha > 0 && rect.width > 0 && rect.height > 0) {
      list->FillRoundedRect(rect, 0.0F, Scaled(colour, item->paint.opacity));
    }
  }
}

class ClipScope {
 public:
  ClipScope(DrawList* list, const CaptionItem& item) {
    if (item.clip.has_value()) {
      list_ = list;
      list_->PushClip(*item.clip);
    }
  }
  ClipScope(const ClipScope&) = delete;
  ClipScope& operator=(const ClipScope&) = delete;
  ~ClipScope() {
    if (list_ != nullptr) {
      list_->PopClip();
    }
  }

 private:
  DrawList* list_ = nullptr;
};

class ShearScope {
 public:
  ShearScope(DrawList* list, const CaptionItem& item) {
    const double percent = item.cue->shear_percent;
    if (!std::isfinite(percent) || percent == 0) {
      return;
    }
    const auto slope =
        static_cast<float>(std::tan(percent * kCaptionShearDegreesPerPercent *
                                    std::numbers::pi / kDegreesPerHalfTurn));
    const Point centre{item.box.x + (item.box.width / 2),
                       item.box.y + (item.box.height / 2)};
    const Affine skew = item.paint.vertical ? Affine{.a = 1,
                                                     .b = slope,
                                                     .c = 0,
                                                     .d = 1,
                                                     .e = 0,
                                                     .f = -slope * centre.x}
                                            : Affine{.a = 1,
                                                     .b = 0,
                                                     .c = slope,
                                                     .d = 1,
                                                     .e = -slope * centre.y,
                                                     .f = 0};
    list_ = list;
    list_->PushMotion(skew, 1.0F);
  }
  ShearScope(const ShearScope&) = delete;
  ShearScope& operator=(const ShearScope&) = delete;
  ~ShearScope() {
    if (list_ != nullptr) {
      list_->PopMotion();
    }
  }

 private:
  DrawList* list_ = nullptr;
};

bool IsRegionFlow(const umbra::player::TextCue& cue) {
  return cue.region_mode != umbra::player::CueRegionMode::kPlaced &&
         cue.has_region_box && !cue.region.empty() &&
         cue.ass_placement == umbra::player::AssCuePlacement::kNotAss &&
         std::isfinite(cue.region_x_percent) &&
         std::isfinite(cue.region_y_percent) &&
         std::isfinite(cue.region_width_percent) &&
         std::isfinite(cue.region_height_percent) &&
         cue.region_width_percent > 0 && cue.region_height_percent > 0;
}

bool SameRegionFlow(const umbra::player::TextCue& left,
                    const umbra::player::TextCue& right) {
  return left.region == right.region &&
         left.region_x_percent == right.region_x_percent &&
         left.region_y_percent == right.region_y_percent &&
         left.region_width_percent == right.region_width_percent &&
         left.region_height_percent == right.region_height_percent;
}

Rect RegionFlowRect(const umbra::player::TextCue& cue, const Rect& safe) {
  const auto full = static_cast<float>(std::centi::den);
  return Rect{
      safe.x + (safe.width * static_cast<float>(cue.region_x_percent) / full),
      safe.y + (safe.height * static_cast<float>(cue.region_y_percent) / full),
      safe.width * static_cast<float>(cue.region_width_percent) / full,
      safe.height * static_cast<float>(cue.region_height_percent) / full};
}

float ScrollProgress(const umbra::player::TextCue& cue, double media_time) {
  const double elapsed = media_time - cue.start_time;
  return static_cast<float>(
      std::clamp(elapsed / kCaptionRegionScrollSeconds, 0.0, 1.0));
}

void PlaceRegionFlows(std::vector<CaptionItem>& items,
                      const std::vector<std::size_t>& flow, const Rect& safe,
                      float padding, double media_time) {
  std::vector<bool> done(flow.size(), false);
  for (std::size_t first = 0; first < flow.size(); ++first) {
    if (done[first]) {
      continue;
    }
    const umbra::player::TextCue& lead = *items[flow[first]].cue;
    std::vector<std::size_t> members;
    for (std::size_t index = first; index < flow.size(); ++index) {
      if (!done[index] && SameRegionFlow(lead, *items[flow[index]].cue)) {
        done[index] = true;
        members.push_back(flow[index]);
      }
    }
    std::ranges::stable_sort(members, [&items](std::size_t a, std::size_t b) {
      return items[a].cue->start_time < items[b].cue->start_time;
    });
    const Rect region = RegionFlowRect(lead, safe);
    float bottom = region.Bottom();
    float lag = 0;
    const bool scrolls =
        lead.region_mode == umbra::player::CueRegionMode::kScrollUp;
    for (const std::size_t member : std::views::reverse(members)) {
      CaptionItem& item = items[member];
      const float height = item.paint.size.height + (2 * padding);
      item.box = Rect{region.x, bottom - height + lag, region.width, height};
      item.clip = region;
      item.placed = true;
      bottom -= height;
      if (scrolls) {
        lag += height * (1.0F - ScrollProgress(*item.cue, media_time));
      }
    }
  }
}

struct CaptionCollection {
  std::vector<CaptionItem> items;
  CaptionGroup plain;
  CaptionGroup beside;
  CaptionGroup ass;
  std::vector<std::size_t> flow;
};

struct CaptionAreas {
  Rect safe;
  Rect ass;
  std::optional<Rect> beside_menu;
};

bool MovesAside(const umbra::player::TextCue& cue, const CaptionAreas& areas) {
  return areas.beside_menu.has_value() && !cue.vertical && cue.region.empty() &&
         cue.ass_placement == umbra::player::AssCuePlacement::kNotAss;
}

Rect SafeAreaFor(const umbra::player::TextCue& cue, const CaptionAreas& areas) {
  return MovesAside(cue, areas) ? areas.beside_menu.value_or(areas.safe)
                                : areas.safe;
}

std::optional<Rect> AreaBesideMenu(const FrameInput& input, const Rect& safe,
                                   float padding) {
  const auto& menu = input.layout->menu;
  if (!input.caption_layout.avoid_controls || !menu.has_value() ||
      !menu->look.has_value() || menu->look->captions_aside <= 0) {
    return std::nullopt;
  }
  const MenuPanelLook& look = *menu->look;
  const float free = (kCaptionAsideMargin * look.scale) -
                     std::min(padding, kCaptionAsideReach * look.scale);
  const float taken = look.captions_aside + free;
  return Rect{input.view_model->modes.rtl ? taken : free, safe.y,
              std::max(0.0F, input.viewport.width - free - taken), safe.height};
}

CaptionCollection CollectCaptionItems(
    const std::vector<const umbra::player::TextCue*>& active_cues,
    const CaptionPaintContext& context, const CaptionAreas& areas,
    double media_time) {
  const float padding = CaptionPadding(context);
  CaptionCollection collection;
  collection.items.resize(active_cues.size());
  std::vector<std::string> regions;
  for (std::size_t index = 0; index < active_cues.size(); ++index) {
    const umbra::player::TextCue& cue = *active_cues[index];
    CaptionItem& item = collection.items[index];
    item.cue = &cue;
    const bool is_ass =
        cue.ass_placement != umbra::player::AssCuePlacement::kNotAss;
    umbra::text::CaptionCueLayout layout = CaptionLayoutOf(cue, context);
    const bool in_flow = IsRegionFlow(cue);
    const float inline_extent =
        cue.vertical ? areas.safe.height : SafeAreaFor(cue, areas).width;
    float max_width =
        is_ass ? std::numeric_limits<float>::infinity()
               : std::max(0.0F, (inline_extent * layout.size_percent /
                                 static_cast<float>(std::centi::den)) -
                                    (2 * padding));
    if (in_flow) {
      max_width =
          std::max(0.0F, RegionFlowRect(cue, areas.safe).width - (2 * padding));
    }
    item.paint = ShapeCaption(cue, context, media_time, max_width,
                              RunSizeFactor(cue, areas.ass),
                              CueLanguage(*context.input, cue));
    if (in_flow) {
      collection.flow.push_back(index);
      continue;
    }
    layout.width = item.paint.size.width + (2 * padding);
    layout.height = item.paint.size.height + (2 * padding);
    layout.region_id = is_ass ? 0 : RegionId(cue.region, regions);
    CaptionGroup& text =
        MovesAside(cue, areas) ? collection.beside : collection.plain;
    CaptionGroup& group = is_ass ? collection.ass : text;
    group.layouts.push_back(layout);
    group.indices.push_back(index);
  }
  return collection;
}

umbra::text::CaptionRect AsCaptionRect(const Rect& rect) {
  return {.x = rect.x, .y = rect.y, .width = rect.width, .height = rect.height};
}

Rect AsRect(const umbra::text::CaptionRect& rect) {
  return {rect.x, rect.y, rect.width, rect.height};
}

struct CaptionDestination {
  Point displacement;
  Rect target;
};

CaptionDestination MoveCaption(
    const FrameInput& input, const CaptionMotions::Key& key, const Rect& home,
    const Rect& safe, std::span<const umbra::text::CaptionRect> obstacles) {
  const auto box = AsCaptionRect(home);
  const bool overlaps =
      std::ranges::any_of(obstacles, [&](const auto& obstacle) {
        return !home.Intersected(AsRect(obstacle)).Empty();
      });
  const auto area = AsCaptionRect(overlaps ? safe : safe.United(home));
  auto placed = box;
  auto target = box;
  if (input.caption_motions == nullptr) {
    placed = umbra::text::AvoidCaptionUi(box, area, obstacles);
    target = placed;
  } else {
    auto& entry = input.caption_motions->entries[key];
    entry.seen = true;
    constexpr double kMicrosPerMillisecond = std::kilo::num;
    const double now =
        static_cast<double>(input.now_us) / kMicrosPerMillisecond;
    placed = entry.motion.Update(
        box, area, obstacles, now,
        input.reduced_motion || input.tv_caption_drop.has_value());
    target = entry.motion.Target(box, area);
    input.caption_motions->active |= entry.motion.Active(now);
  }
  return {.displacement = {placed.x - home.x, placed.y - home.y},
          .target = AsRect(target)};
}

struct CueGroup {
  CaptionMotions::Key key;
  std::vector<CaptionItem*> members;
  Rect home;
  Rect safe;
};

Rect SafeCaptionArea(const FrameInput& input, const Rect& area) {
  const auto insets = CaptionInsetsOf(input, area);
  return {area.x + insets.left, area.y + insets.top,
          std::max(0.0F, area.width - insets.left - insets.right),
          std::max(0.0F, area.height - insets.top - insets.bottom)};
}

CaptionMotions::Key MotionKey(const FrameInput& input,
                              const umbra::player::TextCue& cue) {
  const auto index = static_cast<std::size_t>(&cue - input.captions->data());
  CaptionMotions::Key key;
  if (index < input.caption_tracks.size()) {
    key.track = input.caption_tracks[index];
  }
  if (cue.has_region_box && !cue.region.empty()) {
    key.region = cue.region;
  } else {
    key.cue = cue.id;
    key.start = cue.start_time;
  }
  return key;
}

Rect PaintedBounds(const CaptionItem& item,
                   const CaptionPaintContext& context) {
  const auto& preferences = context.input->caption_preferences;
  const float margin =
      CaptionColour(context.look->window, preferences.window_color,
                    preferences.window_opacity)
                  .alpha > 0
          ? CaptionPadding(context)
          : 0.0F;
  Rect bounds = item.box.Inflated(margin);
  if (item.clip.has_value()) {
    bounds = bounds.Intersected(*item.clip);
  }
  if (item.region_fill.has_value() &&
      RegionFillColour(*item.cue, preferences).alpha > 0) {
    bounds = bounds.United(*item.region_fill);
  }
  return bounds;
}

std::vector<CueGroup> GroupCaptions(const CaptionPaintContext& context,
                                    const CaptionAreas& areas,
                                    std::span<CaptionItem> items) {
  const auto& input = *context.input;
  std::vector<CueGroup> groups;
  for (CaptionItem& item : items) {
    if (!item.placed) {
      continue;
    }
    const auto& cue = *item.cue;
    const auto key = MotionKey(input, cue);
    const auto bounds = PaintedBounds(item, context);
    if (bounds.Empty()) {
      continue;
    }
    const bool is_ass =
        cue.ass_placement != umbra::player::AssCuePlacement::kNotAss;
    auto group = std::ranges::find_if(groups, [&](const CueGroup& existing) {
      if (!key.region.empty()) {
        return key == existing.key &&
               SameRegionFlow(cue, *existing.members.front()->cue);
      }
      const auto& first = *existing.members.front()->cue;
      return !is_ass &&
             first.ass_placement == umbra::player::AssCuePlacement::kNotAss &&
             cue.line_auto && first.line_auto && first.region.empty() &&
             cue.position == first.position && cue.vertical == first.vertical &&
             existing.key.track == key.track &&
             existing.home.x < bounds.Right() &&
             existing.home.Right() > bounds.x &&
             existing.home.y <= bounds.Bottom() &&
             existing.home.Bottom() >= bounds.y;
    });
    if (group == groups.end()) {
      groups.push_back({.key = key,
                        .members = {&item},
                        .home = bounds,
                        .safe = is_ass ? SafeCaptionArea(input, areas.ass)
                                       : SafeAreaFor(cue, areas)});
    } else {
      group->home = group->home.United(bounds);
      group->members.push_back(&item);
    }
  }
  return groups;
}

Point SlideBesideMenu(const FrameInput& input, const CaptionMotions::Key& key,
                      const Rect& placed, bool beside) {
  if (input.caption_motions == nullptr) {
    return {};
  }
  auto& entry = input.caption_motions->entries[key];
  const Point middle = placed.Centre();
  if (entry.beside_menu != beside) {
    entry.beside_menu = beside;
    entry.slide =
        entry.middle.has_value() && !input.reduced_motion
            ? Point{entry.middle->x - middle.x, entry.middle->y - middle.y}
            : Point{};
    entry.slide_us = input.now_us;
  }
  constexpr auto kMicrosPerMillisecond = static_cast<float>(std::kilo::num);
  const float progress = static_cast<float>(input.now_us - entry.slide_us) /
                         (kMicrosPerMillisecond * kCaptionAsideMs);
  Point offset;
  if (progress < 1 && (entry.slide.x != 0 || entry.slide.y != 0)) {
    const float left = 1 - EvaluateEasing(kMenuEnterEase, progress);
    offset = {entry.slide.x * left, entry.slide.y * left};
    input.caption_motions->active = true;
  }
  entry.middle = Point{middle.x + offset.x, middle.y + offset.y};
  return offset;
}

void AvoidCaptionObstacles(const CaptionPaintContext& context,
                           const CaptionAreas& areas,
                           std::span<CaptionItem> items,
                           std::span<const umbra::text::CaptionRect> occupied) {
  if (!context.input->caption_layout.avoid_controls) {
    return;
  }
  auto groups = GroupCaptions(context, areas, items);
  const auto clear = [occupied](const CueGroup& group) {
    return std::ranges::none_of(occupied, [&](const auto& obstacle) {
      return !group.home.Intersected(AsRect(obstacle)).Empty();
    });
  };
  std::ranges::stable_partition(groups, clear);
  std::vector<std::pair<Rect, Rect>> settled;
  std::vector<umbra::text::CaptionRect> obstacles(occupied.begin(),
                                                  occupied.end());
  for (const CueGroup& group : groups) {
    obstacles.resize(occupied.size());
    for (const auto& [original, target] : settled) {
      if (original.Intersected(group.home).Empty()) {
        obstacles.push_back(AsCaptionRect(target));
      }
    }
    const auto [moved, target] = MoveCaption(*context.input, group.key,
                                             group.home, group.safe, obstacles);
    settled.emplace_back(group.home, target);
    const Point slide =
        SlideBesideMenu(*context.input, group.key, group.home.Translated(moved),
                        MovesAside(*group.members.front()->cue, areas));
    const Point delta{moved.x + slide.x, moved.y + slide.y};
    for (CaptionItem* item : group.members) {
      item->box = item->box.Translated(delta);
      if (item->clip.has_value()) {
        item->clip = item->clip->Translated(delta);
      }
      if (item->region_fill.has_value()) {
        item->region_fill = item->region_fill->Translated(delta);
      }
    }
  }
}

void PaintCaptions(DrawList* list, const FrameInput& input, const Style& style,
                   std::span<const umbra::text::CaptionRect> occupied) {
  const auto& preferences = input.caption_preferences;
  if (!preferences.enabled.value_or(true) || input.captions == nullptr ||
      input.captions->empty()) {
    return;
  }
  const auto active_cues = ActiveCaptions(input);
  const float density =
      std::isfinite(input.pixel_density) && input.pixel_density > 0
          ? input.pixel_density
          : 1.0F;
  const double max_size =
      static_cast<double>(kGlyphAtlasSize) /
      (static_cast<double>(kCaptionGlyphAtlasSafetyDivisor) * density);
  const Rect viewport{0, 0, input.viewport.width, input.viewport.height};
  const Rect ass_area = input.video_rect.Empty() ? viewport : input.video_rect;
  const CaptionLook look =
      CaptionLookFor(input.caption_appearance, preferences);
  penumbra::CaptionPreferences sized = preferences;
  sized.font_size_scale = look.font_size_scale;
  const float scale = CaptionScale(
      sized, LargestCaptionSize(active_cues, style, max_size, ass_area),
      max_size);
  const CaptionPaintContext context{.input = &input,
                                    .style = &style,
                                    .scale = scale,
                                    .max_size = max_size,
                                    .font = CaptionFontSize(input, style),
                                    .look = &look};
  const double media_time = static_cast<double>(input.media_time_us) / 1.0e6;
  const float padding = CaptionPadding(context);
  const Rect safe_area = SafeCaptionArea(input, viewport);
  const CaptionAreas areas{
      .safe = safe_area,
      .ass = ass_area,
      .beside_menu = AreaBesideMenu(input, safe_area, padding)};
  CaptionCollection collection =
      CollectCaptionItems(active_cues, context, areas, media_time);
  std::vector<CaptionItem>& items = collection.items;
  CaptionGroup& plain = collection.plain;
  CaptionGroup& ass = collection.ass;
  auto insets = CaptionInsetsOf(input, viewport);
  PlaceCaptions(items, viewport, insets, plain.layouts, plain.indices);
  PlaceCaptions(items, ass_area, CaptionInsetsOf(input, ass_area), ass.layouts,
                ass.indices);
  if (areas.beside_menu.has_value()) {
    const Rect& beside = *areas.beside_menu;
    insets.left = 0;
    insets.right = 0;
    PlaceCaptions(items, Rect{beside.x, 0, beside.width, viewport.height},
                  insets, collection.beside.layouts, collection.beside.indices);
  }
  PlaceRegionFlows(items, collection.flow, safe_area, padding, media_time);
  std::vector<const CaptionItem*> to_paint;
  for (const CaptionItem& item : items) {
    if (item.placed) {
      to_paint.push_back(&item);
    }
  }
  const float delta = CaptionOffsetDelta(input, to_paint);
  for (CaptionItem& item : items) {
    item.box.y += delta;
    if (item.clip.has_value()) {
      item.clip->y += delta;
    }
    if (HasRegionFill(*item.cue)) {
      item.region_fill =
          RegionFlowRect(*item.cue, safe_area).Translated(Point{0, delta});
    }
  }
  AvoidCaptionObstacles(context, areas, items, occupied);
  PaintRegionBackgrounds(list, input, to_paint);
  for (const CaptionItem* item : to_paint) {
    const ClipScope clip(list, *item);
    const ShearScope shear(list, *item);
    PaintCaptionWindow(list, *item, context);
  }
  for (const CaptionItem* item : to_paint) {
    const ClipScope clip(list, *item);
    const ShearScope shear(list, *item);
    PaintCaptionBackground(list, *item, context);
    PaintCaptionRunBackgrounds(list, *item, context);
  }
  for (const CaptionItem* item : to_paint) {
    const ClipScope clip(list, *item);
    const ShearScope shear(list, *item);
    PaintCaptionText(list, *item, context);
  }
}

Rect FitInside(const Rect& region, float aspect) {
  float width = region.width;
  float height = width / aspect;
  if (height > region.height) {
    height = region.height;
    width = height * aspect;
  }
  return Rect{region.x + ((region.width - width) / 2),
              region.y + ((region.height - height) / 2), width, height};
}

Rect RootContainerOf(const umbra::player::BitmapCue& cue, const Rect& area) {
  const double aspect = cue.root_aspect_ratio;
  if (!std::isfinite(aspect) || aspect <= 0 || area.Empty()) {
    return area;
  }
  return FitInside(area, static_cast<float>(aspect));
}

Rect BitmapRegionOf(const umbra::player::BitmapCue& cue, const Rect& area,
                    const Rect& safe, float density) {
  if (cue.has_region) {
    const auto fraction = [](double percent) {
      return static_cast<float>(percent / static_cast<double>(std::centi::den));
    };
    const Rect root = RootContainerOf(cue, area);
    return Rect{root.x + (root.width * fraction(cue.region_x_percent)),
                root.y + (root.height * fraction(cue.region_y_percent)),
                root.width * fraction(cue.region_width_percent),
                root.height * fraction(cue.region_height_percent)};
  }
  const float natural_width = static_cast<float>(cue.width) / density;
  const float natural_height = static_cast<float>(cue.height) / density;
  const float scale = std::min(
      {1.0F, safe.width / natural_width, safe.height / natural_height});
  const float width = natural_width * scale;
  const float height = natural_height * scale;
  return Rect{safe.x + ((safe.width - width) / 2), safe.Bottom() - height,
              width, height};
}

Rect KeepInside(Rect rect, const Rect& safe) {
  rect.x =
      std::clamp(rect.x, safe.x, std::max(safe.x, safe.Right() - rect.width));
  rect.y =
      std::clamp(rect.y, safe.y, std::max(safe.y, safe.Bottom() - rect.height));
  return rect;
}

void PaintBitmapCaptions(DrawList* list, const FrameInput& input,
                         std::span<const umbra::text::CaptionRect> occupied) {
  if (!input.caption_preferences.enabled.value_or(true) ||
      input.caption_bitmaps == nullptr || input.caption_bitmaps->empty()) {
    return;
  }
  const float density =
      std::isfinite(input.pixel_density) && input.pixel_density > 0
          ? input.pixel_density
          : 1.0F;
  const Rect viewport{0, 0, input.viewport.width, input.viewport.height};
  const Rect area = input.video_rect.Empty() ? viewport : input.video_rect;
  const Rect safe = SafeCaptionArea(input, area);
  const double media_time = static_cast<double>(input.media_time_us) / 1.0e6;
  std::vector<std::pair<Rect, std::shared_ptr<const umbra::player::BitmapCue>>>
      placements;
  for (const auto& cue : *input.caption_bitmaps) {
    if (cue == nullptr || cue->width == 0 || cue->height == 0 ||
        media_time < cue->start_time || media_time >= cue->end_time ||
        safe.Empty()) {
      continue;
    }
    const Rect placed = BitmapRegionOf(*cue, area, safe, density);
    if (!placed.Empty()) {
      Rect home = KeepInside(placed, safe);
      if (input.caption_layout.avoid_controls) {
        const CaptionMotions::Key key{.track = {},
                                      .region = {},
                                      .cue = cue->id,
                                      .start = cue->start_time,
                                      .bitmap = cue.get()};
        home = home.Translated(
            MoveCaption(input, key, home, safe, occupied).displacement);
      }
      placements.emplace_back(home, cue);
    }
  }
  if (placements.empty()) {
    return;
  }
  list->PushClip(viewport);
  for (const auto& [rect, cue] : placements) {
    list->DrawImage(rect, cue);
  }
  list->PopClip();
}

Window WindowOf(const umbra::ui::SeekBarSection& seek_bar) {
  if (seek_bar.window_end_us > seek_bar.window_start_us) {
    return Window{.start = seek_bar.window_start_us,
                  .end = seek_bar.window_end_us};
  }
  return Window{.start = 0,
                .end = seek_bar.duration_known ? seek_bar.duration_us : 0};
}

double FractionOf(const Window& window, Micros position_us) {
  if (window.end <= window.start) {
    return 0;
  }
  return std::clamp(static_cast<double>(position_us - window.start) /
                        static_cast<double>(window.end - window.start),
                    0.0, 1.0);
}

struct TrackLook {
  std::optional<double> preview;
  LineDrawing line;
  float height = 0;
  float rail_opacity = 0;
  float knob_scale = 0;
  bool near = false;
  bool awake = false;
  bool tv_focus = false;
};

class Painter {
 public:
  explicit Painter(const FrameInput& input)
      : input_(input),
        style_(*input.style),
        view_model_(input.view_model),
        layout_(input.layout),
        list_(input.caption_fonts == nullptr
                  ? nullptr
                  : input.caption_fonts->Attachments()) {}

  DrawList Run() {
    const ControlView* replay = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kReplayCentre);
    const bool ended = (replay != nullptr || view_model_->modes.live_ended) &&
                       view_model_->modes.chrome_visible;
    const bool menu_covers_chrome = MenuCoversChrome();
    const bool minimal =
        layout_->viewport_controls == umbra::ui::ViewportControls::kMinimal;
    const bool captions =
        !ended && !menu_covers_chrome && !minimal &&
        !StatisticsCoverCaptions() && !layout_->statistics_code.has_value() &&
        !SeekPreviewHidesCaptions() &&
        !(view_model_->modes.compact_messages &&
          IsNarrowLandscape(input_.viewport) &&
          (layout_->spinner || layout_->reconnecting || layout_->notice ||
           input_.leaving_notice != nullptr)) &&
        input_.caption_preferences.enabled.value_or(true) &&
        ((input_.captions != nullptr && !input_.captions->empty()) ||
         (input_.caption_bitmaps != nullptr &&
          !input_.caption_bitmaps->empty()));
    collect_occupied_ = captions && input_.caption_layout.avoid_controls;
    clip_ = {0, 0, input_.viewport.width, input_.viewport.height};
    if (input_.animator != nullptr) {
      bottom_region_height_ = RegionBox("bottom").height;
    }
    UpdateThemedTrack();
    UpdateVolumeLine();
    if (view_model_->modes.reconnecting.has_value()) {
      list_.FillRoundedRect(
          {0, 0, layout_->viewport.width, layout_->viewport.height}, 0,
          kReconnectPictureShade);
    }
    PaintBottomShade(ended);
    if (ended) {
      list_.FillRoundedRect(
          {0, 0, layout_->viewport.width, layout_->viewport.height}, 0,
          kReplayShade);
    }
    const auto background = list_.Size();
    if (layout_->error.has_value()) {
      PaintError(*layout_->error);
    } else if (!StatisticsFillPlayer()) {
      if (input_.slide_chrome_opacity < 1) {
        list_.PushMotion({}, input_.slide_chrome_opacity);
        PaintControls(ended);
        list_.PopMotion();
      } else {
        PaintControls(ended);
      }
    }
    if (input_.caption_motions != nullptr) {
      input_.caption_motions->active = false;
    }
    if (captions) {
      const auto first = list_.Size();
      Pose shown;
      shown.opacity =
          input_.menu_pose.covered_opacity * input_.slide_chrome_opacity;
      Moved(shown, {}, [&] {
        AboveCaptionStrip(
            0, [&] { PaintBitmapCaptions(&list_, input_, occupied_); });
        AboveCaptionStrip(style_.small, [&] {
          PaintCaptions(&list_, input_, style_, occupied_);
        });
      });
      list_.MoveToBack(first, background);
    }
    if (input_.caption_motions != nullptr) {
      auto& entries = input_.caption_motions->entries;
      std::erase_if(entries,
                    [](const auto& item) { return !item.second.seen; });
      for (auto& [key, entry] : entries) {
        entry.seen = false;
      }
    }
    PaintStatistics();
    if (layout_->notice.has_value()) {
      PaintNotice(*layout_->notice);
    } else if (input_.leaving_notice != nullptr && !StatisticsFillPlayer()) {
      PaintNotice(*input_.leaving_notice);
    }
    return std::move(list_);
  }

 private:
  [[nodiscard]] bool StatisticsFillPlayer() const {
    return layout_->statistics_panel.has_value() &&
           layout_->statistics_panel->small && !view_model_->modes.touch_input;
  }

  [[nodiscard]] bool StatisticsCoverCaptions() const {
    return layout_->statistics_panel.has_value() &&
           layout_->viewport.width < kCompactPlayerWidth;
  }

  [[nodiscard]] bool StatisticsShown() const {
    return layout_->statistics_panel.has_value() ||
           layout_->statistics_code.has_value();
  }

  void PaintStatistics() {
    const StatisticsPaint paint{
        .now_us = input_.now_us,
        .readings_us = input_.statistics_readings_us,
        .reduced_motion = input_.reduced_motion,
        .television = view_model_->modes.layout == umbra::ui::Layout::kTv,
        .glass = input_.glass_surfaces};
    if (layout_->statistics_panel.has_value()) {
      Occupy(layout_->statistics_panel->panel);
      PaintStatisticsPanel(list_, *layout_->statistics_panel, paint);
    }
    const auto& code = layout_->statistics_code;
    if (code.has_value()) {
      float lift = code->lift;
      if (input_.chrome_motion != nullptr) {
        lift = input_.chrome_motion->statistics_code.Advance(
            lift, input_.now_us,
            input_.reduced_motion ? 0 : kStatisticsCodeGlideUs);
      }
      PaintStatisticsCode(list_, *code, paint, lift);
    } else if (input_.chrome_motion != nullptr) {
      input_.chrome_motion->statistics_code =
          ChromeTransition(kStatisticsCodeGlide);
    }
  }

  [[nodiscard]] float HoldProgress() const {
    const auto& statistics = view_model_->modes.statistics;
    if (!statistics.has_value() || !statistics->holding) {
      return 0;
    }
    const auto since =
        static_cast<float>(input_.now_us - statistics->hold_started_us -
                           umbra::ui::kStatisticsRevealUs);
    return std::clamp(since / kStatisticsHoldAnimationUs, 0.0F, 1.0F);
  }

  void PaintControls(bool ended) {
    const bool menu_covers_chrome = MenuCoversChrome();
    const bool over_disc = RingOverDisc();
    const bool over_chrome =
        over_disc && input_.chrome_alpha > 0 &&
        layout_->viewport_controls == umbra::ui::ViewportControls::kMinimal;
    PaintControlsBeforeChrome(menu_covers_chrome, over_disc, over_chrome);
    if (input_.chrome_alpha > 0) {
      PaintVisibleChrome(ended, menu_covers_chrome, over_chrome);
    } else {
      PaintRestingControls(menu_covers_chrome);
    }
  }

  void PaintControlsBeforeChrome(bool menu_covers_chrome, bool over_disc,
                                 bool over_chrome) {
    if (!over_disc) {
      PaintWaiting();
    }
    if (!menu_covers_chrome) {
      PaintSeekFeedback();
      PaintSkipFeedback();
      if (!StatisticsShown()) {
        PaintCentrePlay();
      }
    }
    if (over_disc && !over_chrome) {
      PaintWaiting();
    }
  }

  void PaintVisibleChrome(bool ended, bool menu_covers_chrome,
                          bool over_chrome) {
    const bool hold_to_band = view_model_->modes.ad_active &&
                              input_.animator != nullptr &&
                              input_.animator->Active(input_.now_us);
    if (hold_to_band) {
      list_.PushClip(layout_->band);
      clip_ = clip_.Intersected(layout_->band);
    }
    if (!menu_covers_chrome) {
      PaintChromeUnderMenu(ended);
    }
    if (hold_to_band) {
      list_.PopClip();
      clip_ = {0, 0, input_.viewport.width, input_.viewport.height};
    }
    if (!menu_covers_chrome) {
      PaintLiveEnded();
      if (!UpNextUnderChrome()) {
        PaintUpNext();
      }
    }
    if (over_chrome) {
      PaintWaiting();
    }
    PaintMenuOverlay();
  }

  void PaintChromeUnderMenu(bool ended) {
    if (UpNextUnderChrome()) {
      PaintUpNext();
    }
    Pose covered;
    covered.opacity = input_.menu_pose.covered_opacity;
    covered.translate = {0, input_.menu_pose.covered_drop};
    Moved(covered, {}, [&] { PaintChrome(ended); });
  }

  void PaintMenuOverlay() {
    if (layout_->menu.has_value()) {
      Occupy(layout_->menu->panel);
      PaintMovingMenu(*layout_->menu);
    } else if (input_.menu_pose.leaving != nullptr) {
      PaintMovingMenu(*input_.menu_pose.leaving);
    }
  }

  void PaintRestingControls(bool menu_covers_chrome) {
    if (menu_covers_chrome) {
      return;
    }
    PaintRestingTrack();
    PaintLiveEnded();
    PaintUpNext();
  }

  [[nodiscard]] bool MenuCoversChrome() const {
    return layout_->MenuCoversChrome() && !input_.menu_pose.shows_covered;
  }

  void PaintMovingMenu(const MenuLayout& menu) {
    const MenuPose& motion = input_.menu_pose;
    Pose pose;
    pose.opacity = motion.opacity;
    pose.scale = {motion.scale, motion.scale};
    pose.scale_origin = {motion.origin, 1};
    pose.translate = {motion.shift_x, motion.shift_y};
    Moved(pose, menu.panel, [&] {
      Interaction interaction = input_.interaction;
      interaction.fill_focus = FillFocus();
      interaction.pointer_focus_hidden = !KeyboardFocus();
      PaintMenu(list_, menu, style_, interaction, input_.chrome_alpha,
                motion.page, input_.glass_surfaces);
    });
  }

  void PaintLiveEnded() {
    if (!layout_->live_ended.has_value()) {
      return;
    }
    list_.PushMotion(Affine::Translation(
                         0, (1 - input_.ending_alpha) * kUpNextNoticeEnterRise),
                     input_.ending_alpha);
    for (const TextBlock& line : layout_->live_ended->lines) {
      PaintText(line.shaped, line.origin, line.font_size, kLiveEndedText,
                GlyphStyle{.bold = true, .italic = false, .sideways = false});
    }
    list_.PopMotion();
  }

  void PaintUpNext() {
    if (layout_->up_next.has_value()) {
      Occupy(layout_->up_next->card);
    }
    PaintUpNextCard(
        list_, *layout_, style_,
        UpNextPaint{
            .progress = input_.up_next_progress,
            .counting = view_model_->modes.up_next_seconds.value_or(0) > 0,
            .focus = KeyboardFocus() ? view_model_->focus.target : std::nullopt,
            .fill_focus = FillFocus(),
            .entered = input_.ending_alpha,
            .glass = input_.glass_surfaces,
            .television = view_model_->modes.layout == umbra::ui::Layout::kTv});
  }

  [[nodiscard]] bool UpNextUnderChrome() const {
    return layout_->up_next.has_value() && layout_->up_next->full_height;
  }

  void Occupy(const Rect& rect, float alpha = 1.0F) {
    if (!collect_occupied_ || alpha * opacity_ <= 0) {
      return;
    }
    const Rect clipped = transform_.Bounds(rect).Intersected(clip_);
    if (group_ != nullptr) {
      *group_ = group_->United(clipped);
      return;
    }
    AddOccupied(clipped);
  }

  template <typename Paint>
  void AboveCaptionStrip(float padding, Paint paint) {
    const auto& placement = layout_->captions;
    if (!collect_occupied_ || !placement.has_value()) {
      paint();
      return;
    }
    const auto [width, height] = input_.viewport;
    const float drop =
        input_.tv_caption_drop.value_or(input_.chrome_alpha > 0 ? 0 : 1);
    const float top =
        height + padding - std::lerp(placement->shown, placement->hidden, drop);
    occupied_.push_back(AsCaptionRect(Rect{0, top, width, height - top}));
    paint();
    occupied_.pop_back();
  }

  void AddOccupied(const Rect& rect) {
    if (rect.Empty() || std::ranges::any_of(occupied_, [&](const auto& other) {
          return rect.Intersected(AsRect(other)) == rect;
        })) {
      return;
    }
    occupied_.push_back(AsCaptionRect(rect));
  }

  [[nodiscard]] bool KeyboardFocus() const {
    return !view_model_->modes.touch_input &&
           (!input_.interaction.pointer_focus_hidden ||
            view_model_->modes.remote_input);
  }

  [[nodiscard]] bool FillFocus() const {
    return !input_.high_contrast &&
           (view_model_->modes.layout == umbra::ui::Layout::kTv ||
            !view_model_->modes.focus_ring);
  }

  [[nodiscard]] bool Focused(ControlId id) const {
    return KeyboardFocus() && view_model_->focus.target == id;
  }

  [[nodiscard]] bool Hovered(ControlId id) const {
    return input_.interaction.hover.has_value() &&
           *input_.interaction.hover == id;
  }

  [[nodiscard]] bool Pressed(ControlId id) const {
    return Hovered(id) && input_.interaction.pressed.has_value() &&
           *input_.interaction.pressed == id;
  }

  [[nodiscard]] Micros Position() const {
    return ExtrapolatedPosition(view_model_->seek_bar, input_.now_us);
  }

  [[nodiscard]] const umbra::ui::ProgressStyle* ThemedProgress() const {
    const auto& theme = view_model_->progress.style;
    return theme.has_value() && !view_model_->modes.ad_active &&
                   !input_.high_contrast
               ? &*theme
               : nullptr;
  }

  [[nodiscard]] bool NearControls() const {
    const auto pointer = input_.interaction.pointer;
    const auto viewport = input_.viewport;
    return view_model_->modes.layout != umbra::ui::Layout::kTv &&
           (viewport.height > viewport.width ||
            (pointer.has_value() && clip_.Contains(*pointer) &&
             pointer->y > viewport.height * kChromeProximityStart));
  }

  [[nodiscard]] float Animate(ChromeTransition ThemedChromeMotion::* member,
                              float value, std::int64_t duration_us) const {
    return input_.chrome_motion == nullptr
               ? value
               : (input_.chrome_motion->*member)
                     .Advance(value, input_.now_us,
                              input_.reduced_motion ? 0 : duration_us);
  }

  [[nodiscard]] float CaptionsInk(const ControlView& view) const {
    const bool full = view.id != ControlId::kCaptions || view.pressed == true ||
                      Focused(view.id);
    return full ? 1 : kCaptionsOffOpacity;
  }

  [[nodiscard]] Rect CaptionsIcon(const Rect& icon,
                                  const ControlView& view) const {
    if (view.id != ControlId::kCaptions) {
      return icon;
    }
    const float side = icon.width * CaptionsPopScale(view);
    return Rect{icon.Centre().x - (side / 2), icon.Centre().y - (side / 2),
                side, side};
  }

  [[nodiscard]] float CaptionsPopScale(const ControlView& view) const {
    ThemedChromeMotion* motion = input_.chrome_motion;
    if (motion == nullptr || input_.reduced_motion) {
      return 1;
    }
    const bool on = view.pressed == true;
    if (motion->captions_on.value_or(on) != on) {
      motion->captions_pop.Snap(false);
    }
    motion->captions_on = on;
    return std::lerp(
        kCaptionsPopScale, 1.0F,
        motion->captions_pop.Advance(true, input_.now_us,
                                     kCaptionsPopDurationUs, kCaptionsPopEase));
  }

  [[nodiscard]] bool OverThemedTrack(const ControlLayout& seek, Point pointer,
                                     float rest_height,
                                     bool near_wakes = true) const {
    const auto* view = umbra::ui::FindControl(view_model_->controls.controls,
                                              ControlId::kSeekBar);
    if (view == nullptr || !view->enabled || seek.track.Empty() ||
        (layout_->menu.has_value() && layout_->menu->panel.Contains(pointer))) {
      return false;
    }
    const float height = input_.chrome_motion == nullptr
                             ? rest_height
                             : input_.chrome_motion->track_height.Current(
                                   rest_height, input_.now_us);
    const float top = seek.region == "edge"
                          ? seek.track.Bottom() - height
                          : seek.track.Centre().y - (height / 2);
    if (near_wakes &&
        view_model_->progress.wake == umbra::ui::ProgressWake::kProximity) {
      return std::hypot(std::max({seek.track.x - pointer.x,
                                  pointer.x - seek.track.Right(), 0.0F}),
                        std::max({top - pointer.y, pointer.y - (top + height),
                                  0.0F})) <=
             static_cast<float>(view_model_->progress.proximity_px);
    }
    const Rect hover{seek.track.x - kTrackHoverSide, top - kTrackHoverVertical,
                     seek.track.width + (2 * kTrackHoverSide),
                     height + (2 * kTrackHoverVertical)};
    return hover.Contains(pointer);
  }

  [[nodiscard]] std::optional<double> TrackPreview(float rest_height) const {
    if (const auto& scrub = view_model_->seek_bar.scrub; scrub.has_value()) {
      return scrub->fraction;
    }
    const ControlLayout* seek = layout_->Find(ControlId::kSeekBar);
    const auto pointer = input_.interaction.pointer;
    if (view_model_->modes.chrome_visible && seek != nullptr &&
        pointer.has_value() && OverThemedTrack(*seek, *pointer, rest_height)) {
      return SliderFraction(*seek, pointer->x);
    }
    return std::nullopt;
  }

  [[nodiscard]] float ThemedKnobScale(bool awake_chrome, bool touch_dragging,
                                      bool edge) const {
    if (touch_dragging) {
      return edge ? kEdgeTouchDragKnobScale : kTouchDragKnobScale;
    }
    if (track_look_.tv_focus) {
      return edge ? kEdgeTvFocusKnobScale : kTvFocusKnobScale;
    }
    const auto knob = view_model_->progress.knob;
    if (knob == umbra::ui::ProgressKnob::kNever ||
        (knob == umbra::ui::ProgressKnob::kAwake && !track_look_.awake &&
         !awake_chrome)) {
      return 0;
    }
    return 1.0F;
  }

  void UpdateSeekLine(bool television) {
    const umbra::ui::SeekBarSection& seek_bar = view_model_->seek_bar;
    const Window window = WindowOf(seek_bar);
    const bool held = seek_bar.scrub.has_value();
    const bool ad = view_model_->modes.ad_active;
    const bool pointing = !held && !television && !ad && !input_.touch_input;
    LineMotion still_line;
    LineMotion& line = input_.chrome_motion == nullptr
                           ? still_line
                           : input_.chrome_motion->seek_line;
    track_look_.line = line.Update(
        LineSample{
            .target = PlayheadFraction(seek_bar, Position()),
            .value = static_cast<double>(held ? seek_bar.scrub->position_us
                                              : Position()),
            .rate_per_us = held ? 0 : seek_bar.playhead.rate,
            .tolerance = kSeekJumpUs,
            .fraction_per_unit =
                window.end > window.start
                    ? 1.0 / static_cast<double>(window.end - window.start)
                    : 0.0,
            .pointer = pointing ? track_look_.preview : std::nullopt,
            .held = held,
            .still =
                ad || input_.reduced_motion || (held && input_.touch_input)},
        input_.now_us);
  }

  void UpdateVolumeLine() {
    const ControlView* view = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kVolume);
    if (view == nullptr) {
      if (input_.chrome_motion != nullptr) {
        input_.chrome_motion->volume_line = {};
      }
      return;
    }
    const double span = view->value_max - view->value_min;
    const double fraction =
        span > 0
            ? std::clamp((view->value_now - view->value_min) / span, 0.0, 1.0)
            : 0.0;
    const bool show_soft =
        !input_.volume_held && !input_.volume_touch &&
        view_model_->modes.layout != umbra::ui::Layout::kTv &&
        !view_model_->modes.ad_active;
    std::optional<double> pointer;
    const ControlLayout* volume = layout_->Find(ControlId::kVolume);
    if (show_soft && view_model_->modes.chrome_visible &&
        !layout_->menu.has_value() && volume != nullptr &&
        input_.interaction.pointer.has_value() &&
        volume->hit.Contains(*input_.interaction.pointer)) {
      pointer = SliderFraction(*volume, *input_.interaction.pointer);
    }
    LineMotion still_line;
    LineMotion& line = input_.chrome_motion == nullptr
                           ? still_line
                           : input_.chrome_motion->volume_line;
    volume_line_ =
        line.Update(LineSample{.target = fraction,
                               .value = fraction,
                               .rate_per_us = 0,
                               .tolerance = kVolumeJump,
                               .fraction_per_unit = 1,
                               .pointer = pointer,
                               .held = input_.volume_held,
                               .still = view_model_->modes.ad_active ||
                                        input_.reduced_motion},
                    input_.now_us);
    if (!show_soft) {
      volume_line_.soft.reset();
      volume_line_.solid = volume_line_.dot;
    }
  }

  void UpdateThemedTrack() {
    const auto& progress = view_model_->progress;
    const auto* themed = ThemedProgress();
    if (themed == nullptr) {
      if (input_.chrome_motion != nullptr) {
        input_.chrome_motion->track_height = {};
        input_.chrome_motion->rail_opacity = {};
        input_.chrome_motion->knob_scale = {};
      }
      return;
    }
    const auto& theme = *themed;
    const bool dragging = view_model_->seek_bar.scrub.has_value();
    const bool showing = view_model_->modes.chrome_visible;
    const bool focused = showing && Focused(ControlId::kSeekBar);
    track_look_.preview =
        TrackPreview(static_cast<float>(theme.rest_height_px));
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    UpdateSeekLine(tv);
    const bool tv_focus = focused && FillFocus();
    track_look_.tv_focus = tv_focus;
    const bool wake_by_setting =
        showing && progress.wake == umbra::ui::ProgressWake::kAlways;
    track_look_.awake =
        track_look_.preview.has_value() || focused || wake_by_setting;
    track_look_.near = track_look_.awake || (showing && NearControls());
    const bool touch_chrome = showing && input_.touch_input;
    const bool touch_dragging = touch_chrome && dragging;
    const bool upright_chrome =
        showing &&
        layout_->viewport_controls == umbra::ui::ViewportControls::kUpright;
    const bool enlarged = tv_focus || touch_dragging;
    const auto height = static_cast<float>(
        track_look_.awake ? theme.awake_height_px : theme.rest_height_px);
    const auto theme_opacity = static_cast<float>(
        track_look_.near ? theme.near_opacity : theme.rest_opacity);
    float rail_opacity = track_look_.awake ? kAwakeRailOpacity : theme_opacity;
    if (tv_focus) {
      rail_opacity = kTvFocusRailOpacity;
    } else if (tv) {
      rail_opacity = std::max(kTvRailMinimumOpacity,
                              static_cast<float>(theme.near_opacity));
    }
    track_look_.height =
        Animate(&ThemedChromeMotion::track_height,
                (height + (enlarged ? kFocusTrackGrowth : 0.0F)) *
                    (tv ? kTvTrackScale : 1.0F),
                kTrackHeightDurationUs);
    track_look_.rail_opacity = Animate(&ThemedChromeMotion::rail_opacity,
                                       rail_opacity, kRailOpacityDurationUs);
    const ControlLayout* seek = layout_->Find(ControlId::kSeekBar);
    track_look_.knob_scale =
        Animate(&ThemedChromeMotion::knob_scale,
                ThemedKnobScale(touch_chrome || upright_chrome, touch_dragging,
                                seek != nullptr && seek->region == "edge"),
                kKnobScaleDurationUs);
  }

  [[nodiscard]] const ButtonColours& ColoursFor(ControlId id,
                                                bool disabled) const {
    if (disabled) {
      return style_.disabled;
    }
    if (Pressed(id)) {
      return style_.pressed;
    }
    if (Hovered(id)) {
      return style_.hover;
    }
    if (Focused(id)) {
      return style_.focus;
    }
    return style_.idle;
  }

  template <typename Paint>
  void Moved(const Pose& pose, const Rect& box, Paint paint) {
    if (pose.Still()) {
      paint();
      return;
    }
    const auto motion = pose.Over(box);
    const Affine previous = transform_;
    const float previous_opacity = opacity_;
    transform_ = previous.After(motion);
    opacity_ *= pose.opacity;
    list_.PushMotion(motion, pose.opacity);
    ++moving_;
    paint();
    --moving_;
    list_.PopMotion();
    transform_ = previous;
    opacity_ = previous_opacity;
  }

  void PaintIcon(const Rect& rect, IconId icon, const Rgba& colour, float alpha,
                 const std::optional<IconMotion>& motion) {
    if (!motion.has_value()) {
      Occupy(rect, colour.alpha);
      list_.DrawIcon(rect, icon, colour, icon_shadow_);
      return;
    }
    const Rgba tint = motion->pose.colour.has_value()
                          ? Scaled(*motion->pose.colour, alpha)
                          : colour;
    for (const DecorationMotion& decoration : motion->decorations) {
      Moved(decoration.pose, rect, [&] {
        Occupy(rect, decoration.pose.colour.value_or(colour).alpha * alpha);
        list_.DrawShape(rect, icon, decoration.shape,
                        decoration.pose.colour.has_value()
                            ? Scaled(*decoration.pose.colour, alpha)
                            : colour,
                        ShapeCells{.needed = 1, .stands_in = false},
                        icon_shadow_);
      });
    }
    Moved(motion->pose, rect, [&] {
      Occupy(rect, tint.alpha);
      if (motion->layers.empty()) {
        list_.DrawIcon(rect, icon, tint, icon_shadow_);
      }
      ShapeCells cells{.needed = motion->layers.size(), .stands_in = true};
      for (const IconLayer& layer : motion->layers) {
        list_.DrawShape(
            rect, icon, layer.shape,
            layer.colour.has_value() ? Scaled(*layer.colour, alpha) : tint,
            cells, icon_shadow_);
        cells = ShapeCells{.needed = 0, .stands_in = false};
      }
    });
  }

  [[nodiscard]] std::optional<IconMotion> ControlMotion(
      const ControlLayout& control) const {
    if (input_.animator == nullptr) {
      return std::nullopt;
    }
    return input_.animator->Control(control.id, control.icon_id, input_.now_us);
  }

  void PaintRing(const Rect& around, float radius) {
    if (moving_ > 0) {
      rings_.emplace_back(around, radius);
      return;
    }
    const float gap = style_.tight / 2;
    Occupy(around.Inflated(gap * 2), style_.focus_ring.alpha);
    list_.StrokeRoundedRect(around.Inflated(gap * 2), radius + (gap * 2), gap,
                            Scaled(style_.focus_ring, input_.chrome_alpha));
  }

  void PaintText(const ShapedText& shaped, Point origin, float size,
                 const Rgba& color, GlyphStyle glyph_style = {}) {
    if (collect_occupied_) {
      const auto metrics = input_.shaper->Metrics();
      Occupy(Rect{origin.x, origin.y - (metrics.ascent * size),
                  shaped.advance * size,
                  (metrics.ascent + metrics.descent) * size},
             color.alpha);
    }
    float x = origin.x;
    for (const ShapedGlyph& glyph : shaped.glyphs) {
      list_.DrawGlyph(glyph.glyph,
                      Point{x + (glyph.x_offset * size),
                            origin.y - (glyph.y_offset * size)},
                      size, color, glyph.face_id, glyph_style);
      x += glyph.x_advance * size;
    }
  }

  [[nodiscard]] bool ShowsShadows() const {
    return view_model_->layout.active && view_model_->layout.shadows &&
           (!view_model_->modes.ad_active || layout_->ad_bar.has_value()) &&
           !input_.high_contrast;
  }

  void PaintTextShadow(const ShapedText& shaped, Point origin, float size,
                       float alpha) {
    const float scale = ControlScale();
    float x = origin.x;
    for (const ShapedGlyph& glyph : shaped.glyphs) {
      list_.DrawGlyphShadow(glyph.glyph,
                            Point{x + (glyph.x_offset * size),
                                  origin.y - (glyph.y_offset * size) +
                                      (kControlShadowOffset * scale)},
                            size, ControlShadow(alpha), glyph.face_id,
                            kTimeShadowSigma * scale);
      x += glyph.x_advance * size;
    }
  }

  [[nodiscard]] static Rgba ControlInk(float alpha) {
    Rgba colour = kControlInkColour;
    colour.alpha = alpha;
    return colour;
  }

  [[nodiscard]] static Rgba ControlShadow(float alpha) {
    Rgba colour = kControlShadowColour;
    colour.alpha = alpha;
    return colour;
  }

  [[nodiscard]] float ControlScale() const {
    return view_model_->modes.layout == umbra::ui::Layout::kTv ? kTvControlScale
                                                               : 1.0F;
  }

  void PaintBoxShadow(const Rect& box, float offset, float sigma, float alpha) {
    const float scale = ControlScale();
    for (const ShadowTap& tap : kShadowTaps) {
      Rect moved = box;
      moved.x += tap.x * sigma * scale;
      moved.y += (offset + (tap.y * sigma)) * scale;
      list_.FillRoundedRect(moved, box.height / 2,
                            ControlShadow(ShadowTapAlpha(alpha, tap)));
    }
  }

  struct ButtonPaint {
    Rect face;
    Rect icon;
    float radius = 0;
    Rgba background;
    std::optional<Rgba> replay_disc;
    bool themed_disc = false;
    bool bare_replay = false;
    bool glass_disc = false;
  };

  [[nodiscard]] ButtonPaint PrepareButtonPaint(
      const ControlLayout& control, const ButtonColours& colours) const {
    ButtonPaint paint;
    paint.face = control.hit;
    paint.icon = control.icon;
    paint.radius = style_.button_radius;
    paint.background = colours.background;
    if (layout_->viewport_controls == umbra::ui::ViewportControls::kMinimal &&
        control.id == ControlId::kPlayPause) {
      const auto centre_kind = view_model_->layout.centre_play;
      paint.face = Rect{paint.face.Centre().x - (kMinimalPlaySize / 2.0F),
                        paint.face.Centre().y - (kMinimalPlaySize / 2.0F),
                        kMinimalPlaySize, kMinimalPlaySize};
      if (centre_kind == umbra::ui::CentrePlay::kDisc ||
          centre_kind == umbra::ui::CentrePlay::kGlass) {
        paint.icon =
            paint.icon.Inflated((kMinimalDiscIcon - paint.icon.width) / 2);
        paint.radius = paint.face.width / 2;
        paint.background = kCentrePlayDisc;
      }
    }
    const bool centre_replay = control.id == ControlId::kReplayCentre;
    paint.replay_disc =
        centre_replay ? style_.ReplayDiscColour() : std::nullopt;
    const auto centre_kind = view_model_->layout.centre_play;
    paint.glass_disc = centre_kind == umbra::ui::CentrePlay::kGlass;
    paint.themed_disc =
        centre_replay && !paint.replay_disc.has_value() &&
        (centre_kind == umbra::ui::CentrePlay::kDisc || paint.glass_disc);
    paint.bare_replay =
        centre_replay && !Hovered(control.id) && !Focused(control.id);
    if (centre_replay) {
      paint.radius = paint.face.height / 2;
    }
    return paint;
  }

  void PaintButtonFace(const ButtonPaint& paint, float alpha) {
    if (paint.themed_disc) {
      Occupy(paint.face, kCentrePlayDisc.alpha * alpha);
      PaintCentreDisc(paint.face, paint.glass_disc, alpha);
    } else if (paint.replay_disc.has_value() || !paint.bare_replay) {
      const Rgba fill = paint.replay_disc.value_or(paint.background);
      Occupy(paint.face, fill.alpha * alpha);
      list_.FillRoundedRect(paint.face, paint.radius, Scaled(fill, alpha));
    }
  }

  void PaintTvFocusDisc(const Rect& icon, float alpha) {
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    const bool small = layout_->viewport.width < kSmallPlayerWidth;
    const float room =
        small ? kKeyboardFocusSmallIconRoom : kKeyboardFocusIconRoom;
    const float spread =
        tv ? icon.width * kTvFocusSpread : room * kTvFocusGrowth;
    const float sigma = tv      ? kTvFocusShadowSigma
                        : small ? kKeyboardSmallShadowSigma
                                : kKeyboardWideShadowSigma;
    const float opacity = tv ? kTvFocusShadowOpacity : kKeyboardShadowOpacity;
    const Rect disc = icon.Inflated(spread);
    Occupy(disc, style_.focus_ring.alpha * alpha);
    PaintBoxShadow(disc, kTvFocusShadowOffset * kTvFocusGrowth,
                   sigma * kTvFocusGrowth, opacity * alpha);
    list_.FillRoundedRect(disc, disc.height / 2,
                          Scaled(style_.focus_ring, alpha));
  }

  [[nodiscard]] bool IsMinimalPlayPause(const ControlLayout& control) const {
    return layout_->viewport_controls ==
               umbra::ui::ViewportControls::kMinimal &&
           control.id == ControlId::kPlayPause;
  }

  void PaintButtonContents(const ControlLayout& control,
                           const ControlView& view, const ButtonPaint& paint,
                           const ButtonColours& colours, float icon_alpha,
                           const std::optional<IconMotion>& motion,
                           bool fill_focus) {
    if (control.label.has_value()) {
      const bool at_edge = view_model_->seek_bar.at_live_edge;
      const Rgba& dot = fill_focus ? colours.foreground
                        : at_edge  ? style_.accent
                                   : style_.text_secondary;
      PaintIcon(control.icon, control.icon_id, Scaled(dot, icon_alpha),
                icon_alpha, motion);
      PaintText(control.label->shaped, control.label->origin,
                control.label->font_size,
                Scaled(colours.foreground, icon_alpha));
      return;
    }
    const Rgba& foreground =
        (!fill_focus && (paint.themed_disc || paint.replay_disc.has_value() ||
                         paint.bare_replay))
            ? kReplayForeground
            : colours.foreground;
    Pose turned;
    if (control.id == ControlId::kSettings) {
      turned.rotate = input_.menu_pose.gear_turn;
    }
    const Rect icon = CaptionsIcon(paint.icon, view);
    const float ink_alpha = icon_alpha * CaptionsInk(view);
    Moved(turned, icon, [&] {
      PaintTurnedIcon(icon, control.icon_id, Scaled(foreground, ink_alpha),
                      icon_alpha, motion);
    });
  }

  void PaintHdrButton(const ControlLayout& control, const ControlView& view) {
    if (!control.label.has_value()) {
      return;
    }
    const float alpha =
        input_.chrome_alpha * (view.enabled ? 1.0F : style_.disabled_opacity);
    const bool active = view.pressed.value_or(false);
    const bool hover = Hovered(control.id);
    const bool focus = Focused(control.id);
    const bool key_mode = view_model_->modes.layout == umbra::ui::Layout::kTv ||
                          view_model_->focus.target.has_value();
    const Point centre = control.badge.Centre();
    const float visual_scale = focus ? kHdrBadgeFocusScale : 1.0F;
    const float width = control.badge.width * visual_scale;
    const float height = control.badge.height * visual_scale;
    const float radius = kLiveBadgeRadius * visual_scale;
    const Rect badge{centre.x - (width / 2.0F), centre.y - (height / 2.0F),
                     width, height};
    Rgba fill;
    const Rgba border =
        Scaled(kLiveBadgeWhite,
               hover || active || focus ? 1.0F : kLiveBadgeOutlineOpacity);
    Rgba text = Scaled(kLiveBadgeWhite,
                       hover || active || focus ? 1.0F : kLiveBadgeTextOpacity);
    if (active) {
      fill = key_mode && !focus
                 ? Scaled(kLiveBadgeWhite, kHdrBadgeRemoteOpacity)
                 : kLiveBadgeWhite;
      if (key_mode && !focus) {
        text = kLiveBadgeWhite;
      } else {
        text = kLiveBadgeInk;
      }
    }
    if (focus) {
      fill = kLiveBadgeWhite;
      text = kLiveBadgeInk;
      list_.DrawSoftShadow(
          SoftShadowCommand{.rect = badge,
                            .radius = radius,
                            .offset = kHdrBadgeShadowOffset * visual_scale,
                            .sigma = kHdrBadgeShadowSigma * visual_scale,
                            .alpha = kHdrBadgeShadowOpacity * alpha});
    }
    Occupy(badge, std::max(fill.alpha, border.alpha) * alpha);
    list_.FillAndStrokeRoundedRect(badge, radius, Scaled(fill, alpha),
                                   kLiveBadgeBorder * visual_scale,
                                   Scaled(border, alpha));
    Point origin = control.label->origin;
    origin.x = centre.x + ((origin.x - centre.x) * visual_scale);
    origin.y = centre.y + ((origin.y - centre.y) * visual_scale);
    PaintText(control.label->shaped, origin,
              control.label->font_size * visual_scale, Scaled(text, alpha),
              GlyphStyle{.bold = true, .italic = false, .sideways = false});
    if (focus) {
      const float ring_gap = kHdrBadgeFocusRing / 2.0F;
      const Rect ring = badge.Inflated(ring_gap * visual_scale);
      Occupy(ring.Inflated(ring_gap * visual_scale), alpha);
      list_.StrokeRoundedRect(ring, radius + (ring_gap * visual_scale),
                              kHdrBadgeFocusRing * visual_scale,
                              Scaled(kLiveBadgeWhite, alpha));
    }
  }

  void PaintButton(const ControlLayout& control, const ControlView& view) {
    if (control.id == ControlId::kHdr) {
      PaintHdrButton(control, view);
      return;
    }
    const float alpha = input_.chrome_alpha;
    const bool disabled = !view.enabled;
    const ButtonColours& colours = ColoursFor(control.id, disabled);
    ButtonPaint paint = PrepareButtonPaint(control, colours);
    const bool iconic =
        !control.label.has_value() && !paint.themed_disc &&
        control.region != "centre" && control.id != ControlId::kReplayCentre &&
        layout_->viewport_controls != umbra::ui::ViewportControls::kMinimal;
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    const bool fill_focus = Focused(control.id) && FillFocus() &&
                            (!tv || (iconic && ShowsShadows()));
    PaintButtonFace(paint, alpha);
    if (fill_focus && !iconic) {
      list_.FillRoundedRect(paint.face, paint.radius, ControlInk(alpha));
    }
    if (fill_focus && iconic) {
      paint.icon =
          paint.icon.Inflated(paint.icon.width * (kTvFocusGrowth - 1) / 2);
      PaintTvFocusDisc(paint.icon, alpha);
    }
    float icon_alpha = disabled ? alpha * style_.disabled_opacity : alpha;
    if (IsMinimalPlayPause(control)) {
      const bool spinning =
          layout_->spinner.has_value() && layout_->spinner->ring;
      icon_alpha *= Animate(&ThemedChromeMotion::centre_icon,
                            spinning ? 0.0F : 1.0F, kRingFadeUs);
    }
    const std::optional<IconMotion> motion = ControlMotion(control);
    if (ShowsShadows() && !fill_focus) {
      icon_shadow_ = IconShadow{.offset = kControlShadowOffset * ControlScale(),
                                .sigma = kIconShadowSigma * ControlScale(),
                                .alpha = kIconShadowOpacity * icon_alpha};
    }
    ButtonColours shown = colours;
    if (fill_focus) {
      shown.foreground = kTvFocusInk;
    }
    PaintButtonContents(control, view, paint, shown, icon_alpha, motion,
                        fill_focus);
    icon_shadow_.reset();
    if (Focused(control.id) && !fill_focus) {
      if (iconic) {
        PaintRing(paint.icon.Inflated(kIconRingGap), kIconRingRadius);
      } else {
        PaintRing(paint.face, paint.radius);
      }
    }
  }

  void PaintTvLiveHalo(const Rect& badge, float alpha) {
    const float scale = kTvLiveBadgeFocusScale;
    const Rect halo = badge.Inflated(kTvLiveBadgeFocusSpread * scale);
    const float radius = (kLiveBadgeRadius + kTvLiveBadgeFocusSpread) * scale;
    if (ShowsShadows()) {
      list_.DrawSoftShadow(
          SoftShadowCommand{.rect = halo,
                            .radius = radius,
                            .offset = kTvLiveBadgeShadowOffset * scale,
                            .sigma = kTvLiveBadgeShadowSigma * scale,
                            .alpha = kTvLiveBadgeShadowOpacity * alpha});
    }
    list_.FillRoundedRect(halo, radius, Scaled(kLiveBadgeWhite, alpha));
  }

  void PaintLiveBadge(const ControlLayout& control, const ControlView& view) {
    const bool at_edge = view_model_->seek_bar.at_live_edge;
    const bool fill_focus = Focused(control.id) && FillFocus() &&
                            view_model_->modes.layout != umbra::ui::Layout::kTv;
    const bool hover = Hovered(control.id);
    const float alpha =
        input_.chrome_alpha * (view.enabled ? 1.0F : style_.disabled_opacity);
    const bool tv = view_model_->layout.spacing.has_value() &&
                    view_model_->modes.layout == umbra::ui::Layout::kTv;
    const bool focused = Focused(control.id);
    const bool tv_focus = tv && focused;
    const Point centre = control.badge.Centre();
    const float scale = tv_focus ? kTvLiveBadgeFocusScale : 1.0F;
    const auto scale_point = [centre, scale](Point point) {
      return Point{centre.x + ((point.x - centre.x) * scale),
                   centre.y + ((point.y - centre.y) * scale)};
    };
    const auto scale_box = [&scale_point, scale](const Rect& rect) {
      const Point start = scale_point(Point{rect.x, rect.y});
      return Rect{start.x, start.y, rect.width * scale, rect.height * scale};
    };
    const Rect badge = scale_box(control.badge);
    const Rect dot = scale_box(control.icon);
    Occupy(badge, alpha);
    if (tv_focus) {
      PaintTvLiveHalo(badge, alpha);
    }
    const bool strong = at_edge || hover || tv_focus || fill_focus;
    const float fill = tv && !tv_focus ? kTvLiveBadgeEdgeOpacity : 1.0F;
    list_.FillAndStrokeRoundedRect(
        badge, kLiveBadgeRadius * scale,
        at_edge || tv_focus || fill_focus
            ? Scaled(kLiveBadgeWhite, fill * alpha)
            : Rgba{},
        kLiveBadgeBorder * scale,
        Scaled(kLiveBadgeWhite,
               (strong ? 1.0F : kLiveBadgeOutlineOpacity) * alpha));
    const Rgba& inactive_dot =
        tv_focus || fill_focus ? kLiveBadgeInk : kLiveBadgeWhite;
    const Rgba& dot_colour = fill_focus ? kLiveBadgeInk
                             : at_edge  ? kLiveBadgeRed
                                        : inactive_dot;
    list_.FillRoundedRect(dot, dot.width / 2,
                          Scaled(dot_colour, (at_edge || tv_focus || fill_focus
                                                  ? 1.0F
                                                  : kLiveBadgeDotOpacity) *
                                                 alpha));
    if (control.label.has_value()) {
      const Rgba& ink = tv_focus || fill_focus || (at_edge && !tv)
                            ? kLiveBadgeInk
                            : kLiveBadgeWhite;
      PaintText(control.label->shaped, scale_point(control.label->origin),
                control.label->font_size * scale,
                Scaled(ink, (strong ? 1.0F : kLiveBadgeTextOpacity) * alpha),
                GlyphStyle{.bold = true, .italic = false, .sideways = false});
    }
    if (focused && !tv_focus && !fill_focus) {
      PaintRing(control.badge, kLiveBadgeRadius);
    }
  }

  [[nodiscard]] float TrackAlpha() const {
    const umbra::ui::ProgressSection& progress = view_model_->progress;
    return progress.visible && progress.idle == umbra::ui::IdleMode::kProgress
               ? 1.0F
               : input_.chrome_alpha;
  }

  void PaintRestingTrack() {
    if (layout_->seek_hidden) {
      return;
    }
    const bool minimal = layout_->minimal_track.has_value();
    ControlLayout display_only;
    if (minimal) {
      display_only.id = ControlId::kSeekBar;
      display_only.track = *layout_->minimal_track;
      display_only.rtl = view_model_->modes.control_bar_rtl;
    }
    const ControlLayout* control =
        minimal ? &display_only : layout_->Find(ControlId::kSeekBar);
    const ControlView* view = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kSeekBar);
    if (control != nullptr && view != nullptr && TrackAlpha() > 0) {
      PaintSeek(*control, *view, minimal);
    }
  }

  void PaintSeek(const ControlLayout& control, const ControlView& view,
                 bool minimal = false) {
    const umbra::ui::ProgressSection& progress = view_model_->progress;
    if (const auto* theme = ThemedProgress(); !minimal && theme != nullptr) {
      PaintThemedSeek(control, view, *theme);
      return;
    }
    const bool touch_chrome =
        input_.touch_input && view_model_->modes.chrome_visible;
    const bool resting = progress.visible && !progress.awake && !touch_chrome;
    if (!minimal && resting &&
        progress.rest == umbra::ui::ProgressRest::kHidden) {
      return;
    }
    const float alpha = TrackAlpha();
    const umbra::ui::SeekBarSection& seek_bar = view_model_->seek_bar;
    const Window window = WindowOf(seek_bar);
    const Rect& track = control.track;
    const float radius = minimal ? 0.0F : track.height / 2;
    const double fraction = PlayheadFraction(seek_bar, Position());
    const float played_width = track.width * static_cast<float>(fraction);
    if (!minimal) {
      CutTrackForChapters(control, track, window);
    }
    Moved(minimal ? Pose{} : TrackPose(), track, [&] {
      Occupy(track, alpha);
      PaintTrackSegment(track, control.rtl, 0, track.width,
                        Scaled(style_.track, alpha), radius);
      if (!resting || progress.rest == umbra::ui::ProgressRest::kBuffered) {
        PaintBuffered(seek_bar, window, track, control.rtl,
                      Scaled(style_.buffered, alpha), radius);
      }
      PaintTrackSegment(track, control.rtl, 0, played_width,
                        Scaled(style_.played, alpha), radius);
      if (!minimal) {
        PaintAdMarkers(seek_bar, window, track, control.rtl, alpha);
      }
    });
    chapter_pieces_.clear();
    if (minimal) {
      return;
    }
    const bool knob_shown =
        progress.knob == umbra::ui::ProgressKnob::kAlways ||
        (progress.knob == umbra::ui::ProgressKnob::kAwake && !resting);
    if (knob_shown && view.enabled) {
      PaintSeekKnob(track, control.rtl, played_width, style_.medium,
                    Scaled(style_.accent, alpha));
    }
    if (Focused(control.id)) {
      PaintRing(track.Inflated(style_.small), style_.radius_pill);
    }
  }

  void PaintAdTrack() {
    const std::optional<umbra::ui::AdPlayback>& ad = view_model_->seek_bar.ad;
    if (!layout_->ad_track.has_value() || !ad.has_value()) {
      return;
    }
    const AdTrackLayout& place = *layout_->ad_track;
    const AdBarPose& pose = input_.ad_pose;
    const float alpha = input_.chrome_alpha * pose.line_alpha;
    const float radius = place.square ? 0 : place.track.height / 2;
    const Rect track = GrownAdTrack(place);
    if (!track.Empty()) {
      Occupy(track, alpha);
      list_.FillRoundedRect(
          track, radius, Scaled(kProgressRailColour, kAdRailOpacity * alpha));
    }
    if (!ad->duration_us.has_value() || *ad->duration_us <= 0) {
      return;
    }
    const Micros position = AdElapsed(*ad, input_.now_us);
    const float played =
        track.width * static_cast<float>(static_cast<double>(position) /
                                         static_cast<double>(*ad->duration_us));
    if (played > 0) {
      list_.FillRoundedRect(Rect{track.FromStart(0, played, place.rtl), track.y,
                                 played, track.height},
                            radius, Scaled(kProgressRailColour, alpha));
    }
    if (place.clock.width <= 0) {
      return;
    }
    const ShapedText clock = input_.shaper->ShapeClock(
        FormatClock((*ad->duration_us - position + kClockSecondUs - 1) /
                        kClockSecondUs * kClockSecondUs,
                    false));
    const float time_alpha = input_.chrome_alpha * pose.time_alpha;
    const float slid = pose.opening.has_value() && pose.opening->moves_time
                           ? AdOpeningRoom() * pose.opening->closed
                           : 0.0F;
    Occupy(place.clock, time_alpha);
    PaintText(clock,
              Point{place.clock.x + (place.rtl ? slid : -slid), place.baseline},
              place.font_size, Scaled(style_.text_primary, time_alpha));
  }

  [[nodiscard]] Rect GrownAdTrack(const AdTrackLayout& place) const {
    const AdBarPose& pose = input_.ad_pose;
    const float room = layout_->ad_bar.has_value() && pose.speaker.has_value()
                           ? layout_->ad_bar->speaker_room * pose.speaker->line
                           : 0.0F;
    const float width = (place.track.width + room) * pose.line;
    return Rect{place.track.FromStart(0, width, place.rtl), place.track.y,
                width, place.track.height};
  }

  [[nodiscard]] std::optional<AdLabelParts> OpeningAdLabel() const {
    const std::optional<AdBarLayout>& bar = layout_->ad_bar;
    if (!input_.ad_pose.opening.has_value() || !bar.has_value()) {
      return std::nullopt;
    }
    const std::optional<AdLabels>& labels = bar->labels;
    return labels.has_value() ? SplitAdLabel(labels->full, labels->brief)
                              : std::nullopt;
  }

  [[nodiscard]] TextBlock AdLabelPart(const std::string& text,
                                      float font_size) const {
    TextBlock block;
    block.shaped = input_.shaper->Shape(text, input_.catalogue->Direction());
    block.font_size = font_size;
    return block;
  }

  [[nodiscard]] static float WidthOf(const TextBlock& block) {
    return block.shaped.advance * block.font_size;
  }

  [[nodiscard]] float AdOpeningRoom() const {
    const std::optional<AdLabelParts> parts = OpeningAdLabel();
    const std::optional<TextBlock>& label = layout_->ad_position;
    return parts.has_value() && label.has_value()
               ? WidthOf(AdLabelPart(parts->word, label->font_size)) -
                     WidthOf(AdLabelPart(parts->slash, label->font_size))
               : 0.0F;
  }

  void PaintAdLabel() {
    const std::optional<TextBlock>& label = layout_->ad_position;
    if (!label.has_value()) {
      return;
    }
    const TextBlock& block = *label;
    const float alpha = input_.chrome_alpha * input_.ad_pose.label_alpha;
    const auto ink = [&](float opacity) {
      return Scaled(style_.text_primary, alpha * opacity);
    };
    const std::optional<AdLabelParts> parts = OpeningAdLabel();
    const std::optional<AdOpeningPose>& opening = input_.ad_pose.opening;
    if (!parts.has_value() || !opening.has_value()) {
      PaintText(block.shaped, block.origin, block.font_size, ink(1));
      return;
    }
    const AdOpeningPose& pose = *opening;
    const Rect line{block.origin.x, 0, WidthOf(block), 0};
    const bool rtl = layout_->ad_track.has_value() && layout_->ad_track->rtl;
    const TextBlock head = AdLabelPart(parts->head, block.font_size);
    const TextBlock word = AdLabelPart(parts->word, block.font_size);
    const TextBlock slash = AdLabelPart(parts->slash, block.font_size);
    const TextBlock tail = AdLabelPart(parts->tail, block.font_size);
    const float room = WidthOf(word) - WidthOf(slash);
    const float middle = WidthOf(head);
    const auto paint = [&](const TextBlock& part, float start, float opacity) {
      if (opacity > 0) {
        PaintText(
            part.shaped,
            Point{line.FromStart(start, WidthOf(part), rtl), block.origin.y},
            part.font_size, ink(opacity));
      }
    };
    paint(head, 0, 1);
    paint(slash, middle, pose.slash);
    paint(word, middle - (room * pose.word_closed), pose.word);
    paint(tail, middle + WidthOf(word) - (room * pose.closed), 1);
  }

  void PaintAdSpeaker() {
    const std::optional<AdBarLayout>& bar = layout_->ad_bar;
    if (!bar.has_value() || !bar->speaker.has_value() ||
        !input_.ad_pose.speaker.has_value()) {
      return;
    }
    const AdSpeaker& speaker = *bar->speaker;
    const AdSoundPose& pose = *input_.ad_pose.speaker;
    const float alpha = input_.chrome_alpha * pose.icon;
    if (alpha <= 0) {
      return;
    }
    const Rgba ink = Scaled(kAdBarText, alpha);
    if (ShowsShadows()) {
      icon_shadow_ = IconShadow{.offset = kControlShadowOffset * ControlScale(),
                                .sigma = kIconShadowSigma * ControlScale(),
                                .alpha = kIconShadowOpacity * alpha};
    }
    const AdSoundShapes* const shapes = input_.ad_sound_shapes;
    std::optional<AdSoundShape> shape;
    if (shapes != nullptr) {
      shape =
          speaker.icon_id == IconId::kVolumeLow ? shapes->low : shapes->loud;
    }
    Occupy(speaker.icon, ink.alpha);
    if (!shape.has_value()) {
      list_.DrawIcon(speaker.icon, speaker.icon_id, ink, icon_shadow_);
    } else {
      list_.DrawShape(speaker.icon, speaker.icon_id, shape->speaker, ink,
                      ShapeCells{.needed = 3, .stands_in = true}, icon_shadow_);
      Pose waves;
      waves.opacity = pose.waves;
      waves.scale = Point{pose.waves_scale, pose.waves_scale};
      PaintSoundPart(speaker, shape->waves, ink, waves);
      Pose cross;
      cross.opacity = pose.cross;
      PaintSoundPart(speaker, shape->cross, ink, cross);
    }
    icon_shadow_.reset();
  }

  void PaintSoundPart(const AdSpeaker& speaker,
                      const std::shared_ptr<const umbra::theme::SvgIcon>& shape,
                      const Rgba& ink, const Pose& pose) {
    if (pose.opacity <= 0) {
      return;
    }
    Moved(pose, speaker.icon, [&] {
      list_.DrawShape(speaker.icon, speaker.icon_id, shape, ink,
                      ShapeCells{.needed = 0, .stands_in = false},
                      icon_shadow_);
    });
  }

  void PaintTrackSegment(const Rect& track, bool rtl, float start, float width,
                         const Rgba& colour, float radius) {
    if (width <= 0 || colour.alpha <= 0) {
      return;
    }
    const Rect segment{track.FromStart(start, width, rtl), track.y, width,
                       track.height};
    if (!chapter_pieces_.empty()) {
      PaintBetweenChapters(segment,
                           [&] { PaintWholeSegment(segment, colour, radius); });
      return;
    }
    PaintWholeSegment(segment, colour, radius);
  }

  template <typename Paint>
  void PaintBetweenChapters(const Rect& segment, Paint paint) {
    for (const LineSpan& piece : chapter_pieces_) {
      const float left = std::max(piece.start, segment.x);
      const float right = std::min(piece.end, segment.Right());
      if (right <= left) {
        continue;
      }
      list_.PushClip(Rect{left, segment.y - segment.height, right - left,
                          segment.height * 3});
      paint();
      list_.PopClip();
    }
  }

  template <typename Paint>
  void PaintClearOfChapters(Paint paint) {
    if (chapter_pieces_.empty()) {
      paint();
      return;
    }
    const std::size_t count = chapter_pieces_.size();
    for (std::size_t index = 0; index < count; ++index) {
      const float left = index == 0 ? 0 : chapter_pieces_[index].start;
      const float right = index + 1 == count ? input_.viewport.width
                                             : chapter_pieces_[index].end;
      list_.PushClip(Rect{left, 0, right - left, input_.viewport.height});
      paint();
      list_.PopClip();
    }
  }

  void PaintWholeSegment(const Rect& segment, const Rgba& colour,
                         float radius) {
    std::vector<Point> cuts;
    std::ranges::copy_if(track_cuts_, std::back_inserter(cuts),
                         [&](const Point& cut) {
                           return cut.x + cut_radius_ > segment.x &&
                                  cut.x - cut_radius_ < segment.Right();
                         });
    if (cuts.empty()) {
      list_.FillRoundedRect(segment, radius, colour);
      return;
    }
    list_.DrawCutBar(CutBarCommand{.rect = segment,
                                   .radius = radius,
                                   .fill = colour,
                                   .cuts = std::move(cuts),
                                   .cut_radius = cut_radius_});
  }

  void PaintBuffered(const umbra::ui::SeekBarSection& seek_bar,
                     const Window& window, const Rect& track, bool rtl,
                     const Rgba& colour, float radius) {
    for (const umbra::ui::TimeRange& range : seek_bar.buffered) {
      const double from = FractionOf(window, range.start_us);
      const double to = FractionOf(window, range.end_us);
      PaintTrackSegment(track, rtl, track.width * static_cast<float>(from),
                        track.width * static_cast<float>(to - from), colour,
                        radius);
    }
  }

  void PaintSeekKnob(const Rect& track, bool rtl, float played_width,
                     float diameter, const Rgba& colour, bool halo = false) {
    const Rect knob{track.FromStart(played_width, 0, rtl) - (diameter / 2),
                    track.Centre().y - (diameter / 2), diameter, diameter};
    Moved(KnobPose(), knob, [&] {
      Occupy(knob, colour.alpha);
      if (halo) {
        list_.FillRoundedRect(knob.Inflated(kTvFocusKnobHalo),
                              (diameter / 2) + kTvFocusKnobHalo,
                              Scaled(kProgressRailColour,
                                     kTvFocusKnobHaloOpacity * colour.alpha));
      }
      if (ShowsShadows()) {
        PaintBoxShadow(knob, kKnobShadowOffset, kKnobShadowSigma,
                       kKnobShadowOpacity * colour.alpha);
      }
      list_.FillRoundedRect(knob, diameter / 2, colour);
    });
  }

  [[nodiscard]] Rect ThemedTrack(const ControlLayout& control) const {
    Rect track = control.track;
    const float height = track_look_.height;
    switch (control.growth) {
      case TrackGrowth::kFromCentre:
        track.y = control.region == "edge" ? track.Bottom() - height
                                           : track.Centre().y - (height / 2);
        break;
      case TrackGrowth::kUpwards:
        track.y = track.Bottom() - height;
        break;
      case TrackGrowth::kFromEdge:
        track.y = track.Bottom() - height;
        track.height = 2 * height;
        return track;
    }
    track.height = height;
    return track;
  }

  [[nodiscard]] Rect WholePixels(const ControlLayout& control,
                                 Rect track) const {
    const bool moving = input_.chrome_motion != nullptr &&
                        input_.chrome_motion->track_height.Active();
    if (moving || control.growth == TrackGrowth::kFromEdge) {
      return track;
    }
    const float density = input_.pixel_density > 0 ? input_.pixel_density : 1;
    const auto whole = [density](float position) {
      return std::floor((position * density) + 0.5F) / density;
    };
    const float bottom = whole(track.Bottom());
    track.y = whole(track.y);
    track.height = bottom - track.y;
    return track;
  }

  [[nodiscard]] float TrackRise(const Rect& box) const {
    const ControlLayout* seek = layout_->Find(ControlId::kSeekBar);
    return seek != nullptr && ThemedProgress() != nullptr &&
                   seek->growth == TrackGrowth::kUpwards &&
                   box.Bottom() <= seek->track.y
               ? track_look_.height - seek->track.height
               : 0;
  }

  void PaintThemedSeek(const ControlLayout& control, const ControlView& view,
                       const umbra::ui::ProgressStyle& theme) {
    const auto& progress = view_model_->progress;
    if (!track_look_.awake &&
        progress.rest == umbra::ui::ProgressRest::kHidden) {
      return;
    }
    const auto& seek_bar = view_model_->seek_bar;
    const Window window = WindowOf(seek_bar);
    const LineDrawing& line = track_look_.line;
    const bool edge = control.region == "edge";
    const Rect placed = ThemedTrack(control);
    const Rect track = WholePixels(control, placed);
    const float alpha = TrackAlpha();
    const float radius = track.height / 2;
    const float played = track.width * static_cast<float>(line.solid);
    const float dot_at = track.width * static_cast<float>(line.dot);
    auto rail = kProgressRailColour;
    rail.alpha = track_look_.rail_opacity * alpha;
    const float dot = CutTrackForAds(control, placed, window);
    CutTrackForChapters(control, track, window);
    Moved(TrackPose(), track, [&] {
      Occupy(track, alpha);
      PaintTrackSegment(track, control.rtl, 0, track.width, rail, radius);
      if (theme.show_buffered &&
          (track_look_.awake ||
           progress.rest == umbra::ui::ProgressRest::kBuffered)) {
        auto buffered = rail;
        buffered.alpha = kSeekBufferOpacity * alpha;
        PaintBuffered(seek_bar, window, track, control.rtl, buffered, radius);
      }
      if (line.soft.has_value()) {
        PaintTrackSegment(
            track, control.rtl, 0,
            track.width * static_cast<float>(std::max(line.dot, *line.soft)),
            Scaled(style_.played, kLineSoftOpacity * alpha), radius);
      }
      if (ShowsShadows() && control.growth != TrackGrowth::kFromEdge &&
          played > 0 && track_cuts_.empty()) {
        PaintClearOfChapters([&] {
          PaintBoxShadow(Rect{track.FromStart(0, played, control.rtl), track.y,
                              played, track.height},
                         kControlShadowOffset, kPlayedShadowSigma,
                         kPlayedShadowOpacity * alpha);
        });
      }
      PaintTrackSegment(track, control.rtl, 0, played,
                        Scaled(style_.played, alpha), radius);
      if (progress.ad_marks == umbra::ui::AdMarks::kDot) {
        PaintAdDots(dot, edge, alpha * AdDotPresence(theme));
      } else if (track_look_.near || theme.rest_opacity > 0) {
        PaintAdMarkers(seek_bar, window, track, control.rtl, alpha);
      }
    });
    chapter_pieces_.clear();
    if (track_look_.knob_scale > 0 && view.enabled) {
      const Rgba colour = Scaled(style_.played, alpha);
      const float scale =
          track_look_.knob_scale *
          (view_model_->modes.layout == umbra::ui::Layout::kTv ? kTvTrackScale
                                                               : 1.0F);
      if (edge) {
        Rect visible = placed;
        visible.height = track_look_.height;
        PaintEdgeSeekKnob(visible, control.rtl, dot_at, scale, colour);
      } else {
        PaintSeekKnob(placed, control.rtl, dot_at, kSeekKnobDiameter * scale,
                      colour, track_look_.tv_focus);
      }
    }
    if (Focused(control.id) && !track_look_.tv_focus &&
        view_model_->modes.layout != umbra::ui::Layout::kTv) {
      PaintRing(track.Inflated(style_.small), style_.radius_pill);
    }
  }

  void CutTrackForChapters(const ControlLayout& control, const Rect& track,
                           const Window& window) {
    chapter_pieces_.clear();
    const auto& seek_bar = view_model_->seek_bar;
    if (!ChaptersDrawn(*view_model_, input_.viewport.width) ||
        seek_bar.chapters.empty()) {
      return;
    }
    const auto& progress = view_model_->progress;
    const float scale = view_model_->modes.layout == umbra::ui::Layout::kTv
                            ? kTvTrackScale
                            : 1.0F;
    const float rest = progress.style
                           ? static_cast<float>(progress.style->rest_height_px)
                           : track.height / scale;
    const float awake =
        progress.style ? static_cast<float>(progress.style->awake_height_px)
                       : rest;
    const Micros position =
        seek_bar.scrub.has_value() ? seek_bar.scrub->position_us : Position();
    const bool dots = progress.ad_marks == umbra::ui::AdMarks::kDot;
    const float dot = scale * std::max(kAdDotAwake, awake + kAdDotGrowth);
    const float dot_reach =
        (dot * (control.region == "edge" ? kEdgeAdDotHeight : 0.5F)) +
        kAdDotGap;
    std::vector<LineSpan> clear;
    for (const umbra::ui::AdTimelineMarker& marker : seek_bar.ad_markers) {
      if (marker.style != umbra::ui::AdMarkerStyle::kHighlight ||
          marker.played || (dots && marker.start_us <= position) ||
          marker.start_us > window.end ||
          marker.start_us + marker.duration_us < window.start) {
        continue;
      }
      const float from =
          track.width * static_cast<float>(FractionOf(window, marker.start_us));
      if (dots) {
        const float at = track.FromStart(from, 0, control.rtl);
        clear.push_back(
            LineSpan{.start = at - dot_reach, .end = at + dot_reach});
        continue;
      }
      const float to = std::max(
          from + track.height,
          track.width * static_cast<float>(FractionOf(
                            window, marker.start_us + marker.duration_us)));
      const float a = track.FromStart(from, 0, control.rtl);
      const float b = track.FromStart(to, 0, control.rtl);
      clear.push_back(LineSpan{.start = std::min(a, b), .end = std::max(a, b)});
    }
    const std::vector<LineSpan> gaps =
        ChapterGaps(ChapterLine{.x = track.x,
                                .width = track.width,
                                .rtl = control.rtl,
                                .window_start = window.start,
                                .window_end = window.end,
                                .gap = ChapterGapWidth(rest, scale)},
                    seek_bar.chapters, clear);
    if (!gaps.empty()) {
      chapter_pieces_ = LinePieces(track.x, track.width, gaps);
    }
  }

  [[nodiscard]] float CutTrackForAds(const ControlLayout& control,
                                     const Rect& track, const Window& window) {
    track_cuts_.clear();
    const auto& progress = view_model_->progress;
    if (progress.ad_marks != umbra::ui::AdMarks::kDot || !progress.style) {
      return 0;
    }
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    const float scale = tv ? kTvTrackScale : 1.0F;
    const auto rest = static_cast<float>(progress.style->rest_height_px);
    const auto awake = static_cast<float>(progress.style->awake_height_px);
    const float height = track_look_.height / scale;
    const float at_rest = std::max(kAdDotRest, rest);
    const float when_awake = std::max(kAdDotAwake, awake + kAdDotGrowth);
    float wake = track_look_.awake ? 1.0F : 0.0F;
    if (awake > rest) {
      wake = std::clamp((height - rest) / (awake - rest), 0.0F, 1.0F);
    }
    const float dot = scale * (std::lerp(at_rest, when_awake, wake) +
                               std::max(height - std::max(awake, rest), 0.0F));
    const bool edge = control.region == "edge";
    cut_radius_ = (dot * (edge ? kEdgeAdDotHeight : 0.5F)) + kAdDotGap;
    const auto& seek_bar = view_model_->seek_bar;
    const Micros position =
        seek_bar.scrub.has_value() ? seek_bar.scrub->position_us : Position();
    for (const umbra::ui::AdTimelineMarker& marker : seek_bar.ad_markers) {
      if (marker.style == umbra::ui::AdMarkerStyle::kHighlight &&
          !marker.played && marker.start_us > position &&
          marker.start_us <= window.end) {
        const auto at = static_cast<float>(FractionOf(window, marker.start_us));
        track_cuts_.emplace_back(
            track.FromStart(track.width * at, 0, control.rtl),
            control.growth == TrackGrowth::kFromEdge || !edge ? track.Centre().y
                                                              : track.Bottom());
      }
    }
    std::ranges::sort(track_cuts_, {}, &Point::x);
    return dot;
  }

  [[nodiscard]] float AdDotPresence(const umbra::ui::ProgressStyle& theme) {
    const bool shown = track_look_.near || theme.rest_opacity > 0 ||
                       view_model_->modes.layout == umbra::ui::Layout::kTv;
    return Animate(&ThemedChromeMotion::ad_dots, shown ? 1.0F : 0.0F,
                   kAdDotDurationUs);
  }

  void PaintAdDots(float dot, bool edge, float alpha) {
    if (alpha <= 0) {
      return;
    }
    const Rgba colour = Scaled(kAdDotColour, alpha);
    for (const Point& cut : track_cuts_) {
      if (edge) {
        const float width = dot * kEdgeAdDotWidth;
        const float height = dot * kEdgeAdDotHeight;
        FillSeekCap(Rect{cut.x - (width / 2), cut.y - height, width, height},
                    colour);
      } else {
        list_.FillRoundedRect(
            Rect{cut.x - (dot / 2), cut.y - (dot / 2), dot, dot}, dot / 2,
            colour);
      }
    }
  }

  void PaintEdgeSeekKnob(const Rect& track, bool rtl, float played, float scale,
                         const Rgba& colour) {
    const float width = kEdgeSeekKnobWidth * scale;
    const float height = kEdgeSeekKnobHeight * scale;
    const Rect cap{track.FromStart(played, 0, rtl) - (width / 2),
                   track.Bottom() - height, width, height};
    Moved(KnobPose(), cap, [&] {
      Occupy(cap, colour.alpha);
      if (track_look_.tv_focus) {
        const Rect halo = cap.Inflated(kTvFocusKnobHalo);
        FillSeekCap(halo, Scaled(kProgressRailColour,
                                 kTvFocusKnobHaloOpacity * colour.alpha));
      }
      FillSeekCap(cap, colour);
    });
  }

  void FillSeekCap(const Rect& cap, const Rgba& colour) {
    list_.PushClip(cap);
    list_.FillRoundedRect(Rect{cap.x, cap.y, cap.width, cap.height * 2},
                          cap.width / 2, colour);
    list_.PopClip();
  }

  [[nodiscard]] Pose TrackPose() const {
    return input_.animator == nullptr ? Pose{}
                                      : input_.animator->Track(input_.now_us);
  }

  [[nodiscard]] Pose KnobPose() const {
    return input_.animator == nullptr ? Pose{}
                                      : input_.animator->Knob(input_.now_us);
  }

  void PaintAdMarkers(const umbra::ui::SeekBarSection& seek_bar,
                      const Window& window, const Rect& track, bool rtl,
                      float alpha) {
    for (const umbra::ui::AdTimelineMarker& marker : seek_bar.ad_markers) {
      if (marker.style != umbra::ui::AdMarkerStyle::kHighlight ||
          marker.start_us > window.end ||
          marker.start_us + marker.duration_us < window.start) {
        continue;
      }
      const double from = FractionOf(window, marker.start_us);
      const double to =
          FractionOf(window, marker.start_us + marker.duration_us);
      const float width =
          std::max(track.width * static_cast<float>(to - from), track.height);
      const Rgba& colour =
          marker.played ? style_.buffered : style_.text_primary;
      const float clipped =
          std::min(width, track.width * static_cast<float>(1 - from));
      PaintTrackSegment(track, rtl, track.width * static_cast<float>(from),
                        clipped, Scaled(colour, alpha), track.height / 2);
    }
  }

  void PaintVolumeShadow(const Rect& rect, float radius,
                         const VolumeShadow& shadow) {
    list_.DrawSoftShadow(
        SoftShadowCommand{.rect = rect,
                          .radius = radius,
                          .offset = shadow.offset,
                          .sigma = shadow.sigma,
                          .alpha = shadow.alpha * input_.chrome_alpha});
  }

  void PaintVolumeGround(const ControlLayout& control, const Rect& track) {
    const float alpha = input_.chrome_alpha;
    const float radius = (control.vertical ? track.width : track.height) / 2;
    Occupy(track, alpha);
    if (control.vertical && layout_->volume_body.has_value()) {
      list_.FillRoundedRect(track, radius, Scaled(kVolumeTrackColour, alpha));
      return;
    }
    if (control.vertical) {
      PaintVolumeShadow(track, radius, kVolumeLineShadow);
      PaintVolumeShadow(track, radius, kVolumeLineGlow);
      list_.FillRoundedRect(track, radius, Scaled(kVolumeTrackColour, alpha));
      return;
    }
    list_.FillRoundedRect(track, radius, Scaled(kVolumeTrackColour, alpha));
  }

  void PaintVolume(const ControlLayout& control) {
    const float alpha = input_.chrome_alpha;
    const bool popup = control.drawn.has_value();
    const Rect shown = control.drawn.value_or(control.track);
    const Rect& track = control.vertical ? control.track : shown;
    const float radius = (control.vertical ? shown.width : shown.height) / 2;
    if (shown.Empty()) {
      return;
    }
    if (control.vertical && layout_->volume_body.has_value()) {
      const Rect& body = *layout_->volume_body;
      const Rgba surface =
          input_.glass_surfaces ? kVolumeGlass : kVolumeSurface;
      Occupy(body, surface.alpha * alpha);
      list_.FillAndStrokeRoundedRect(body, body.width / 2,
                                     Scaled(surface, alpha), 1,
                                     Scaled(kVolumeGlassEdge, alpha));
    }
    if (Focused(control.id) && FillFocus()) {
      list_.FillRoundedRect(
          shown.Inflated(kKeyboardFocusVolumeHalo),
          radius + kKeyboardFocusVolumeHalo,
          ControlInk(kKeyboardFocusVolumeHaloOpacity * alpha));
    }
    if (popup) {
      PaintVolumeGround(control, shown);
    } else {
      Occupy(shown, alpha);
      list_.FillRoundedRect(shown, radius, Scaled(style_.track, alpha));
    }
    const float length = control.vertical ? track.height : track.width;
    const float filled = length * static_cast<float>(volume_line_.solid);
    const float dot_at = length * static_cast<float>(volume_line_.dot);
    const float end_x = control.vertical
                            ? track.Centre().x
                            : track.FromStart(dot_at, 0, control.rtl);
    const float end_y =
        control.vertical ? track.Bottom() - dot_at : track.Centre().y;
    const auto paint_fill = [&](float extent, const Rgba& colour) {
      if (extent <= 0) {
        return;
      }
      const Rect fill =
          control.vertical
              ? Rect{track.x, track.Bottom() - extent, track.width, extent}
                    .Intersected(shown)
              : Rect{track.FromStart(0, extent, control.rtl), track.y, extent,
                     track.height};
      if (!fill.Empty()) {
        list_.FillRoundedRect(fill, radius, colour);
      }
    };
    if (volume_line_.soft.has_value()) {
      paint_fill(length * static_cast<float>(
                              std::max(volume_line_.dot, *volume_line_.soft)),
                 Scaled(style_.played, kLineSoftOpacity * alpha));
    }
    paint_fill(filled, Scaled(style_.played, alpha));
    const float diameter = control.knob_diameter;
    if (diameter > 0 && (!control.vertical || end_y >= shown.y)) {
      const Rect knob{end_x - (diameter / 2), end_y - (diameter / 2), diameter,
                      diameter};
      Occupy(knob, style_.played.alpha * alpha);
      PaintVolumeShadow(knob, diameter / 2, kVolumeDotShadow);
      list_.FillRoundedRect(knob, diameter / 2, Scaled(style_.played, alpha));
    }
    if (Focused(control.id) && !FillFocus()) {
      PaintRing(shown.Inflated(style_.small), style_.radius_pill);
    }
  }

  void PaintClock(std::size_t item) {
    if (layout_->time_box.has_value()) {
      AsItem(layout_->time_region, item, *layout_->time_box, [&] {
        PaintTime(*layout_->time_box, TimeSide::kPrimary,
                  layout_->time_baseline);
      });
      ++item;
    }
    if (layout_->secondary_time_box.has_value()) {
      AsItem(layout_->secondary_time_region, item, *layout_->secondary_time_box,
             [&] {
               PaintTime(*layout_->secondary_time_box, TimeSide::kSecondary,
                         layout_->secondary_time_baseline);
             });
    }
  }

  void PaintTime(const Rect& box, TimeSide side, float baseline) {
    const umbra::ui::SeekBarSection& seek_bar = view_model_->seek_bar;
    const Micros shown =
        seek_bar.scrub.has_value() ? seek_bar.scrub->position_us : Position();
    const std::string text =
        TimeText(seek_bar, view_model_->progress.time_mode, side,
                 layout_->combined_time, shown, *input_.catalogue, false,
                 layout_->elapsed_time_only, layout_->time_separator);
    if (text.empty()) {
      return;
    }
    if (side == TimeSide::kPrimary && layout_->live_clock_separator) {
      const TextBlock& separator = *layout_->live_clock_separator;
      PaintText(separator.shaped, separator.origin, separator.font_size,
                Scaled(style_.text_primary,
                       input_.chrome_alpha * kLiveClockSeparatorOpacity));
    }
    const float clock_alpha =
        input_.chrome_alpha *
        (seek_bar.live && seek_bar.at_live_edge ? kLiveEdgeClockOpacity : 1.0F);
    const float size = layout_->time_font_size;
    const float margin = layout_->time_separator_margin;
    const std::string_view mark = layout_->time_separator;
    const std::size_t split = margin > 0 ? text.find(mark) : std::string::npos;
    struct Part {
      ShapedText shaped;
      float opacity = 1;
      float margin = 0;
    };
    std::vector<Part> parts;
    if (split == std::string::npos) {
      parts.push_back(Part{.shaped = input_.shaper->ShapeClock(text)});
    } else {
      parts.push_back(
          Part{.shaped = input_.shaper->ShapeClock(text.substr(0, split))});
      parts.push_back(Part{.shaped = input_.shaper->ShapeClock(mark),
                           .opacity = kTimeSeparatorOpacity,
                           .margin = margin});
      parts.push_back(Part{.shaped = input_.shaper->ShapeClock(
                               text.substr(split + mark.size()))});
    }
    float width = 0;
    for (const Part& part : parts) {
      width += (part.shaped.advance * size) + (2 * part.margin);
    }
    const float inset = side == TimeSide::kSecondary && margin > 0
                            ? std::max(box.width - width, 0.0F)
                            : 0;
    const float start =
        box.FromStart(inset, width, view_model_->modes.control_bar_rtl);
    const float y = baseline - TrackRise(box);
    const auto paint = [&](const auto& draw) {
      float x = start;
      for (const Part& part : parts) {
        draw(part, Point{x + part.margin, y});
        x += (part.shaped.advance * size) + (2 * part.margin);
      }
    };
    if (ShowsShadows()) {
      paint([&](const Part& part, Point origin) {
        PaintTextShadow(part.shaped, origin, size,
                        kTimeShadowOpacity * part.opacity * clock_alpha);
      });
    }
    paint([&](const Part& part, Point origin) {
      PaintText(part.shaped, origin, size,
                Scaled(style_.text_primary, part.opacity * clock_alpha));
    });
  }

  static constexpr auto kRegions =
      std::to_array<std::string_view>({"top", "centre", "bottom", "edge"});

  [[nodiscard]] static std::size_t RegionIndex(std::string_view region) {
    return static_cast<std::size_t>(std::ranges::distance(
        kRegions.begin(), std::ranges::find(kRegions, region)));
  }

  [[nodiscard]] Rect RegionBox(std::string_view region) const {
    for (const SurfaceArea& surface : layout_->surfaces) {
      if (surface.region == region) {
        return surface.area;
      }
    }
    std::optional<Rect> box;
    const auto add = [&box](const Rect& rect) {
      if (!box.has_value()) {
        box = rect;
        return;
      }
      const float left = std::min(box->x, rect.x);
      const float top = std::min(box->y, rect.y);
      box = Rect{left, top, std::max(box->Right(), rect.Right()) - left,
                 std::max(box->Bottom(), rect.Bottom()) - top};
    };
    for (const ControlLayout& control : layout_->controls) {
      if (control.region == region) {
        add(control.hit);
      }
    }
    if (layout_->time_box.has_value() && layout_->time_region == region) {
      add(*layout_->time_box);
    }
    if (layout_->secondary_time_box.has_value() &&
        layout_->secondary_time_region == region) {
      add(*layout_->secondary_time_box);
    }
    return box.value_or(Rect{});
  }

  template <typename Paint>
  void InRegion(std::string_view region, Paint paint) {
    const std::size_t index = RegionIndex(region);
    Rect* const outer = group_;
    if (index < region_bounds_.size()) {
      group_ = &region_bounds_.at(index);
    }
    if (input_.animator == nullptr) {
      paint();
    } else {
      const float reference_height =
          bottom_region_height_ > 0 || !BottomRegion(region)
              ? bottom_region_height_
              : RegionBox(region).height;
      const Pose pose = input_.animator->Region(region, index, input_.now_us,
                                                reference_height);
      if (pose.Still()) {
        paint();
      } else {
        Moved(pose, RegionBox(region), paint);
      }
    }
    group_ = outer;
  }

  template <typename Paint>
  void AsItem(std::string_view region, std::size_t index, const Rect& box,
              Paint paint) {
    InRegion(region, [&] {
      const Pose pose = input_.animator == nullptr
                            ? Pose{}
                            : input_.animator->Items(index, input_.now_us);
      Moved(pose, box, [&] {
        if (!layout_->captions.has_value() || !BottomRegion(region)) {
          Occupy(box, input_.chrome_alpha);
        }
        paint();
      });
    });
  }

  [[nodiscard]] static bool BottomRegion(std::string_view region) {
    return region == "bottom" || region == "edge";
  }

  [[nodiscard]] bool BottomShadeEligible() const {
    return !input_.high_contrast && !view_model_->modes.ad_active &&
           !layout_->error.has_value() &&
           view_model_->modes.presentation !=
               umbra::ui::PresentationMode::kPictureInPicture &&
           (view_model_->layout.glass == umbra::ui::ControlGlass::kAwake ||
            std::ranges::none_of(
                layout_->surfaces, [&](const SurfaceArea& area) {
                  const auto surface = style_.surfaces.find(area.surface);
                  return BottomRegion(area.region) &&
                         surface != style_.surfaces.end() &&
                         surface->second.kind ==
                             umbra::theme::SurfaceKind::kGlass;
                }));
  }

  void PaintCentreDisc(const Rect& box, bool glass, float alpha) {
    const float radius = box.width / 2;
    if (glass && input_.glass_surfaces) {
      list_.DrawGlass(GlassCommand{.rect = box,
                                   .filter = {},
                                   .blur_radius = kCentrePlayBlur,
                                   .tint = kCentrePlayDisc,
                                   .fallback = kCentrePlayDisc,
                                   .opacity = alpha,
                                   .radius = radius});
    } else {
      list_.FillRoundedRect(box, radius, Scaled(kCentrePlayDisc, alpha));
    }
    if (glass) {
      list_.StrokeRoundedRect(box, radius, 1, Scaled(kCentrePlayBorder, alpha));
    }
  }

  void PaintCentrePlay() {
    const MenuPose& motion = input_.menu_pose;
    const CentrePlayLayout* button = layout_->centre_play.has_value()
                                         ? &*layout_->centre_play
                                         : motion.centre;
    if (button == nullptr) {
      if (input_.chrome_motion != nullptr) {
        input_.chrome_motion->centre_play = {};
      }
      return;
    }
    const float presence =
        Animate(&ThemedChromeMotion::centre_play, button->shown ? 1.0F : 0.0F,
                button->loading ? kRingFadeUs : kCentrePlayDurationUs);
    const float icon_presence =
        Animate(&ThemedChromeMotion::centre_icon, button->loading ? 0.0F : 1.0F,
                kRingFadeUs);
    const float chrome = button->loading ? 1.0F : input_.chrome_alpha;
    const float alpha = chrome * presence * motion.centre_opacity;
    if (alpha <= 0) {
      return;
    }
    const float scale = button->loading
                            ? motion.centre_scale
                            : (kCentrePlayHiddenScale +
                               ((1 - kCentrePlayHiddenScale) * presence)) *
                                  motion.centre_scale;
    Pose pose;
    pose.scale = {scale, scale};
    Moved(pose, button->box, [&] {
      const float ui_scale = ControlScale();
      const bool glass = button->kind == umbra::ui::CentrePlay::kGlass;
      std::optional<IconShadow> shadow;
      if (button->kind == umbra::ui::CentrePlay::kBare) {
        shadow = IconShadow{.offset = kCentrePlayShadowOffset * ui_scale,
                            .sigma = kCentrePlayShadowSigma * ui_scale,
                            .alpha = kCentrePlayShadowOpacity * alpha};
      } else {
        PaintCentreDisc(button->box, glass, alpha);
      }
      const float ink = alpha * icon_presence;
      if (shadow.has_value()) {
        shadow->alpha *= icon_presence;
      }
      if (ink > 0) {
        Occupy(button->icon, ink);
        list_.DrawIcon(button->icon, button->icon_id, ControlInk(ink), shadow);
      }
    });
  }

  void PaintBottomShade(bool ended) {
    const auto& shade = view_model_->progress.bottom_shade;
    if (!shade.has_value() || !BottomShadeEligible()) {
      if (input_.chrome_motion != nullptr) {
        input_.chrome_motion->shade_strength = {};
      }
      return;
    }
    bottom_shade_eligible_ = true;
    const bool visible =
        !ended && view_model_->modes.chrome_visible && !layout_->band.Empty();
    const bool near = NearControls() || track_look_.preview.has_value() ||
                      view_model_->seek_bar.scrub.has_value();
    const auto target =
        static_cast<float>(near ? shade->near_strength : shade->rest_strength);
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    const auto show_duration = tv ? kTvShadeDurationUs : kShadeDurationUs;
    const auto hide_duration =
        tv ? kTvShadeHideDurationUs : kShadeHideDurationUs;
    const float strength =
        input_.slide_chrome_opacity *
        Animate(&ThemedChromeMotion::shade_strength, visible ? target : 0.0F,
                view_model_->modes.chrome_waiting_for_tv_input ? 0
                : visible                                      ? show_duration
                                                               : hide_duration);
    if (strength > 0) {
      const auto size = input_.viewport;
      const bool smallest = size.width < kSmallestChromeWidth &&
                            size.width >= size.height &&
                            shade->smallest_height > 0;
      const float height =
          size.height *
          static_cast<float>(smallest ? shade->smallest_height : shade->height);
      list_.DrawShade(ShadeCommand{
          .rect = Rect{0, size.height - height, size.width, height},
          .middle_alpha = kShadeMiddleOpacity * strength,
          .bottom_alpha = kShadeBottomOpacity * strength});
    }
  }

  void PaintSurface(const SurfaceArea& surface) {
    const auto found = style_.surfaces.find(surface.surface);
    if (bottom_shade_eligible_ && BottomRegion(surface.region) &&
        (found == style_.surfaces.end() ||
         found->second.kind == umbra::theme::SurfaceKind::kScrim)) {
      if (!layout_->captions.has_value()) {
        Occupy(surface.area, input_.chrome_alpha);
      }
      return;
    }
    if (found == style_.surfaces.end()) {
      FillSurface(surface.area, style_.scrim);
      return;
    }
    const SurfaceStyle& themed = found->second;
    switch (themed.kind) {
      case umbra::theme::SurfaceKind::kNone:
        break;
      case umbra::theme::SurfaceKind::kSolid:
      case umbra::theme::SurfaceKind::kScrim:
        FillSurface(surface.area, themed.colour);
        break;
      case umbra::theme::SurfaceKind::kGlass:
        PaintGlass(surface, themed);
        break;
    }
  }

  void PaintGlass(const SurfaceArea& surface, const SurfaceStyle& themed) {
    const bool panel = surface.radius > 0;
    float presence = 1;
    float fullness = 1;
    if (panel && !input_.high_contrast) {
      const bool always =
          view_model_->layout.glass == umbra::ui::ControlGlass::kInset;
      const bool shown = always || track_look_.near;
      presence = Animate(&ThemedChromeMotion::glass_presence,
                         shown ? 1.0F : 0.0F, kGlassDurationUs);
      fullness =
          Animate(&ThemedChromeMotion::glass_fullness,
                  always || track_look_.awake ? 1.0F : 0.0F, kGlassDurationUs);
    }
    const float alpha = input_.chrome_alpha * presence;
    if (alpha <= 0) {
      return;
    }
    const auto towards = [fullness](float near, float full) {
      return near + ((full - near) * fullness);
    };
    if (panel) {
      list_.DrawSoftShadow(
          SoftShadowCommand{.rect = surface.area,
                            .radius = surface.radius,
                            .offset = kGlassShadowOffset * ControlScale(),
                            .sigma = kGlassShadowSigma * ControlScale(),
                            .alpha = kGlassShadowOpacity * fullness * alpha});
    }
    if (!input_.glass_surfaces) {
      FillSurface(surface.area, Scaled(themed.fallback, presence),
                  surface.radius);
    } else {
      Occupy(surface.area, alpha);
      GlassCommand glass{
          .rect = surface.area,
          .filter = themed.filter,
          .blur_radius = themed.blur_radius,
          .tint = Scaled(themed.tint, towards(kGlassNearTint, 1)),
          .fallback = themed.fallback,
          .opacity = alpha,
          .radius = surface.radius};
      if (fullness < 1) {
        glass.blur_radius =
            towards(kGlassNearBlur, themed.blur_radius.value_or(0));
      }
      list_.DrawGlass(glass);
    }
    if (panel) {
      list_.StrokeRoundedRect(
          surface.area, surface.radius, 1,
          ControlInk(alpha *
                     towards(kGlassNearBorderOpacity, kGlassBorderOpacity)));
    }
  }

  void FillSurface(const Rect& area, const Rgba& colour, float radius = 0) {
    Occupy(area, colour.alpha * input_.chrome_alpha);
    list_.FillRoundedRect(area, radius, Scaled(colour, input_.chrome_alpha));
  }

  void PaintVolumePopup() {
    const bool open = layout_->volume_hover.has_value();
    const float alpha = input_.volume_alpha.value_or(open ? 1.0F : 0.0F);
    if (alpha <= 0) {
      return;
    }
    const ControlLayout* volume = layout_->Find(ControlId::kVolume);
    if (!open && layout_->closed_volume.has_value()) {
      volume = &*layout_->closed_volume;
    }
    const ControlView* view = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kVolume);
    if (volume == nullptr || view == nullptr) {
      return;
    }
    Pose pose;
    pose.opacity = alpha;
    Moved(pose, volume->hit, [&] { PaintVolume(*volume); });
  }

  void PaintAdBar(const AdBarLayout& bar) {
    FillSurface(bar.backdrop, kAdBarBackdrop);
    if (bar.panel.has_value()) {
      list_.FillAndStrokeRoundedRect(
          *bar.panel, bar.panel_radius,
          Scaled(kAdBarPanel, input_.chrome_alpha), 1,
          ControlInk(kAdBarPanelLineOpacity * input_.chrome_alpha));
    }
    if (bar.badge.has_value()) {
      const AdBarPose& pose = input_.ad_pose;
      const float width =
          bar.badge->width - (pose.opening.has_value()
                                  ? AdOpeningRoom() * pose.opening->closed
                                  : 0.0F);
      const bool rtl = layout_->ad_track.has_value() && layout_->ad_track->rtl;
      list_.FillRoundedRect(
          Rect{bar.badge->FromStart(0, width, rtl), bar.badge->y, width,
               bar.badge->height},
          bar.badge_radius,
          ControlInk(kAdBadgeOpacity * input_.chrome_alpha * pose.label_alpha));
    }
  }

  void PaintPill(const ControlLayout& control, const PillFace& pill) {
    const float alpha = input_.chrome_alpha;
    const bool focused = Focused(control.id);
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    const bool solid = (tv || (focused && FillFocus())) ? focused : pill.solid;
    const float shade = tv && pill.solid ? kTvAdPillOpacity : kAdPillOpacity;
    const Rect& box = pill.box;
    const float radius = box.height / 2;
    const Rgba& ink = solid ? kAdBarSolidText : kAdBarText;
    list_.FillRoundedRect(
        box, radius,
        solid ? Scaled(kAdBarSolid, alpha) : ControlInk(shade * alpha));
    if (control.label.has_value()) {
      PaintText(control.label->shaped, control.label->origin,
                control.label->font_size, Scaled(ink, alpha));
    }
    if (!control.icon.Empty()) {
      PaintIcon(control.icon, control.icon_id, Scaled(ink, alpha), alpha,
                ControlMotion(control));
    }
    if (focused && (tv || !FillFocus())) {
      PaintRing(box, radius);
    }
  }

  void PaintSurfaces(bool ended) {
    if (layout_->ad_bar.has_value()) {
      PaintAdBar(*layout_->ad_bar);
    }
    for (const SurfaceArea& surface : layout_->surfaces) {
      if (layout_->compact_ending && surface.region == "bottom" &&
          view_model_->layout.glass != umbra::ui::ControlGlass::kFull) {
        continue;
      }
      if (ended && !style_.surfaces.contains(surface.surface)) {
        continue;
      }
      InRegion(surface.region, [&] { PaintSurface(surface); });
    }
  }

  void PaintChrome(bool ended) {
    PaintSurfaces(ended);
    const float track_alpha =
        Animate(&ThemedChromeMotion::ending_track,
                layout_->compact_ending ? 0.0F : 1.0F, kCompactSeekFadeUs);
    if (layout_->fading_seek && track_alpha > 0) {
      if (const auto* view = umbra::ui::FindControl(
              view_model_->controls.controls, ControlId::kSeekBar)) {
        list_.PushMotion(Affine{}, track_alpha);
        PaintSeek(*layout_->fading_seek, *view);
        list_.PopMotion();
      }
    }
    PushHoldFade();
    if (layout_->minimal_track) {
      PaintRestingTrack();
    }
    std::size_t item = 0;
    for (const ControlLayout& control : layout_->controls) {
      if (control.id == ControlId::kVolume && control.drawn.has_value()) {
        continue;
      }
      const ControlView* view =
          umbra::ui::FindControl(view_model_->controls.controls, control.id);
      if (view == nullptr || LeftOutOfChrome(control.id) ||
          control.id == ControlId::kUpNextPlay ||
          control.id == ControlId::kUpNextCancel) {
        continue;
      }
      if (control.id == ControlId::kReplayCentre) {
        const Pose pose = input_.animator == nullptr
                              ? Pose{}
                              : input_.animator->Replay(input_.now_us);
        Moved(pose, control.hit, [&] { PaintButton(control, *view); });
        continue;
      }
      AsItem(control.region, item, control.hit, [&] {
        if (control.id == ControlId::kSeekBar) {
          Pose fade;
          fade.opacity = track_alpha;
          Moved(fade, control.track, [&] { PaintSeek(control, *view); });
        } else if (control.id == ControlId::kLive) {
          PaintLiveBadge(control, *view);
        } else if (control.pill.has_value()) {
          PaintPill(control, *control.pill);
        } else if (control.slider) {
          PaintVolume(control);
        } else {
          PaintButton(control, *view);
        }
      });
      ++item;
    }
    PaintClock(item);
    PaintSeekPreview();
    PaintAdTrack();
    PaintAdSpeaker();
    PaintVolumePopup();
    for (const Rect& region : region_bounds_) {
      AddOccupied(region);
    }
    for (const auto& [around, radius] : rings_) {
      PaintRing(around, radius);
    }
    rings_.clear();
    PaintAdLabel();
    if (layout_->ad_countdown.has_value()) {
      const TextBlock& block = *layout_->ad_countdown;
      PaintText(block.shaped, block.origin, block.font_size,
                Scaled(style_.text_primary, input_.chrome_alpha));
    }
    PopHoldFade();
  }

  [[nodiscard]] bool SeekPreviewHidesCaptions() const {
    if (view_model_->modes.compact_touch_seek_captions &&
        IsNarrowLandscape(input_.viewport) && view_model_->modes.touch_input &&
        (view_model_->seek_bar.scrub.has_value() || input_.touch_seek_down)) {
      return true;
    }
    return PreviewHidesCaptions(input_.touch_input &&
                                    view_model_->modes.chrome_visible &&
                                    view_model_->seek_bar.scrub.has_value(),
                                input_.viewport.width);
  }

  [[nodiscard]] std::optional<double> SeekPreviewFraction() const {
    const auto& seek_bar = view_model_->seek_bar;
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    if (!view_model_->modes.chrome_visible || view_model_->modes.ad_active) {
      return std::nullopt;
    }
    if (seek_bar.scrub.has_value()) {
      return seek_bar.scrub->fraction;
    }
    const ControlLayout* seek = layout_->Find(ControlId::kSeekBar);
    const auto* themed = ThemedProgress();
    const auto pointer = input_.interaction.pointer;
    if (tv || input_.touch_input || seek == nullptr || themed == nullptr ||
        !pointer.has_value() || OverVolume(*pointer) ||
        !OverThemedTrack(*seek, *pointer,
                         static_cast<float>(themed->rest_height_px), false)) {
      return std::nullopt;
    }
    return SliderFraction(*seek, pointer->x);
  }

  [[nodiscard]] bool OverVolume(Point pointer) const {
    if (layout_->volume_hover.has_value() &&
        layout_->volume_hover->Contains(pointer)) {
      return true;
    }
    const ControlLayout* volume = layout_->Find(ControlId::kVolume);
    return volume != nullptr && volume->hit.Contains(pointer);
  }

  void PaintSeekPreview() {
    const ControlLayout* seek = layout_->Find(ControlId::kSeekBar);
    if (seek == nullptr || ThemedProgress() == nullptr) {
      return;
    }
    const std::optional<double> pointed = SeekPreviewFraction();
    if (pointed.has_value() && input_.chrome_motion != nullptr) {
      input_.chrome_motion->seek_preview_fraction = *pointed;
    }
    const float presence =
        Animate(&ThemedChromeMotion::seek_preview,
                pointed.has_value() ? 1.0F : 0.0F, kSeekPreviewFadeUs);
    const double fraction =
        pointed.value_or(input_.chrome_motion == nullptr
                             ? 0.0
                             : input_.chrome_motion->seek_preview_fraction);
    const float alpha = presence * input_.chrome_alpha;
    if (alpha <= 0) {
      return;
    }
    const auto& seek_bar = view_model_->seek_bar;
    const Window window = WindowOf(seek_bar);
    const Rect line = ThemedTrack(*seek);
    const float scale = ControlScale();
    const float size = kSeekPreviewTextSize * scale;
    const Micros position =
        window.start +
        static_cast<Micros>(std::llround(
            static_cast<double>(window.end - window.start) * fraction));
    std::string time;
    if (seek_bar.live) {
      time = input_.catalogue->Resolve(
          "time.behind_live",
          {umbra::ui::TextArg{
              .name = "clock",
              .value = FormatClock(
                  RoundToSecond(std::max<Micros>(window.end - position, 0)),
                  false)}});
    } else {
      time = FormatClock(RoundToSecond(position - window.start), false);
    }
    const bool ad =
        !seek_bar.live &&
        AdMarkAt(seek_bar.ad_markers, AdMarkQuery{.position = position,
                                                  .playhead = Position(),
                                                  .start = window.start,
                                                  .end = window.end,
                                                  .width = line.width});
    const std::string_view chapter =
        ChaptersDrawn(*view_model_, layout_->viewport.width)
            ? ChapterTitleAt(seek_bar.chapters, position)
            : std::string_view{};
    const auto metrics = input_.shaper->Metrics();
    const float line_height = (metrics.ascent + metrics.descent) * size;
    const SeekPreviewPlace place{
        .scale = scale,
        .finger = input_.touch_input && seek_bar.scrub.has_value(),
        .edge = seek->region == "edge"};
    const float bottom = SeekPreviewBottom(line, place);
    const float centre = SeekPreviewCentre(line, fraction, seek->rtl, place);
    const ShapedText clock = input_.shaper->ShapeClock(time);
    const ShapedText mark =
        ad ? input_.shaper->Shape(
                 " " + input_.catalogue->Resolve("seek.ad_mark", {}),
                 TextDirection::kLeftToRight)
           : ShapedText{};
    const float clock_width = (clock.advance + mark.advance) * size;
    const float time_baseline = bottom - (metrics.descent * size);
    const float clock_x = centre - (clock_width / 2);
    Rect box{clock_x, bottom - line_height, clock_width, line_height};
    const GlyphStyle bold{.bold = true, .italic = false, .sideways = false};
    const auto paint = [&](const ShapedText& shaped, Point origin,
                           const Rgba& ink, GlyphStyle style) {
      PaintSeekPreviewShadow(shaped, origin, size, alpha);
      PaintText(shaped, origin, size, Scaled(ink, alpha), style);
    };
    paint(clock, Point{clock_x, time_baseline}, kControlInkColour, {});
    if (ad) {
      paint(mark, Point{clock_x + (clock.advance * size), time_baseline},
            kAdDotColour, bold);
    }
    if (!chapter.empty()) {
      const std::string name = FitPreviewName(
          chapter, kSeekPreviewNameWidth * scale, [&](std::string_view text) {
            return input_.shaper->Shape(text, TextDirection::kAuto).advance *
                   size;
          });
      const ShapedText shaped =
          input_.shaper->Shape(name, TextDirection::kAuto);
      const float width = shaped.advance * size;
      const float name_bottom =
          bottom - line_height - (kSeekPreviewNameGap * scale);
      const Point origin{centre - (width / 2),
                         name_bottom - (metrics.descent * size)};
      paint(shaped, origin, kControlInkColour, bold);
      box = box.United(
          Rect{origin.x, name_bottom - line_height, width, line_height});
    }
    Occupy(box.Inflated(kSeekPreviewCaptionGap), alpha);
  }

  void PaintSeekPreviewShadow(const ShapedText& shaped, Point origin,
                              float size, float alpha) {
    if (input_.high_contrast) {
      return;
    }
    const float scale = ControlScale();
    float x = origin.x;
    for (const ShapedGlyph& glyph : shaped.glyphs) {
      list_.DrawGlyphShadow(glyph.glyph,
                            Point{x + (glyph.x_offset * size),
                                  origin.y - (glyph.y_offset * size) +
                                      (kSeekPreviewShadowOffset * scale)},
                            size, ControlShadow(alpha), glyph.face_id,
                            kSeekPreviewShadowSigma * scale);
      x += glyph.x_advance * size;
    }
  }

  [[nodiscard]] bool LeftOutOfChrome(ControlId id) const {
    return (layout_->statistics_holding && id == ControlId::kSettings) ||
           (StatisticsShown() && id == ControlId::kReplayCentre);
  }

  void PushHoldFade() {
    if (!layout_->statistics_holding) {
      return;
    }
    const float faded = EvaluateEasing(kStatisticsHoldEase, HoldProgress());
    list_.PushMotion(Affine{}, 1 - ((1 - kStatisticsHoldFade) * faded));
  }

  void PopHoldFade() {
    if (!layout_->statistics_holding) {
      return;
    }
    list_.PopMotion();
    PaintHeldSettings();
  }

  void PaintHeldSettings() {
    const auto found = std::ranges::find(
        layout_->controls, ControlId::kSettings, &ControlLayout::id);
    const ControlView* view = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kSettings);
    if (found == layout_->controls.end() || view == nullptr) {
      return;
    }
    icon_turn_ = input_.reduced_motion
                     ? 0.0F
                     : HoldProgress() * 2 * std::numbers::pi_v<float>;
    PaintButton(*found, *view);
    icon_turn_ = 0;
  }

  void PaintTurnedIcon(const Rect& icon, IconId icon_id, const Rgba& colour,
                       float alpha, const std::optional<IconMotion>& motion) {
    if (icon_turn_ != 0) {
      list_.PushMotion(RotationAbout(icon.Centre(), icon_turn_), 1.0F);
    }
    PaintIcon(icon, icon_id, colour, alpha, motion);
    if (icon_turn_ != 0) {
      list_.PopMotion();
    }
  }

  void PaintSeekFeedback() {
    if (input_.animator == nullptr || view_model_->modes.ad_active) {
      return;
    }
    const std::optional<SeekFeedback> feedback =
        input_.animator->Seek(input_.now_us);
    if (!feedback.has_value()) {
      return;
    }
    const auto [width, height] = layout_->viewport;
    float side = style_.target;
    float centre_y = height / 2;
    float from_edge = width / (2 * 2);
    if (width < kCompactPlayerWidth) {
      side = kCompactSeekFeedbackSize;
      from_edge = width * (width < kMinimalPlayerWidth
                               ? kMinimalSeekFeedbackSideCentreRatio
                               : kSeekFeedbackSideCentreRatio);
      if (width < kSmallPlayerWidth) {
        side = static_cast<float>(width < kNarrowPlayerWidth
                                      ? kNarrowSeekFeedbackSize
                                      : kSmallSeekFeedbackSize);
        centre_y = height * (width < kMinimalPlayerWidth
                                 ? kMinimalPlayCentreRatio
                                 : kSmallSeekFeedbackCentreRatio);
      }
      if (!layout_->band.Empty()) {
        side = std::min(side, layout_->band.y);
        centre_y = std::min(centre_y, layout_->band.y - (side / 2));
      }
    }
    if (side <= 0) {
      return;
    }
    const float centre_x = feedback->backwards ? from_edge : width - from_edge;
    const Rect box{centre_x - (side / 2), centre_y - (side / 2), side, side};
    Occupy(box);
    PaintIcon(box, feedback->icon, style_.text_primary, 1, feedback->motion);
  }

  [[nodiscard]] SkipSurroundings AroundSkip(const SkipFrame& frame) const {
    const auto [width, height] = layout_->viewport;
    SkipSurroundings around{
        .viewport = layout_->viewport,
        .backwards = frame.backwards,
        .upright =
            layout_->viewport_controls == umbra::ui::ViewportControls::kUpright,
        .edge = std::ranges::any_of(
            view_model_->layout.regions,
            [](const auto& region) { return region.name == "edge"; }),
        .disc =
            view_model_->layout.centre_play == umbra::ui::CentrePlay::kDisc ||
            view_model_->layout.centre_play == umbra::ui::CentrePlay::kGlass,
        .play_size = 0,
        .play_centre = 0.5F,
        .caption_rest = 0,
        .clear_bottom = height,
        .statistics = layout_->statistics_panel.has_value()};
    if (layout_->centre_play.has_value()) {
      around.play_size = layout_->centre_play->box.width;
      around.play_centre = layout_->centre_play->box.Centre().y / height;
    }
    float top = height;
    for (const ControlLayout& control : layout_->controls) {
      if (!control.hit.Empty() && control.hit.Centre().y > height / 2) {
        top = std::min(top, control.hit.y);
      }
    }
    around.caption_rest =
        layout_->captions.has_value() ? layout_->captions->shown : height - top;
    if (view_model_->modes.chrome_visible) {
      around.clear_bottom = top;
    }
    return around;
  }

  void PaintSkipFeedback() {
    if (!input_.skip.has_value() || view_model_->modes.ad_active) {
      return;
    }
    const SkipFrame& frame = *input_.skip;
    const std::optional<SkipSpot> spot = PlaceSkip(AroundSkip(frame));
    if (!spot.has_value()) {
      return;
    }
    const auto kind = view_model_->layout.centre_play;
    const bool disc = kind == umbra::ui::CentrePlay::kDisc ||
                      kind == umbra::ui::CentrePlay::kGlass;
    const float side = spot->size;
    const Rect box{spot->centre.x - (side / 2), spot->centre.y - (side / 2),
                   side, side};
    const float away = frame.backwards ? -1.0F : 1.0F;
    const bool arrow =
        view_model_->layout.skip_feedback == umbra::ui::SkipFeedback::kArrow;
    Affine motion =
        Affine::Translation(arrow ? 0 : away * kSkipNudge * frame.beat, 0);
    const float left = 1 - frame.arrival;
    if (style_.settings_menu == kListStyle) {
      motion =
          Affine::Translation(away * kSkipListArrival * left, 0).After(motion);
    } else if (style_.settings_menu == kDrawerStyle) {
      motion = Affine::Translation(away * kSkipDrawerArrival * left, 0)
                   .After(motion);
    } else if (style_.settings_menu == kSheetStyle) {
      const float scale = 1 - ((1 - kSkipSheetScale) * left);
      motion = Affine{.a = scale,
                      .b = 0,
                      .c = 0,
                      .d = scale,
                      .e = spot->centre.x * (1 - scale),
                      .f = spot->centre.y * (1 - scale)}
                   .After(motion);
    }
    list_.PushMotion(motion, frame.arrival * frame.alpha);
    Occupy(box);
    if (disc) {
      PaintCentreDisc(box, kind == umbra::ui::CentrePlay::kGlass, 1);
    }
    if (arrow) {
      PaintSkipRing(box, disc, frame);
    }
    PaintSkipSeconds(box, disc, arrow, frame);
    list_.PopMotion();
  }

  void PaintSkipRing(const Rect& box, bool disc, const SkipFrame& frame) {
    if (input_.skip_shapes == nullptr) {
      return;
    }
    const auto& style = view_model_->progress.style;
    const SkipRing& shapes = input_.skip_shapes->For(
        style.has_value() ? static_cast<float>(style->rest_height_px) : 0,
        frame.backwards);
    if (shapes.halo == nullptr || shapes.ring == nullptr) {
      return;
    }
    const float side = box.width * (disc ? kSkipDiscRing : 1.0F);
    const Point centre{box.Centre().x, box.Centre().y - (side * kSkipRingLift)};
    const Rect area{centre.x - (side / 2), centre.y - (side / 2), side, side};
    const float spread =
        side * (kSkipRingBox + (2 * kSkipHaloBleed)) / kSkipRingBox;
    const Rect halo_area{centre.x - (spread / 2), centre.y - (spread / 2),
                         spread, spread};
    const float turn = frame.backwards ? -kSkipTurnRadians : kSkipTurnRadians;
    list_.PushMotion(RotationAbout(box.Centre(), frame.beat * turn), 1.0F);
    ShapeCells cells{.needed = disc ? 1U : 2U, .stands_in = false};
    if (!disc) {
      list_.DrawShape(halo_area, IconId::kSeekForward, shapes.halo,
                      kSkipHaloColour, cells);
      cells.needed = 0;
    }
    list_.DrawShape(area, IconId::kSeekForward, shapes.ring, kSkipColour,
                    cells);
    list_.PopMotion();
  }

  void PaintSkipSeconds(const Rect& box, bool disc, bool arrow,
                        const SkipFrame& frame) {
    std::string text = std::to_string(frame.seconds);
    if (!arrow) {
      text.insert(0, frame.backwards ? "\xE2\x88\x92" : "+");
    }
    float size = box.width * (disc ? kSkipDiscNumber : kSkipNumber);
    if (arrow) {
      size = box.width * (disc ? kSkipDiscInner : kSkipInner);
      if (frame.seconds > kSkipLongAbove) {
        size *= kSkipLongNumber;
      }
    }
    const ShapedText shaped =
        input_.shaper->Shape(text, TextDirection::kLeftToRight);
    const FontMetrics metrics = input_.shaper->Metrics();
    const Point origin{
        box.Centre().x - (shaped.advance * size / 2),
        box.Centre().y + ((metrics.ascent - metrics.descent) * size / 2)};
    if (!disc) {
      float x = origin.x;
      for (const ShapedGlyph& glyph : shaped.glyphs) {
        list_.DrawGlyphShadow(
            glyph.glyph,
            Point{x + (glyph.x_offset * size),
                  origin.y - (glyph.y_offset * size) + kSkipShadowOffset},
            size, kSkipShadowColour, glyph.face_id, kSkipShadowSigma);
        x += glyph.x_advance * size;
      }
    }
    const GlyphStyle bold{.bold = true, .italic = false, .sideways = false};
    PaintText(shaped, origin, size, kSkipColour, bold);
    const auto& style = view_model_->progress.style;
    if (!arrow && style.has_value() &&
        StrokeForBar(static_cast<float>(style->rest_height_px)).weight >=
            kSkipHeavyWeight) {
      PaintText(shaped, Point{origin.x + (size * kSkipHeavyStrike), origin.y},
                size, kSkipColour, bold);
    }
  }

  void PaintLoadingRing(const SpinnerLayout& spinner, float alpha) {
    const RingPlacement ring{.centre = spinner.centre,
                             .area = spinner.side,
                             .height = spinner.ring_height,
                             .line = 0,
                             .disc = spinner.disc,
                             .gap = spinner.ring_gap};
    if (spinner.disc <= 0) {
      DrawRingShadow(list_, ring, alpha);
    }
    std::optional<IconMotion> motion =
        input_.animator == nullptr ? std::nullopt
                                   : input_.animator->Spinner(input_.now_us);
    if (input_.reduced_motion) {
      motion = IconMotion{};
      motion->pose.rotate = ReducedRingTurnDegrees(input_.now_us);
    }
    const float side = spinner.side;
    const std::optional<IconShadow> kept =
        std::exchange(icon_shadow_, std::nullopt);
    PaintIcon(Rect{spinner.centre.x - (side / 2), spinner.centre.y - (side / 2),
                   side, side},
              IconId::kSpinner, Scaled(style_.text_primary, alpha), alpha,
              motion);
    icon_shadow_ = kept;
  }

  void FadeRing() {
    if (input_.chrome_motion == nullptr) {
      return;
    }
    const float alpha = Animate(&ThemedChromeMotion::ring, 0.0F, kRingFadeUs);
    std::optional<SpinnerLayout>& last = input_.chrome_motion->last_ring;
    if (alpha <= 0 || !last.has_value()) {
      last.reset();
      return;
    }
    PaintLoadingRing(*last, alpha);
  }

  void PaintSpinner(const SpinnerLayout& spinner) {
    if (spinner.ring) {
      const float alpha = Animate(&ThemedChromeMotion::ring, 1.0F, kRingFadeUs);
      if (input_.chrome_motion != nullptr) {
        input_.chrome_motion->last_ring = spinner;
      }
      PaintLoadingRing(spinner, alpha);
      return;
    }
    if (input_.animator != nullptr) {
      if (const std::optional<IconMotion> motion =
              input_.animator->Spinner(input_.now_us)) {
        const float side = spinner.side;
        PaintIcon(Rect{spinner.centre.x - (side / 2),
                       spinner.centre.y - (side / 2), side, side},
                  IconId::kSpinner,
                  spinner.themed ? style_.text_primary : style_.accent, 1,
                  motion);
        return;
      }
    }
    const float radius = spinner.radius + (spinner.dot / 2);
    Occupy(Rect{spinner.centre.x - radius, spinner.centre.y - radius,
                2 * radius, 2 * radius},
           style_.accent.alpha);
    const float phase = SpinnerPhase(input_.now_us, style_.spinner_period_us);
    const auto count = static_cast<float>(kSpinnerDots);
    const float head = phase * count;
    for (std::size_t index = 0; index < kSpinnerDots; ++index) {
      const float angle = 2 * kPi * static_cast<float>(index) / count;
      const Point centre{spinner.centre.x + (spinner.radius * std::sin(angle)),
                         spinner.centre.y - (spinner.radius * std::cos(angle))};
      float behind = head - static_cast<float>(index);
      behind -= std::floor(behind / count) * count;
      const float intensity = 1 - (behind / count);
      list_.FillRoundedRect(
          Rect{centre.x - (spinner.dot / 2), centre.y - (spinner.dot / 2),
               spinner.dot, spinner.dot},
          spinner.dot / 2, Scaled(style_.accent, (intensity + 1) / 2));
    }
  }

  [[nodiscard]] bool RingOverDisc() const {
    if (layout_->spinner.has_value()) {
      return layout_->spinner->ring && layout_->spinner->disc > 0;
    }
    return input_.chrome_motion != nullptr &&
           input_.chrome_motion->last_ring.has_value() &&
           input_.chrome_motion->last_ring->disc > 0;
  }

  void PaintWaiting() {
    const bool ring = layout_->spinner.has_value() && layout_->spinner->ring &&
                      !StatisticsCoverCaptions();
    if (!ring) {
      FadeRing();
    }
    if (!layout_->spinner.has_value() || StatisticsCoverCaptions()) {
      return;
    }
    PaintSpinner(*layout_->spinner);
    if (layout_->reconnecting.has_value()) {
      PaintReconnect(*layout_->reconnecting);
    }
  }

  void PaintReconnect(const ReconnectLayout& status) {
    if (status.style.has_value() && *status.style != CardStyle::kList) {
      const float radius = *status.style == CardStyle::kSheet
                               ? kNoticeSheetRadius
                               : kNoticeRadius;
      PaintNoticeSurface(*status.style, status.surface, status.surface, radius,
                         1);
    }
    for (const TextBlock& line : status.text) {
      PaintReconnectLine(line, 1, status.style == CardStyle::kList);
    }
    for (const TextBlock& line : status.detail) {
      PaintReconnectLine(line, kReconnectDetailOpacity,
                         status.style == CardStyle::kList);
    }
  }

  void PaintReconnectLine(const TextBlock& line, float alpha, bool list) {
    if (list) {
      PaintNoticeGlow(line, line.origin, alpha);
      PaintText(line.shaped, line.origin, line.font_size,
                Scaled(kNoticeText, alpha));
      return;
    }
    float x = line.origin.x;
    for (const ShapedGlyph& glyph : line.shaped.glyphs) {
      const Point at{x + (glyph.x_offset * line.font_size),
                     line.origin.y - (glyph.y_offset * line.font_size) +
                         kReconnectShadowOffset};
      list_.DrawGlyphShadow(glyph.glyph, at, line.font_size,
                            Scaled(kReconnectShadow, alpha), glyph.face_id,
                            kReconnectShadowBlur / 2);
      x += glyph.x_advance * line.font_size;
    }
    PaintText(line.shaped, line.origin, line.font_size,
              Scaled(kNoticeText, alpha));
  }

  void PaintNotice(const NoticeLayout& notice) {
    const float alpha = input_.notice_alpha;
    const float shift = input_.notice_shift;
    const float slide = input_.notice_slide;
    const auto moved = [shift, slide](const Rect& rect) {
      return Rect{rect.x + slide, rect.y + shift, rect.width, rect.height};
    };
    PaintNoticeSurface(notice.style, moved(notice.card), moved(notice.surface),
                       notice.radius, alpha);
    if (!notice.icon.Empty()) {
      PaintIcon(moved(notice.icon), IconId::kError, kNoticeText, alpha,
                std::nullopt);
    }
    for (const TextBlock& line : notice.lines) {
      const Point origin{line.origin.x + slide, line.origin.y + shift};
      if (notice.style == CardStyle::kList) {
        PaintNoticeGlow(line, origin, alpha);
      }
      PaintText(line.shaped, origin, line.font_size,
                Scaled(kNoticeText, alpha));
    }
    if (notice.code) {
      PaintText(
          notice.code->shaped,
          Point{notice.code->origin.x + slide, notice.code->origin.y + shift},
          notice.code->font_size,
          Scaled(kNoticeText, kNoticeCodeOpacity * alpha));
    }
    if (!notice.close.Empty()) {
      const Point centre = notice.close.Centre();
      const Rect glyph{centre.x - (kNoticeCloseIconSize / 2),
                       centre.y - (kNoticeCloseIconSize / 2),
                       kNoticeCloseIconSize, kNoticeCloseIconSize};
      PaintIcon(moved(glyph), IconId::kClose, kNoticeText,
                kNoticeCloseOpacity * alpha, std::nullopt);
    }
  }

  void PaintNoticeSurface(CardStyle style, const Rect& card,
                          const Rect& surface, float radius, float alpha) {
    if (style == CardStyle::kList) {
      PaintNoticeHalo(surface, alpha);
      return;
    }
    list_.DrawSoftShadow(
        SoftShadowCommand{.rect = card,
                          .radius = radius,
                          .offset = kNoticeShadowOffset,
                          .sigma = kNoticeShadowBlur / 2,
                          .alpha = kNoticeShadow.alpha * alpha});
    if (style == CardStyle::kSheet) {
      penumbra::VideoFilterStack filter;
      filter.operation_count = 1;
      filter.operations[0] = penumbra::VideoFilterOperation{
          .kind = penumbra::VideoFilterKind::kSaturate,
          .amount = kNoticeSheetSaturation,
          .colour = {}};
      PaintCard(surface, radius, kNoticeSheetBlur, filter,
                Scaled(kNoticeSheetSurface, alpha), alpha);
      list_.StrokeRoundedRect(surface, radius, kNoticeSheetBorderWidth,
                              Scaled(kNoticeSheetBorder, alpha));
      return;
    }
    if (style != CardStyle::kDrawer) {
      list_.FillRoundedRect(surface, radius, Scaled(kNoticeSurface, alpha));
      return;
    }
    list_.PushClip(card);
    list_.FillRoundedRect(surface, radius, Scaled(kNoticeDrawerSurface, alpha));
    list_.PopClip();
  }

  void PaintNoticeHalo(const Rect& card, float alpha) {
    const float across = card.width + kNoticeListHaloStart + kNoticeListHaloEnd;
    const float down = card.height + kNoticeListHaloTop + kNoticeListHaloBottom;
    list_.DrawHalo(HaloCommand{
        .rect = Rect{card.x - kNoticeListHaloStart - across,
                     card.y - kNoticeListHaloTop - down, 2 * across, 2 * down},
        .core = kNoticeListHaloCore,
        .colour = Scaled(kNoticeListHalo, alpha)});
  }

  void PaintNoticeGlow(const TextBlock& line, Point origin, float alpha) {
    float x = origin.x;
    for (const ShapedGlyph& glyph : line.shaped.glyphs) {
      const Point at{x + (glyph.x_offset * line.font_size),
                     origin.y - (glyph.y_offset * line.font_size)};
      list_.DrawGlyphShadow(glyph.glyph, at, line.font_size,
                            Scaled(kNoticeListGlow, alpha), glyph.face_id,
                            kNoticeListGlowBlur / 2);
      list_.DrawGlyphShadow(glyph.glyph,
                            Point{at.x, at.y + kNoticeListShadowOffset},
                            line.font_size, Scaled(kNoticeListShadow, alpha),
                            glyph.face_id, kNoticeListShadowBlur / 2);
      x += glyph.x_advance * line.font_size;
    }
  }

  void PaintCard(const Rect& box, float radius, float blur,
                 const penumbra::VideoFilterStack& filter, const Rgba& tint,
                 float alpha) {
    if (!input_.glass_surfaces) {
      list_.FillRoundedRect(box, radius, tint);
      return;
    }
    list_.DrawGlass(GlassCommand{.rect = box,
                                 .filter = filter,
                                 .blur_radius = blur,
                                 .tint = tint,
                                 .fallback = tint,
                                 .opacity = alpha,
                                 .radius = radius});
  }

  void PaintError(const ErrorLayout& error) {
    const Rect viewport{0, 0, layout_->viewport.width,
                        layout_->viewport.height};
    Occupy(viewport);
    const float fade = input_.error_alpha;
    if (error.details && error.details->scroll_area) {
      PaintCompactErrorPage(error, viewport, fade);
      return;
    }
    PaintErrorScrim(error, viewport, fade);
    const float left = 1 - input_.error_arrival;
    Affine arrival =
        ScaleAbout(error.panel.Centre(), 1 - (left * (1 - kErrorArrivalScale)));
    if (error.style == CardStyle::kList) {
      arrival = Affine::Translation(
          (error.rtl ? -left : left) * kErrorListArrival, 0);
    } else if (error.style == CardStyle::kDrawer &&
               error.surface.height >= viewport.height) {
      arrival = Affine::Translation(
          (error.rtl ? -left : left) * error.surface.width, 0);
    }
    list_.PushMotion(arrival, fade);
    const Pose pose = input_.animator == nullptr
                          ? Pose{}
                          : input_.animator->Region("centre", 0, input_.now_us);
    Moved(pose, error.panel, [&] {
      PaintErrorSurface(error);
      const auto& details = input_.error_details_pose;
      if (details.sheet) {
        list_.PushClip(*details.sheet);
      }
      Pose body;
      body.translate = details.body;
      body.opacity = details.body_alpha;
      Moved(body, {}, [&] { PaintErrorBody(error); });
      if (details.sheet) {
        list_.PopClip();
      }
    });
    list_.PopMotion();
    for (const ErrorButton& button : error.buttons) {
      if (button.action == ErrorAction::kLeaveFullscreen) {
        PaintErrorButton(error, button);
      }
    }
  }

  void PaintCompactErrorPage(const ErrorLayout& error, const Rect& viewport,
                             float fade) {
    const auto& details = *error.details;
    list_.FillRoundedRect(viewport, 0, Scaled(kCompactDetailsSurface, fade));
    list_.PushMotion(Affine{}, fade);
    if (details.heading) {
      const TextBlock& heading = *details.heading;
      PaintText(heading.shaped, heading.origin, heading.font_size, kErrorText,
                GlyphStyle{.bold = true, .italic = false, .sideways = false});
    }
    list_.PushClip(*details.scroll_area);
    Pose rows;
    rows.translate = input_.error_details_pose.rows;
    rows.opacity = input_.error_details_pose.rows_alpha;
    Moved(rows, {}, [&] { PaintErrorRows(error.style, details); });
    for (const ErrorButton& button : error.buttons) {
      if (button.action == ErrorAction::kCopy && !button.hit.Empty()) {
        PaintErrorButton(error, button);
      }
    }
    if (details.scroll < details.scroll_limit) {
      const Rect& area = *details.scroll_area;
      constexpr float step = 1;
      for (float offset = 0; offset < kCompactDetailsFade; offset += step) {
        list_.FillRoundedRect(
            {area.x, area.Bottom() - kCompactDetailsFade + offset, area.width,
             step},
            0,
            Scaled(kCompactDetailsSurface,
                   (offset + step / 2) / kCompactDetailsFade));
      }
    }
    list_.PopClip();
    for (const ErrorButton& button : error.buttons) {
      if (button.action == ErrorAction::kBack ||
          button.action == ErrorAction::kLeaveFullscreen) {
        PaintErrorButton(error, button);
      }
    }
    list_.PopMotion();
  }

  void PaintErrorScrim(const ErrorLayout& error, const Rect& viewport,
                       float fade) {
    switch (error.style) {
      case CardStyle::kPanel:
        list_.FillRoundedRect(
            viewport, 0,
            Scaled(error.compact ? kCompactErrorScrim : kErrorScrim, fade));
        return;
      case CardStyle::kSheet:
        list_.FillRoundedRect(viewport, 0, Scaled(kErrorSheetScrim, fade));
        return;
      case CardStyle::kDrawer:
        list_.FillRoundedRect(viewport, 0, Scaled(kErrorDrawerScrim, fade));
        return;
      case CardStyle::kList:
        break;
    }
    const float strip = viewport.width / kErrorListScrimStrips;
    float start = 0;
    for (int index = 1; start < viewport.width; ++index) {
      const float end = std::min(viewport.width,
                                 std::round(strip * static_cast<float>(index)));
      if (end <= start) {
        continue;
      }
      const float middle = (start + end) / (2 * viewport.width);
      const float from_dense = error.rtl ? middle : 1 - middle;
      list_.FillRoundedRect(Rect{start, 0, end - start, viewport.height}, 0,
                            Scaled(ListScrimAt(from_dense), fade));
      start = end;
    }
  }

  [[nodiscard]] static Rgba ListScrimAt(float from_dense) {
    const auto between = [](const Rgba& near, const Rgba& far, float part) {
      Rgba mixed = near;
      mixed.alpha = near.alpha +
                    ((far.alpha - near.alpha) * std::clamp(part, 0.0F, 1.0F));
      return mixed;
    };
    if (from_dense < kErrorListScrimMiddleStop) {
      return between(kErrorListScrimNear, kErrorListScrimMiddle,
                     (from_dense - kErrorListScrimNearStop) /
                         (kErrorListScrimMiddleStop - kErrorListScrimNearStop));
    }
    return between(kErrorListScrimMiddle, kErrorListScrimFar,
                   (from_dense - kErrorListScrimMiddleStop) /
                       (1 - kErrorListScrimMiddleStop));
  }

  void PaintErrorSurface(const ErrorLayout& error) {
    if (error.style == CardStyle::kSheet) {
      const Rect surface =
          input_.error_details_pose.sheet.value_or(error.surface);
      PaintCard(surface, error.surface_radius, kErrorSheetBlur, {},
                kErrorSheetSurface, input_.error_alpha);
      list_.StrokeRoundedRect(surface, error.surface_radius,
                              kErrorSheetBorderWidth, kErrorSheetBorder);
      return;
    }
    if (error.style == CardStyle::kDrawer) {
      Rect box = error.surface;
      box.height += error.surface_radius;
      list_.FillRoundedRect(box, error.surface_radius, kErrorDrawerSurface);
    }
  }

  void PaintErrorDetails(const ErrorLayout& error) {
    if (!error.details) {
      return;
    }
    const ErrorDetailsLayout& details = *error.details;
    if (details.heading) {
      PaintText(details.heading->shaped, details.heading->origin,
                details.heading->font_size, kErrorText,
                GlyphStyle{.bold = true, .italic = false, .sideways = false});
    }
    Pose rows;
    rows.translate = input_.error_details_pose.rows;
    rows.opacity = input_.error_details_pose.rows_alpha;
    Moved(rows, {}, [&] { PaintErrorRows(error.style, details); });
  }

  void PaintErrorRows(CardStyle style, const ErrorDetailsLayout& details) {
    if (!details.box.Empty()) {
      list_.DrawSoftShadow(SoftShadowCommand{
          .rect = details.box,
          .radius = kErrorDetailsRadius,
          .offset = kErrorDetailsShadowOffset,
          .sigma = kErrorDetailsShadowBlur / 2,
          .alpha = kErrorDetailsShadow.alpha * input_.error_alpha});
      list_.FillRoundedRect(details.box, kErrorDetailsRadius,
                            kErrorDetailsSurface);
    }
    if (details.rule) {
      list_.FillRoundedRect(*details.rule, 0,
                            style == CardStyle::kDrawer
                                ? kErrorDetailsDrawerRule
                                : kErrorDetailsSheetRule);
    }
    for (const TextBlock& label : details.labels) {
      PaintText(label.shaped, label.origin, label.font_size,
                Scaled(kErrorText, kErrorDetailsLabelOpacity));
    }
    for (const TextBlock& value : details.values) {
      PaintText(value.shaped, value.origin, value.font_size, kErrorText);
    }
  }

  void PaintErrorDetailsButton(const ErrorLayout& error,
                               const ErrorButton& button, Rgba foreground,
                               bool tv_focused) {
    if (!button.text) {
      return;
    }
    if (!error.plain_retry && !tv_focused) {
      list_.FillRoundedRect(button.hit, button.hit.height / 2,
                            kErrorDetailsActionSurface);
    }
    const TextBlock& label = *button.text;
    PaintText(label.shaped, label.origin, label.font_size, foreground);
    const bool open = error.details && error.details->open;
    list_.PushMotion(
        RotationAbout(button.icon.Centre(),
                      open ? -kErrorChevronTurn : kErrorChevronTurn),
        1.0F);
    PaintIcon(button.icon, IconId::kChevron, foreground, 1, std::nullopt);
    list_.PopMotion();
  }

  void PaintErrorBody(const ErrorLayout& error) {
    PaintErrorDetails(error);
    const auto& offsets = input_.error_details_pose.summary;
    Pose part;
    if (!error.icon.Empty()) {
      part.translate = offsets.icon;
      Moved(part, {}, [&] {
        PaintIcon(error.icon, IconId::kError, kErrorText, 1,
                  input_.animator == nullptr
                      ? std::nullopt
                      : input_.animator->Error(input_.now_us));
      });
    }
    part.translate = offsets.title;
    Moved(part, {}, [&] {
      for (const TextBlock& line : error.title) {
        PaintText(line.shaped, line.origin, line.font_size, kErrorText,
                  GlyphStyle{.bold = true, .italic = false, .sideways = false});
      }
    });
    part.translate = offsets.advice;
    Moved(part, {}, [&] {
      for (const TextBlock& line : error.message) {
        PaintText(line.shaped, line.origin, line.font_size,
                  Scaled(kErrorText, kErrorAdviceOpacity));
      }
    });
    for (const ErrorButton& button : error.buttons) {
      switch (button.action) {
        case ErrorAction::kLeaveFullscreen:
          continue;
        case ErrorAction::kBack:
          part.translate = {};
          break;
        case ErrorAction::kCopy:
          part.translate = offsets.code;
          break;
        case ErrorAction::kRetry:
        case ErrorAction::kDetails:
          part.translate = offsets.actions;
          break;
      }
      Moved(part, {}, [&] { PaintErrorButton(error, button); });
    }
  }

  Rect ErrorFocusBox(const ErrorButton& button) const {
    if (button.action == ErrorAction::kBack) {
      return button.icon.Inflated(kTvErrorBackSpread);
    }
    if (button.action == ErrorAction::kLeaveFullscreen) {
      const Point centre = button.hit.Centre();
      const float half = kErrorExitSize / 2;
      return Rect{centre.x - half, centre.y - half, kErrorExitSize,
                  kErrorExitSize}
          .Inflated(kTvErrorExitSpread);
    }
    return button.hit;
  }

  void PaintErrorButton(const ErrorLayout& error, const ErrorButton& button) {
    const bool focused = error.focus == button.action;
    const bool tv = view_model_->modes.layout == umbra::ui::Layout::kTv;
    if (!FillFocus() || !focused) {
      if (focused) {
        list_.StrokeRoundedRect(button.hit.Inflated(2), button.hit.height / 2,
                                2, kErrorText);
      }
      PaintErrorButtonFace(
          error, button, tv || (FillFocus() && error.focus.has_value()), false);
      return;
    }
    const bool text_action = !tv && error.plain_retry &&
                             (button.action == ErrorAction::kRetry ||
                              button.action == ErrorAction::kDetails);
    const Rect box = text_action ? button.hit.Inflated(kKeyboardFocusTextRoom)
                                 : ErrorFocusBox(button);
    const bool back = button.action == ErrorAction::kBack;
    const bool exit = button.action == ErrorAction::kLeaveFullscreen;
    const float scale = text_action    ? 1
                        : back || exit ? kTvErrorIconScale
                                       : kTvErrorPillScale;
    Pose focus;
    focus.scale = {scale, scale};
    Moved(focus, box, [&] {
      const float radius =
          text_action ? kKeyboardFocusTextRoom : box.height / 2;
      if (!back && !text_action) {
        list_.DrawSoftShadow(SoftShadowCommand{
            .rect = box,
            .radius = radius,
            .offset = kTvErrorFocusShadowOffset,
            .sigma = exit ? kTvErrorExitShadowSigma : kTvErrorFocusShadowSigma,
            .alpha = kTvErrorFocusShadowOpacity});
      }
      list_.FillRoundedRect(box, radius, kErrorText);
      PaintErrorButtonFace(error, button, tv, true);
    });
  }

  void PaintErrorButtonFace(const ErrorLayout& error, const ErrorButton& button,
                            bool tv, bool tv_focused) {
    const bool focused = error.focus == button.action;
    const bool hovered = error.hover == button.action;
    const Rgba ink = tv_focused ? kErrorRetryText : kErrorText;
    if (button.action == ErrorAction::kLeaveFullscreen) {
      const Point centre = button.hit.Centre();
      PaintIcon(Rect{centre.x - (kErrorExitIconSize / 2),
                     centre.y - (kErrorExitIconSize / 2), kErrorExitIconSize,
                     kErrorExitIconSize},
                IconId::kFullscreenExit, ink, 1, std::nullopt);
      return;
    }
    if (button.action == ErrorAction::kBack) {
      PaintIcon(button.icon, error.rtl ? IconId::kChevron : IconId::kBack, ink,
                1, std::nullopt);
      return;
    }
    if (!button.text.has_value()) {
      return;
    }
    if (button.action == ErrorAction::kDetails) {
      PaintErrorDetailsButton(
          error, button,
          Scaled(ink, error.plain_retry && !focused && !hovered
                          ? kErrorDetailsListActionOpacity
                          : 1.0F),
          tv_focused);
      return;
    }
    const TextBlock& label = *button.text;
    Rgba foreground =
        Scaled(ink, focused || hovered ? 1.0F : kErrorCodeOpacity);
    GlyphStyle glyph_style;
    if (button.action == ErrorAction::kRetry) {
      if (tv) {
        if (!tv_focused) {
          list_.FillRoundedRect(button.hit, button.hit.height / 2,
                                Scaled(kErrorText, kTvErrorRetryOpacity));
        }
        foreground = ink;
      } else if (error.plain_retry) {
        foreground = kErrorText;
        glyph_style.bold = true;
      } else {
        list_.FillRoundedRect(button.hit, button.hit.height / 2, kErrorText);
        foreground = kErrorRetryText;
      }
    }
    PaintText(label.shaped, label.origin, label.font_size, foreground,
              glyph_style);
  }

  FrameInput input_;
  Style style_;
  const umbra::ui::ViewModel* view_model_;
  const Layout* layout_;
  DrawList list_;
  TrackLook track_look_;
  LineDrawing volume_line_;
  std::vector<Point> track_cuts_;
  std::vector<LineSpan> chapter_pieces_;
  float cut_radius_ = 0;
  std::optional<IconShadow> icon_shadow_;
  float icon_turn_ = 0;
  bool bottom_shade_eligible_ = false;
  std::vector<umbra::text::CaptionRect> occupied_;
  std::array<Rect, kRegions.size()> region_bounds_{};
  Rect* group_ = nullptr;
  Rect clip_;
  Affine transform_;
  float opacity_ = 1;
  bool collect_occupied_ = false;
  float bottom_region_height_ = 0;
  int moving_ = 0;
  std::vector<std::pair<Rect, float>> rings_;
};

}

std::int64_t AdElapsed(const umbra::ui::AdPlayback& ad, std::int64_t now_us) {
  const auto elapsed = static_cast<double>(now_us - ad.playhead.anchor_us);
  const auto moved =
      static_cast<Micros>(std::llround(ad.playhead.rate * elapsed));
  return std::clamp<Micros>(
      ad.playhead.position_us + moved, 0,
      ad.duration_us.value_or(std::numeric_limits<Micros>::max()));
}

std::int64_t ExtrapolatedPosition(const umbra::ui::SeekBarSection& seek_bar,
                                  std::int64_t now_us) {
  const umbra::ui::Playhead& head = seek_bar.playhead;
  const auto elapsed = static_cast<double>(now_us - head.anchor_us);
  const auto moved = static_cast<Micros>(std::llround(head.rate * elapsed));
  const Window window = WindowOf(seek_bar);
  const Micros position = head.position_us + moved;
  if (window.end > window.start) {
    return std::clamp(position, window.start, window.end);
  }
  return std::max<Micros>(position, 0);
}

double PlayheadFraction(const umbra::ui::SeekBarSection& seek_bar,
                        std::int64_t position_us) {
  if (seek_bar.scrub.has_value()) {
    return seek_bar.scrub->fraction;
  }
  if (seek_bar.live && seek_bar.at_live_edge) {
    return 1;
  }
  return FractionOf(WindowOf(seek_bar), position_us);
}

DrawList Compose(const FrameInput& input) { return Painter(input).Run(); }

}
