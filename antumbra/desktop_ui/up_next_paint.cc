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
#include "penumbra/interface/port_types.h"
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
constexpr float kListScrimStrips = 48;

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

void PaintProgressRing(DrawList& list, Point centre, float size,
                       float progress) {
  const float scale = size / kRingViewBox;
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
    PaintProgressRing(list, centre, card.ring, paint.progress);
  }
  list.DrawIcon(
      Rect{centre.x - (card.ring_icon / 2), centre.y - (card.ring_icon / 2),
           card.ring_icon, card.ring_icon},
      IconId::kPlay, kUpNextPrimaryColour);
}

void PaintListScrim(DrawList& list, const UpNextLayout& card, bool rtl) {
  const float strip = card.card.width / kListScrimStrips;
  float start = 0;
  for (int index = 1; start < card.card.width; ++index) {
    const float end = std::min(card.card.width,
                               std::round(strip * static_cast<float>(index)));
    if (end <= start) {
      continue;
    }
    const float middle = (start + end) / (2 * card.card.width);
    const float from_edge = rtl ? middle : 1 - middle;
    const float fade = std::clamp(
        (from_edge - kUpNextListScrimStop) / (1 - kUpNextListScrimStop), 0.0F,
        1.0F);
    Rgba colour = kUpNextListScrimColour;
    colour.alpha += (kUpNextListScrimEndColour.alpha - colour.alpha) * fade;
    list.FillRoundedRect(
        Rect{card.card.x + start, card.card.y, end - start, card.card.height},
        0, colour);
    start = end;
  }
}

void PaintSheet(DrawList& list, const UpNextLayout& card, bool glass) {
  if (glass) {
    penumbra::VideoFilterStack filter;
    filter.operation_count = 1;
    filter.operations[0] = penumbra::VideoFilterOperation{
        .kind = penumbra::VideoFilterKind::kSaturate,
        .amount = kUpNextSheetSaturation,
        .colour = {}};
    list.DrawGlass(GlassCommand{.rect = card.card,
                                .filter = filter,
                                .blur_radius = kUpNextSheetBlur,
                                .tint = kUpNextSheetSurfaceColour,
                                .fallback = kUpNextSheetSurfaceColour,
                                .opacity = 1.0F,
                                .radius = card.radius});
  } else {
    list.FillRoundedRect(card.card, card.radius, kUpNextSheetSurfaceColour);
  }
  list.StrokeRoundedRect(card.card, card.radius, kUpNextSheetBorderWidth,
                         kUpNextSheetBorderColour);
}

void PaintShadow(DrawList& list, const UpNextLayout& card) {
  list.DrawSoftShadow(SoftShadowCommand{.rect = card.card,
                                        .radius = card.radius,
                                        .offset = kUpNextShadowY,
                                        .sigma = kUpNextShadowBlur / 2,
                                        .alpha = kUpNextShadowColour.alpha});
}

void PaintSurface(DrawList& list, const UpNextLayout& card,
                  const UpNextPaint& paint) {
  switch (card.style) {
    case CardStyle::kPanel:
      PaintShadow(list, card);
      list.FillRoundedRect(card.card, card.radius, kUpNextSurfaceColour);
      return;
    case CardStyle::kSheet:
      PaintShadow(list, card);
      PaintSheet(list, card, paint.glass);
      return;
    case CardStyle::kDrawer:
      list.FillRoundedRect(
          card.card, card.radius,
          card.full_height ? kUpNextDrawerSurfaceColour : kUpNextSurfaceColour);
      return;
    case CardStyle::kList:
      break;
  }
  if (card.full_height) {
    PaintListScrim(list, card, card.rtl);
    return;
  }
  list.FillRoundedRect(card.card, card.radius, kUpNextSurfaceColour);
}

void PaintFocusedPill(DrawList& list, const Rect& pill, float radius,
                      const TextBlock& label, bool bold) {
  const Point centre = pill.Centre();
  list.PushMotion(Affine{.a = kUpNextFocusScale,
                         .b = 0,
                         .c = 0,
                         .d = kUpNextFocusScale,
                         .e = centre.x * (1 - kUpNextFocusScale),
                         .f = centre.y * (1 - kUpNextFocusScale)},
                  1.0F);
  list.DrawSoftShadow(
      SoftShadowCommand{.rect = pill,
                        .radius = radius,
                        .offset = kUpNextFocusShadowY,
                        .sigma = kUpNextFocusShadowBlur / 2,
                        .alpha = kUpNextFocusShadowColour.alpha});
  list.FillRoundedRect(pill, radius, kUpNextPrimaryColour);
  PaintLine(list, label, kUpNextOnPrimaryColour, bold);
  list.PopMotion();
}

void PaintPill(DrawList& list, const Rect& pill, float radius,
               const TextBlock& label, bool play, bool television) {
  const bool solid = play && !television;
  Rgba fill = solid ? kUpNextPrimaryColour : kUpNextButtonColour;
  if (play && television) {
    fill = kUpNextTelevisionPrimaryColour;
  }
  list.FillRoundedRect(pill, radius, fill);
  PaintLine(list, label,
            solid ? kUpNextOnPrimaryColour : kUpNextForegroundColour, false);
}

void PaintButtons(DrawList& list, const Layout& layout,
                  const UpNextLayout& card, const Style& style,
                  const UpNextPaint& paint) {
  for (const ControlLayout& control : layout.controls) {
    const bool play = control.id == ControlId::kUpNextPlay;
    if ((!play && control.id != ControlId::kUpNextCancel) || !control.label) {
      continue;
    }
    const float radius = std::min(kUpNextButtonRadius, control.hit.height / 2);
    const bool focused = paint.focus == control.id;
    if (focused && paint.fill_focus && !paint.television && card.text_buttons) {
      list.FillRoundedRect(control.hit.Inflated(7), 7, kUpNextPrimaryColour);
      PaintLine(list, *control.label, kUpNextOnPrimaryColour, play);
      continue;
    }
    if (focused && (paint.fill_focus || paint.television)) {
      PaintFocusedPill(list, control.hit, radius, *control.label,
                       play && card.text_buttons);
      continue;
    }
    if (card.text_buttons) {
      PaintLine(
          list, *control.label,
          Faded(kUpNextForegroundColour, play ? 1.0F : kUpNextListOtherOpacity),
          play);
    } else {
      PaintPill(list, control.hit, radius, *control.label, play,
                paint.television || (paint.fill_focus && paint.focus &&
                                     paint.focus != ControlId::kUpNextPlay));
    }
    if (focused) {
      const float gap = style.tight / 2;
      list.StrokeRoundedRect(control.hit.Inflated(gap * 2), radius + (gap * 2),
                             gap, style.focus_ring);
    }
  }
}

}

void PaintUpNextCard(DrawList& list, const Layout& layout, const Style& style,
                     const UpNextPaint& paint) {
  const float entered = std::clamp(paint.entered, 0.0F, 1.0F);
  if (!layout.up_next) {
    return;
  }
  const UpNextLayout& card = *layout.up_next;
  list.PushMotion(Affine::Translation((1 - entered) * kUpNextEnterSlide, 0),
                  entered);
  if (card.panel) {
    PaintSurface(list, card, paint);
  }
  if (!card.art.Empty()) {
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
  PaintButtons(list, layout, card, style, paint);
  list.PopMotion();
}

}
