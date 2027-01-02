#include "umbra/player_ui/caption_frame.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "umbra/player/player.h"
#include "umbra/player/port_access.h"
#include "umbra/player/settings_access.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_budget.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_preferences.h"
#include "umbra/text/caption_style.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::player_ui {
namespace {

constexpr double kFullPercent = 100.0;
constexpr double kCentrePercent = 50.0;
constexpr double kMaxLine = 1000.0;
constexpr double kMicrosPerSecond = 1'000'000.0;
constexpr double kInt64Limit = 9223372036854775808.0;
constexpr int kMaxCues = 64;

enum class Anchor { kStart, kCentre, kEnd };

struct AxisPlacement {
  bool from_end = false;
  Anchor anchor = Anchor::kStart;
  bool lines = false;
  double offset = 0;
  std::optional<double> extent;
};

struct TextAlignment {
  Anchor anchor = Anchor::kCentre;
  bool physical = false;
};

std::string_view AnchorName(Anchor anchor) {
  switch (anchor) {
    case Anchor::kStart:
      return "start";
    case Anchor::kCentre:
      return "centre";
    case Anchor::kEnd:
      return "end";
  }
  return "start";
}

double Clamped(double value, double fallback) {
  if (!std::isfinite(value)) {
    return fallback;
  }
  return std::clamp(value, 0.0, kFullPercent);
}

std::int64_t Micros(double seconds) {
  if (!std::isfinite(seconds)) {
    return 0;
  }
  const double micros = seconds * kMicrosPerSecond;
  if (micros >= kInt64Limit) {
    return std::numeric_limits<std::int64_t>::max();
  }
  if (micros <= -kInt64Limit) {
    return std::numeric_limits<std::int64_t>::min();
  }
  return static_cast<std::int64_t>(std::llround(micros));
}

Anchor AlignmentOf(std::string_view value, bool right_to_left) {
  if (value == "left" || value == "line-left") {
    return Anchor::kStart;
  }
  if (value == "right" || value == "line-right") {
    return Anchor::kEnd;
  }
  if (value == "start" || value == "end") {
    return (value == "start") != right_to_left ? Anchor::kStart : Anchor::kEnd;
  }
  return Anchor::kCentre;
}

Anchor LineAnchorOf(std::string_view value) {
  if (value == "center" || value == "centre") {
    return Anchor::kCentre;
  }
  if (value == "end") {
    return Anchor::kEnd;
  }
  return Anchor::kStart;
}

bool IsAss(const player::TextCue& cue) {
  return cue.ass_placement != player::AssCuePlacement::kNotAss;
}

Anchor PositionAnchor(const player::TextCue& cue) {
  const bool right_to_left = cue.right_to_left && !IsAss(cue);
  return AlignmentOf(
      cue.position_alignment == "auto" ? cue.alignment : cue.position_alignment,
      right_to_left);
}

double PositionPercent(const player::TextCue& cue, Anchor anchor) {
  if (!IsAss(cue) && cue.position_alignment == "auto" &&
      cue.position == kCentrePercent) {
    if (anchor == Anchor::kStart) {
      return 0.0;
    }
    if (anchor == Anchor::kEnd) {
      return kFullPercent;
    }
  }
  return IsAss(cue) ? cue.position : Clamped(cue.position, kCentrePercent);
}

int SnapLine(const player::TextCue& cue) {
  if (cue.line_auto || !std::isfinite(cue.line)) {
    return -1;
  }
  return static_cast<int>(
      std::lround(std::clamp(cue.line, -kMaxLine, kMaxLine)));
}

double MaximumExtent(Anchor anchor, double offset) {
  switch (anchor) {
    case Anchor::kStart:
      return kFullPercent - offset;
    case Anchor::kEnd:
      return offset;
    case Anchor::kCentre:
      return std::min(offset, kFullPercent - offset) * 2.0;
  }
  return kFullPercent;
}

AxisPlacement InlineAxis(const player::TextCue& cue) {
  const Anchor anchor = PositionAnchor(cue);
  AxisPlacement axis;
  axis.anchor = anchor;
  axis.offset = PositionPercent(cue, anchor);
  const double size = Clamped(cue.size, kFullPercent);
  axis.extent =
      IsAss(cue) ? size : std::min(size, MaximumExtent(anchor, axis.offset));
  return axis;
}

std::string_view WritingModeName(const player::TextCue& cue) {
  if (!cue.vertical) {
    return "horizontal";
  }
  return cue.vertical_growing_right ? "vertical_lr" : "vertical_rl";
}

AxisPlacement BlockAxis(const player::TextCue& cue) {
  AxisPlacement axis;
  if (cue.snap_to_lines && !IsAss(cue)) {
    const int line = SnapLine(cue);
    const int index = line < 0 ? std::max(0, -line - 1) : line;
    axis.lines = true;
    axis.offset = index;
    if (cue.vertical ? !cue.vertical_growing_right : line < 0) {
      axis.from_end = true;
      axis.anchor = Anchor::kEnd;
    }
    return axis;
  }
  axis.anchor = LineAnchorOf(cue.line_alignment);
  axis.offset = IsAss(cue) ? cue.line : Clamped(cue.line, 0.0);
  return axis;
}

void WriteAxis(ui::JsonWriter& out, const AxisPlacement& axis) {
  out.Begin('{');
  out.Key("from");
  out.String(axis.from_end ? "end" : "start");
  out.Key("anchor");
  out.String(AnchorName(axis.anchor));
  out.Key("unit");
  out.String(axis.lines ? "lines" : "percent");
  out.Key("offset");
  out.Double(axis.offset);
  out.Key("extent");
  if (axis.extent.has_value()) {
    out.Double(*axis.extent);
  } else {
    out.Null();
  }
  out.End('}');
}

std::string Hex(std::uint32_t value, int digits) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string text(static_cast<std::size_t>(digits), '0');
  for (int index = digits - 1; index >= 0; --index) {
    text[static_cast<std::size_t>(index)] = kDigits[value & 0xFU];
    value >>= 4U;
  }
  return text;
}

std::string ColourText(const penumbra::CaptionColor& colour) {
  return "#" + Hex(colour.red, 2) + Hex(colour.green, 2) + Hex(colour.blue, 2);
}

std::string_view FontFamilyName(penumbra::CaptionFontFamily family) {
  switch (family) {
    case penumbra::CaptionFontFamily::kDefault:
      return "default";
    case penumbra::CaptionFontFamily::kMonospaceSerif:
      return "monospace_serif";
    case penumbra::CaptionFontFamily::kProportionalSerif:
      return "proportional_serif";
    case penumbra::CaptionFontFamily::kMonospaceSans:
      return "monospace_sans";
    case penumbra::CaptionFontFamily::kProportionalSans:
      return "proportional_sans";
    case penumbra::CaptionFontFamily::kCasual:
      return "casual";
    case penumbra::CaptionFontFamily::kCursive:
      return "cursive";
    case penumbra::CaptionFontFamily::kSmallCaps:
      return "small_caps";
  }
  return "default";
}

std::string_view EdgeName(penumbra::CaptionEdgeStyle edge) {
  switch (edge) {
    case penumbra::CaptionEdgeStyle::kNone:
      return "none";
    case penumbra::CaptionEdgeStyle::kRaised:
      return "raised";
    case penumbra::CaptionEdgeStyle::kDepressed:
      return "depressed";
    case penumbra::CaptionEdgeStyle::kUniform:
      return "uniform";
    case penumbra::CaptionEdgeStyle::kDropShadow:
      return "drop_shadow";
  }
  return "none";
}

void WriteNumber(ui::JsonWriter& out, std::string_view key,
                 const std::optional<double>& value) {
  out.Key(key);
  if (value.has_value()) {
    out.Double(*value);
  } else {
    out.Null();
  }
}

void WriteColour(ui::JsonWriter& out, std::string_view key,
                 const std::optional<penumbra::CaptionColor>& value) {
  out.Key(key);
  if (value.has_value()) {
    out.String(ColourText(*value));
  } else {
    out.Null();
  }
}

std::string RgbaText(const text::CaptionRgba& colour) {
  constexpr std::uint32_t kRedShift = 16;
  constexpr std::uint32_t kGreenShift = 8;
  const std::uint32_t rgb =
      (static_cast<std::uint32_t>(colour.red) << kRedShift) |
      (static_cast<std::uint32_t>(colour.green) << kGreenShift) |
      static_cast<std::uint32_t>(colour.blue);
  return "#" + Hex(rgb, 6) + Hex(colour.alpha, 2);
}

void WriteStyle(ui::JsonWriter& out, const text::CaptionAppearance& style) {
  out.Begin('{');
  out.Key("id");
  if (style.style_id.empty()) {
    out.Null();
  } else {
    out.String(style.style_id);
  }
  out.Key("text");
  out.String(RgbaText(style.text));
  out.Key("edge_style");
  if (style.edge_style.has_value()) {
    out.String(EdgeName(*style.edge_style));
  } else {
    out.Null();
  }
  out.Key("outline");
  if (style.outline.has_value()) {
    out.Begin('{');
    out.Key("colour");
    out.String(RgbaText(style.outline->colour));
    out.Key("width");
    out.Double(style.outline->width);
    out.End('}');
  } else {
    out.Null();
  }
  out.Key("shadow");
  if (!style.shadows.empty() && !style.shadows.front().in_pixels) {
    out.Begin('{');
    out.Key("colour");
    out.String(RgbaText(style.shadows.front().colour));
    out.Key("x");
    out.Double(style.shadows.front().x);
    out.Key("y");
    out.Double(style.shadows.front().y);
    out.End('}');
  } else {
    out.Null();
  }
  out.Key("shadows");
  out.Begin('[');
  for (const text::CaptionShadow& shadow : style.shadows) {
    out.Begin('{');
    out.Key("colour");
    out.String(RgbaText(shadow.colour));
    out.Key("x");
    out.Double(shadow.x);
    out.Key("y");
    out.Double(shadow.y);
    out.Key("blur");
    out.Double(shadow.blur);
    if (shadow.in_pixels) {
      out.Key("unit");
      out.String("px");
    }
    if (shadow.opacity != 1.0) {
      out.Key("opacity");
      out.Double(shadow.opacity);
    }
    out.End('}');
  }
  out.End(']');
  out.Key("background");
  out.Begin('{');
  out.Key("colour");
  out.String(RgbaText(style.background));
  out.Key("padding");
  out.Double(style.background_padding);
  out.Key("radius");
  out.Double(style.background_radius);
  out.End('}');
  out.Key("window");
  out.String(RgbaText(style.window));
  out.Key("font_family");
  out.String(FontFamilyName(style.font_family));
  out.Key("font_size_scale");
  out.Double(style.font_size_scale);
  out.End('}');
}

void WritePreferences(ui::JsonWriter& out,
                      const penumbra::CaptionPreferences& preferences) {
  out.Begin('{');
  out.Key("enabled");
  if (preferences.enabled.has_value()) {
    out.Bool(*preferences.enabled);
  } else {
    out.Null();
  }
  out.Key("font_family");
  if (preferences.font_family.has_value()) {
    out.String(FontFamilyName(*preferences.font_family));
  } else {
    out.Null();
  }
  WriteNumber(out, "font_size_scale", preferences.font_size_scale);
  WriteColour(out, "text_color", preferences.text_color);
  WriteNumber(out, "text_opacity", preferences.text_opacity);
  WriteColour(out, "background_color", preferences.background_color);
  WriteNumber(out, "background_opacity", preferences.background_opacity);
  WriteColour(out, "window_color", preferences.window_color);
  WriteNumber(out, "window_opacity", preferences.window_opacity);
  out.Key("edge_style");
  if (preferences.edge_style.has_value()) {
    out.String(EdgeName(*preferences.edge_style));
  } else {
    out.Null();
  }
  out.Key("position_offset_percent");
  if (preferences.position_offset_percent.has_value()) {
    out.Int(*preferences.position_offset_percent);
  } else {
    out.Null();
  }
  out.End('}');
}

const char* EmphasisStyleName(player::TextEmphasisStyle style) {
  switch (style) {
    case player::TextEmphasisStyle::kNone:
      return "none";
    case player::TextEmphasisStyle::kAuto:
      return "auto";
    case player::TextEmphasisStyle::kFilled:
      return "filled";
    case player::TextEmphasisStyle::kOpen:
      return "open";
  }
  return "none";
}

const char* EmphasisSymbolName(player::TextEmphasisSymbol symbol) {
  switch (symbol) {
    case player::TextEmphasisSymbol::kCircle:
      return "circle";
    case player::TextEmphasisSymbol::kDot:
      return "dot";
    case player::TextEmphasisSymbol::kSesame:
      return "sesame";
  }
  return "circle";
}

const char* EmphasisPositionName(player::TextEmphasisPosition position) {
  switch (position) {
    case player::TextEmphasisPosition::kOutside:
      return "outside";
    case player::TextEmphasisPosition::kBefore:
      return "before";
    case player::TextEmphasisPosition::kAfter:
      return "after";
  }
  return "outside";
}

void WriteEmphasis(ui::JsonWriter& out, const player::TextEmphasis& emphasis) {
  if (emphasis.style == player::TextEmphasisStyle::kNone) {
    return;
  }
  out.Key("emphasis");
  out.Begin('{');
  out.Key("style");
  out.String(EmphasisStyleName(emphasis.style));
  out.Key("symbol");
  out.String(EmphasisSymbolName(emphasis.symbol));
  out.Key("position");
  out.String(EmphasisPositionName(emphasis.position));
  out.Key("colour");
  if (emphasis.has_color) {
    const std::uint32_t argb = emphasis.color_argb;
    out.String("#" + Hex(argb & 0xFFFFFFU, 6) + Hex(argb >> 24U, 2));
  } else {
    out.Null();
  }
  out.End('}');
}

void WriteRun(ui::JsonWriter& out, const player::StyledTextRun& run) {
  out.Begin('{');
  out.Key("text");
  out.String(run.text);
  out.Key("voice");
  out.String(run.voice);
  out.Key("language");
  out.String(run.language);
  out.Key("classes");
  out.Begin('[');
  for (const std::string& name : run.classes) {
    out.String(name);
  }
  out.End(']');
  out.Key("bold");
  out.Bool(run.bold);
  out.Key("italic");
  out.Bool(run.italic);
  out.Key("underline");
  out.Bool(run.underline);
  out.Key("font_family");
  if (run.font_family.empty()) {
    out.Null();
  } else {
    out.String(run.font_family);
  }
  out.Key("font_size");
  out.Double(std::isfinite(run.font_size) && run.font_size > 0 ? run.font_size
                                                               : 0.0);
  out.Key("colour");
  if (run.has_foreground_color) {
    const std::uint32_t argb = run.foreground_argb;
    out.String("#" + Hex(argb & 0xFFFFFFU, 6) + Hex(argb >> 24U, 2));
  } else {
    out.Null();
  }
  out.Key("background");
  if (run.has_background_color) {
    const std::uint32_t argb = run.background_argb;
    out.String("#" + Hex(argb & 0xFFFFFFU, 6) + Hex(argb >> 24U, 2));
  } else {
    out.Null();
  }
  WriteEmphasis(out, run.emphasis);
  out.End('}');
}

struct CollectedCue {
  std::size_t track = 0;
  player::TextCue cue;
};

void WriteCue(ui::JsonWriter& out, const CollectedCue& collected) {
  const player::TextCue& cue = collected.cue;
  const bool vertical = cue.vertical;
  const bool right_to_left = cue.right_to_left && !IsAss(cue);
  out.Begin('{');
  out.Key("track");
  out.Int(static_cast<std::int64_t>(collected.track));
  out.Key("id");
  out.String(std::to_string(cue.id));
  out.Key("start_us");
  out.Int(Micros(cue.start_time));
  out.Key("end_us");
  out.Int(Micros(cue.end_time));
  out.Key("region");
  if (cue.region.empty()) {
    out.Null();
  } else {
    out.String(cue.region);
  }
  out.Key("writing_mode");
  out.String(WritingModeName(cue));
  out.Key("direction");
  out.String(cue.right_to_left ? "rtl" : "ltr");
  out.Key("text_align");
  switch (AlignmentOf(cue.alignment, right_to_left)) {
    case Anchor::kStart:
      out.String("left");
      break;
    case Anchor::kCentre:
      out.String("centre");
      break;
    case Anchor::kEnd:
      out.String("right");
      break;
  }
  out.Key("placement");
  out.String(cue.ass_placement == player::AssCuePlacement::kPositioned
                 ? "fixed"
                 : "flow");
  const AxisPlacement inline_axis = InlineAxis(cue);
  const AxisPlacement block_axis = BlockAxis(cue);
  AxisPlacement horizontal = vertical ? block_axis : inline_axis;
  AxisPlacement vertical_axis = vertical ? inline_axis : block_axis;
  if (vertical) {
    horizontal.extent.reset();
  } else {
    vertical_axis.extent.reset();
  }
  out.Key("box");
  out.Begin('{');
  out.Key("horizontal");
  WriteAxis(out, horizontal);
  out.Key("vertical");
  WriteAxis(out, vertical_axis);
  out.End('}');
  out.Key("fade_in_us");
  out.Int(Micros(std::max(0.0, cue.fade_in_seconds)));
  out.Key("fade_out_us");
  out.Int(Micros(std::max(0.0, cue.fade_out_seconds)));
  out.Key("line_height");
  out.Double(std::isfinite(cue.line_height) && cue.line_height > 0
                 ? cue.line_height
                 : 0.0);
  out.Key("font_size_basis_height");
  out.Double(std::isfinite(cue.font_size_basis_height) &&
                     cue.font_size_basis_height > 0
                 ? cue.font_size_basis_height
                 : 0.0);
  out.Key("runs");
  out.Begin('[');
  for (const player::StyledTextRun& run : cue.runs) {
    WriteRun(out, run);
  }
  out.End(']');
  out.Key("ruby");
  if (cue.ruby_annotation.empty()) {
    out.Null();
  } else {
    out.String(cue.ruby_annotation);
  }
  if (std::isfinite(cue.shear_percent) && cue.shear_percent != 0.0) {
    out.Key("shear");
    out.Double(cue.shear_percent);
  }
  out.End('}');
}

bool HasRegionBackground(const player::TextCue& cue) {
  return cue.has_region_box && cue.has_region_background &&
         !cue.region.empty() && (cue.region_background_argb >> 24U) != 0U &&
         std::isfinite(cue.region_x_percent) &&
         std::isfinite(cue.region_y_percent) &&
         std::isfinite(cue.region_width_percent) &&
         std::isfinite(cue.region_height_percent);
}

void WriteRegionBackground(ui::JsonWriter& out, const CollectedCue& collected) {
  const player::TextCue& cue = collected.cue;
  const double x = Clamped(cue.region_x_percent, 0.0);
  const double y = Clamped(cue.region_y_percent, 0.0);
  out.Begin('{');
  out.Key("track");
  out.Int(static_cast<std::int64_t>(collected.track));
  out.Key("region");
  out.String(cue.region);
  out.Key("x");
  out.Double(x);
  out.Key("y");
  out.Double(y);
  out.Key("width");
  out.Double(
      std::min(Clamped(cue.region_width_percent, 0.0), kFullPercent - x));
  out.Key("height");
  out.Double(
      std::min(Clamped(cue.region_height_percent, 0.0), kFullPercent - y));
  out.Key("colour");
  const std::uint32_t argb = cue.region_background_argb;
  out.String("#" + Hex(argb & 0xFFFFFFU, 6) + Hex(argb >> 24U, 2));
  out.End('}');
}

void WriteRegionBackgrounds(ui::JsonWriter& out,
                            const std::vector<CollectedCue>& cues) {
  std::vector<const CollectedCue*> written;
  out.Begin('[');
  for (const CollectedCue& collected : cues) {
    if (!HasRegionBackground(collected.cue) ||
        std::ranges::any_of(written, [&](const CollectedCue* earlier) {
          return earlier->track == collected.track &&
                 earlier->cue.region == collected.cue.region;
        })) {
      continue;
    }
    written.push_back(&collected);
    WriteRegionBackground(out, collected);
  }
  out.End(']');
}

bool HasRegionFlow(const player::TextCue& cue) {
  return cue.region_mode != player::CueRegionMode::kPlaced &&
         cue.has_region_box && !cue.region.empty() && !IsAss(cue) &&
         std::isfinite(cue.region_x_percent) &&
         std::isfinite(cue.region_y_percent) &&
         std::isfinite(cue.region_width_percent) &&
         std::isfinite(cue.region_height_percent);
}

void WriteRegionFlow(ui::JsonWriter& out, const CollectedCue& collected) {
  const player::TextCue& cue = collected.cue;
  const double x = Clamped(cue.region_x_percent, 0.0);
  const double y = Clamped(cue.region_y_percent, 0.0);
  out.Begin('{');
  out.Key("track");
  out.Int(static_cast<std::int64_t>(collected.track));
  out.Key("region");
  out.String(cue.region);
  out.Key("x");
  out.Double(x);
  out.Key("y");
  out.Double(y);
  out.Key("width");
  out.Double(
      std::min(Clamped(cue.region_width_percent, 0.0), kFullPercent - x));
  out.Key("height");
  out.Double(
      std::min(Clamped(cue.region_height_percent, 0.0), kFullPercent - y));
  out.Key("scroll");
  out.Bool(cue.region_mode == player::CueRegionMode::kScrollUp);
  out.End('}');
}

void WriteRegionFlows(ui::JsonWriter& out,
                      const std::vector<CollectedCue>& cues) {
  std::vector<const CollectedCue*> written;
  out.Begin('[');
  for (const CollectedCue& collected : cues) {
    if (!HasRegionFlow(collected.cue) ||
        std::ranges::any_of(written, [&](const CollectedCue* earlier) {
          return earlier->track == collected.track &&
                 earlier->cue.region == collected.cue.region;
        })) {
      continue;
    }
    written.push_back(&collected);
    WriteRegionFlow(out, collected);
  }
  out.End(']');
}

struct Collected {
  std::size_t showing = 0;
  std::vector<CollectedCue> cues;
  std::vector<CaptionBitmap> bitmaps;
};

bool CarriesCaptions(const player::TextTrack& track) {
  return track.mode() == player::TextTrackMode::kShowing &&
         (track.kind() == player::TextTrackKind::kCaptions ||
          track.kind() == player::TextTrackKind::kSubtitles);
}

Collected Collect(player::Player& player, bool ass_enabled) {
  Collected collected;
  double now = 0;
  bool have_now = false;
  const player::TextTrackList& tracks = player.text_tracks();
  for (std::size_t index = 0; index < tracks.length(); ++index) {
    const std::shared_ptr<player::TextTrack> track = tracks.item(index);
    if (track == nullptr || !CarriesCaptions(*track)) {
      continue;
    }
    ++collected.showing;
    std::vector<player::TextCue> active = track->active_cues();
    for (player::TextCue& cue : active) {
      if (!ass_enabled &&
          cue.ass_placement != player::AssCuePlacement::kNotAss) {
        continue;
      }
      if (std::cmp_less(collected.cues.size(), kMaxCues)) {
        collected.cues.push_back({.track = index, .cue = std::move(cue)});
      }
    }
    if (!player::internal::TextTrackBudget::HoldsBitmaps(*track)) {
      continue;
    }
    if (!have_now) {
      now = player.current_time();
      have_now = true;
    }
    for (player::SharedBitmapCue& bitmap : track->ActiveBitmapCues(now)) {
      if (std::cmp_less(collected.bitmaps.size(), kMaxCues)) {
        collected.bitmaps.push_back({.track = index, .cue = std::move(bitmap)});
      }
    }
  }
  return collected;
}

penumbra::CaptionPreferences PlatformPreferences(player::Player& player) {
  const std::shared_ptr<penumbra::Port> port =
      player::internal::GetPort(player);
  if (port == nullptr) {
    return {};
  }
  const auto platform = port->GetCaptionPreferences();
  return platform.ok() ? *platform : penumbra::CaptionPreferences{};
}

std::string WriteDocument(const Collected& collected,
                          const settings::Snapshot& settings,
                          const penumbra::CaptionPreferences& preferences,
                          const text::CaptionAppearance& style,
                          std::uint64_t version) {
  ui::JsonWriter out(ui::JsonStyle::kCompact);
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(version));
  out.Key("showing");
  out.Int(static_cast<std::int64_t>(collected.showing));
  out.Key("safe_area");
  out.Begin('{');
  out.Key("inset_percent");
  out.Double((kFullPercent - static_cast<double>(settings.Get(
                                 settings::kTextLayoutSafeAreaPercent))) /
             2.0);
  out.End('}');
  out.Key("avoid_controls");
  out.Bool(settings.Get(settings::kTextLayoutAvoidControls));
  out.Key("preferences");
  WritePreferences(out, preferences);
  out.Key("style");
  WriteStyle(out, style);
  out.Key("cues");
  out.Begin('[');
  for (const CollectedCue& cue : collected.cues) {
    WriteCue(out, cue);
  }
  out.End(']');
  out.Key("region_backgrounds");
  WriteRegionBackgrounds(out, collected.cues);
  out.Key("region_flows");
  WriteRegionFlows(out, collected.cues);
  out.Key("bitmap_cues");
  out.Begin('[');
  for (const CaptionBitmap& entry : collected.bitmaps) {
    const player::BitmapCue& bitmap = *entry.cue;
    out.Begin('{');
    out.Key("id");
    out.String(std::to_string(bitmap.id));
    out.Key("track");
    out.Int(static_cast<std::int64_t>(entry.track));
    out.Key("start_us");
    out.Int(Micros(bitmap.start_time));
    out.Key("end_us");
    out.Int(Micros(bitmap.end_time));
    out.Key("width");
    out.Int(bitmap.width);
    out.Key("height");
    out.Int(bitmap.height);
    if (bitmap.root_aspect_ratio > 0 &&
        std::isfinite(bitmap.root_aspect_ratio)) {
      out.Key("root_aspect_ratio");
      out.Double(bitmap.root_aspect_ratio);
    }
    out.Key("region");
    if (bitmap.has_region) {
      out.Begin('{');
      out.Key("x");
      out.Double(Clamped(bitmap.region_x_percent, 0.0));
      out.Key("y");
      out.Double(Clamped(bitmap.region_y_percent, 0.0));
      out.Key("width");
      out.Double(Clamped(bitmap.region_width_percent, kFullPercent));
      out.Key("height");
      out.Double(Clamped(bitmap.region_height_percent, kFullPercent));
      out.End('}');
    } else {
      out.Null();
    }
    out.End('}');
  }
  out.End(']');
  out.End('}');
  return out.Take();
}

}

CaptionFrameProjector::CaptionFrameProjector(player::Player& player)
    : player_(&player),
      caption_styles_(std::make_unique<text::CaptionStyleStore>()) {}

CaptionFrameProjector::~CaptionFrameProjector() = default;

CaptionFrameInfo CaptionFrameProjector::Take() {
  const settings::Snapshot settings =
      player::internal::SettingsAccess::Snapshot(player_->settings());
  const Collected collected =
      Collect(*player_, settings.Get(settings::kTextAssEnabled));
  const penumbra::CaptionPreferences platform = PlatformPreferences(*player_);
  const penumbra::CaptionPreferences preferences =
      text::ResolveCaptionPreferences(settings, platform);
  const text::CaptionAppearance style = text::ResolveCaptionAppearance(
      settings, *caption_styles_, platform.defaults);
  std::string fingerprint =
      WriteDocument(collected, settings, preferences, style, 0);
  const bool changed = version_ == 0 || fingerprint != fingerprint_;
  if (changed) {
    ++version_;
    fingerprint_ = std::move(fingerprint);
    json_ = WriteDocument(collected, settings, preferences, style, version_);
    cue_count_ = collected.cues.size();
    showing_ = collected.showing;
  }
  bitmaps_ = collected.bitmaps;
  return {.version = version_,
          .changed = changed,
          .showing = showing_,
          .cue_count = cue_count_};
}

player::SharedBitmapCue CaptionFrameProjector::Bitmap(std::size_t track,
                                                      std::uint64_t id) const {
  for (const CaptionBitmap& entry : bitmaps_) {
    if (entry.track == track && entry.cue->id == id) {
      return entry.cue;
    }
  }
  return nullptr;
}

}
