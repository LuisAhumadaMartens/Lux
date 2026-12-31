#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/up_next.h"
#include "lux/desktop_ui/up_next_style.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;

constexpr float kRingViewBox = 48;
constexpr float kRingViewRadius = 21;
constexpr float kRingViewStroke = 4;
constexpr std::size_t kRingSegments = 64;
constexpr float kLabelOpacity = 0.68F;
constexpr float kDurationOpacity = 0.72F;

Rgba Faded(Rgba colour, float alpha) {
  colour.alpha *= alpha;
  return colour;
}

void PaintLine(DrawList& list, const TextBlock& block, const Rgba& colour,
               bool bold) {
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

void PaintProgressRing(DrawList& list, Point centre, float progress) {
  const float scale = kUpNextRing / kRingViewBox;
  const float radius = kRingViewRadius * scale;
  const float stroke = kRingViewStroke * scale;
  const float outer = radius + (stroke / 2);
  list.StrokeRoundedRect(
      Rect{centre.x - outer, centre.y - outer, 2 * outer, 2 * outer}, outer,
      stroke, kUpNextRingTrackColour);
  const float swept = std::clamp(progress, 0.0F, 1.0F);
  constexpr float kTurn = 2 * std::numbers::pi_v<float>;
  constexpr float kStep = kTurn / static_cast<float>(kRingSegments);
  const float end = swept * kTurn;
  for (std::size_t index = 0; index < kRingSegments; ++index) {
    const float from = kStep * static_cast<float>(index);
    if (from >= end) {
      break;
    }
    const float span = std::min(kStep, end - from);
    const float angle = from + (span / 2) - (kTurn / 4);
    const float length = (span * radius) + stroke;
    const Point middle{centre.x + (radius * std::cos(angle)),
                       centre.y + (radius * std::sin(angle))};
    const float turn = angle + (kTurn / 4);
    const float cosine = std::cos(turn);
    const float sine = std::sin(turn);
    list.PushMotion(
        Affine{.a = cosine,
               .b = sine,
               .c = -sine,
               .d = cosine,
               .e = middle.x - ((cosine * middle.x) - (sine * middle.y)),
               .f = middle.y - ((sine * middle.x) + (cosine * middle.y))},
        1.0F);
    list.FillRoundedRect(
        Rect{middle.x - (length / 2), middle.y - (stroke / 2), length, stroke},
        stroke / 2, kUpNextPrimaryColour);
    list.PopMotion();
  }
}

void PaintArt(DrawList& list, const UpNextLayout& card,
              const UpNextPaint& paint) {
  list.FillRoundedRect(card.art, kUpNextArtRadius, kUpNextArtColour);
  if (card.poster != nullptr) {
    list.DrawImage(card.art, card.poster);
  }
  list.FillRoundedRect(card.art, kUpNextArtRadius, kUpNextRingShadeColour);
  const Point centre = card.art.Centre();
  if (paint.counting) {
    PaintProgressRing(list, centre, paint.progress);
  }
  list.DrawIcon(
      Rect{centre.x - (kUpNextRingIcon / 2), centre.y - (kUpNextRingIcon / 2),
           kUpNextRingIcon, kUpNextRingIcon},
      IconId::kPlay, kUpNextPrimaryColour);
}

void PaintButtons(DrawList& list, const Layout& layout, const Style& style,
                  const UpNextPaint& paint) {
  for (const ControlLayout& control : layout.controls) {
    const bool play = control.id == ControlId::kUpNextPlay;
    if ((!play && control.id != ControlId::kUpNextCancel) || !control.label) {
      continue;
    }
    const float radius = std::min(kUpNextButtonRadius, control.hit.height / 2);
    list.FillRoundedRect(control.hit, radius,
                         play ? kUpNextPrimaryColour : kUpNextButtonColour);
    PaintLine(list, *control.label,
              play ? kUpNextOnPrimaryColour : kUpNextForegroundColour, false);
    if (paint.focus == control.id) {
      const float gap = style.tight / 2;
      list.StrokeRoundedRect(control.hit.Inflated(gap * 2), radius + (gap * 2),
                             gap, style.focus_ring);
    }
  }
}

}

void PaintEnding(DrawList& list, const Layout& layout, const Style& style,
                 const UpNextPaint& paint) {
  const float entered = std::clamp(paint.entered, 0.0F, 1.0F);
  if (layout.live_ended) {
    list.PushMotion(
        Affine::Translation(0, (1 - entered) * kUpNextNoticeEnterRise),
        entered);
    for (const TextBlock& line : layout.live_ended->lines) {
      PaintLine(list, line, kUpNextForegroundColour, false);
    }
    list.PopMotion();
  }
  if (!layout.up_next) {
    return;
  }
  const UpNextLayout& card = *layout.up_next;
  list.PushMotion(Affine::Translation((1 - entered) * kUpNextEnterSlide, 0),
                  entered);
  if (card.panel) {
    list.DrawSoftShadow(SoftShadowCommand{.rect = card.card,
                                          .radius = kUpNextRadius,
                                          .offset = kUpNextShadowY,
                                          .sigma = kUpNextShadowBlur / 2,
                                          .alpha = kUpNextShadowColour.alpha});
    list.FillRoundedRect(card.card, kUpNextRadius, kUpNextSurfaceColour);
    PaintArt(list, card, paint);
  }
  if (card.label) {
    PaintLine(list, *card.label, Faded(kUpNextForegroundColour, kLabelOpacity),
              false);
  }
  PaintLine(list, card.title, kUpNextForegroundColour, true);
  if (card.duration) {
    PaintLine(list, *card.duration,
              Faded(kUpNextForegroundColour, kDurationOpacity), false);
  }
  PaintButtons(list, layout, style, paint);
  list.PopMotion();
}

}
