#include <algorithm>
#include <cstddef>
#include <optional>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_list.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/menu_sheet.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

constexpr MenuPageMotion kStill{};

void PaintBlock(DrawList& list, const TextBlock& block, const Rgba& colour) {
  float x = block.origin.x;
  for (const ShapedGlyph& glyph : block.shaped.glyphs) {
    list.DrawGlyph(glyph.glyph,
                   Point{x + (glyph.x_offset * block.font_size),
                         block.origin.y - (glyph.y_offset * block.font_size)},
                   block.font_size, colour, glyph.face_id);
    x += glyph.x_advance * block.font_size;
  }
}

void PaintFade(DrawList& list, const Rect& panel, const Rgba& colour,
               float alpha) {
  const float fade_height =
      std::min(panel.height, static_cast<float>(kMenuFadeHeight));
  const float top = panel.Bottom() - fade_height;
  for (int pixel = 0; static_cast<float>(pixel) < fade_height; pixel += 2) {
    const auto offset = static_cast<float>(pixel);
    const float height = std::min(2.0F, fade_height - offset);
    const float fraction = (offset + (height / 2)) / fade_height;
    list.FillRoundedRect(
        Rect{panel.x, top + offset, panel.width, height}, 0,
        Scaled(colour, alpha * fraction * (1 - kMenuFadeMinimum)));
  }
}

void PaintTag(DrawList& list, const MenuTagLayout& tag, float scale,
              const Rgba& fill, const Rgba& ink) {
  list.FillRoundedRect(tag.box, kPanelTagCorner * scale, fill);
  PaintBlock(list, tag.text, ink);
}

Affine Shifted(float x, float y) { return Affine::Translation(x, y); }

void PaintLeading(DrawList& list, const MenuGlyph& leading,
                  const MenuPageMotion& motion, const Rgba& ink) {
  const float scale = motion.check_scale;
  const bool grows = scale != 1;
  if (grows) {
    const Point centre = leading.box.Centre();
    list.PushMotion(Affine{.a = scale,
                           .b = 0,
                           .c = 0,
                           .d = scale,
                           .e = centre.x * (1 - scale),
                           .f = centre.y * (1 - scale)},
                    motion.check_opacity);
  }
  list.DrawIcon(leading.box, leading.icon, ink);
  if (grows) {
    list.PopMotion();
  }
}

struct PanelPaint {
  const MenuPanelLook* look = nullptr;
  const Style* style = nullptr;
  const Interaction* interaction = nullptr;
  const MenuPageMotion* motion = nullptr;
  float alpha = 1;
};

struct GroupInk {
  Rgba text;
  bool marked = false;
};

Rgba ChoiceValueText(const MenuRowLayout& row, const Style& style,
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

const ButtonColours& RowButton(const Style& style, bool disabled, bool current,
                               bool hovered) {
  if (disabled) {
    return style.disabled;
  }
  if (current) {
    return style.focus;
  }
  if (hovered) {
    return style.hover;
  }
  return style.idle;
}

GroupInk PaintChoiceFill(DrawList& list, const MenuRowLayout& row,
                         const PanelPaint& paint, float corner, float rest,
                         bool hovered, bool current) {
  const Style& style = *paint.style;
  const float alpha =
      paint.alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const bool remote = paint.look->television;
  if (row.action) {
    const ButtonColours& button =
        RowButton(style, row.disabled, current, hovered);
    list.FillRoundedRect(row.hit, corner, Scaled(button.background, alpha));
    list.StrokeRoundedRect(row.hit, corner, 1,
                           Scaled(button.foreground, alpha));
    return {.text = button.foreground, .marked = true};
  }
  if (current && remote) {
    list.FillRoundedRect(row.hit, corner, Scaled(kPanelFocusFill, alpha));
    return {
        .text = row.disabled ? style.plugin_choice_disabled : kPanelFocusInk,
        .marked = true};
  }
  if (row.selected && !remote) {
    list.FillRoundedRect(row.hit, corner, Scaled(kPanelFocusFill, alpha));
    return {
        .text = row.disabled ? style.plugin_choice_disabled : kPanelFocusInk,
        .marked = true};
  }
  const float fill = row.selected ? kSegmentRemoteOpacity : rest;
  if (fill > 0) {
    list.FillRoundedRect(row.hit, corner,
                         Scaled(style.text_primary, alpha * fill));
  }
  return {
      .text = row.disabled ? style.plugin_choice_disabled : style.text_primary,
      .marked = false};
}

void PaintFocusRing(DrawList& list, const Rect& box, float corner,
                    const PanelPaint& paint) {
  list.StrokeRoundedRect(box.Inflated(kPanelRingOffset + kPanelRing),
                         corner + kPanelRingOffset + kPanelRing, kPanelRing,
                         Scaled(paint.style->focus_ring, paint.alpha));
}

void PaintBar(DrawList& list, const MenuRowLayout& row, const PanelPaint& paint,
              bool hovered, bool current) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const float alpha =
      paint.alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const bool focused = current && look.television;
  const float corner = kGroupBarCorner * look.scale;
  Rgba ink = style.text_primary;
  Rgba fill = Scaled(style.text_primary,
                     row.playing ? kGroupBarPlayingOpacity : kGroupBarOpacity);
  if (focused) {
    list.FillRoundedRect(row.hit, kGroupBarFocusCorner * look.scale,
                         Scaled(kPanelFocusFill, alpha));
    ink = kPanelFocusInk;
    fill = kPanelFocusInk;
  } else if (row.selected) {
    fill = look.television ? Scaled(style.text_primary, kGroupBarRemoteOpacity)
                           : style.played;
  } else if (hovered) {
    list.FillRoundedRect(row.hit, corner, Scaled(style.menu_hover, alpha));
  }
  if (row.bar.has_value()) {
    list.FillRoundedRect(*row.bar, corner, Scaled(fill, alpha));
  }
  PaintBlock(list, row.label, Scaled(ink, alpha));
  if (current && !look.television) {
    PaintFocusRing(list, row.hit, corner, paint);
  }
}

void PaintChoice(DrawList& list, const MenuRowLayout& row,
                 const PanelPaint& paint, bool hovered, bool current) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const float alpha =
      paint.alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const bool pill = row.shape == MenuRowShape::kPill;
  if (row.divider.has_value()) {
    list.FillRoundedRect(*row.divider, 0,
                         Scaled(style.text_primary, alpha * kPanelLineOpacity));
  }
  if (row.well.has_value()) {
    list.FillRoundedRect(*row.well, kSegmentCorner * look.scale,
                         Scaled(style.text_primary, alpha * kSegmentOpacity));
  }
  if (row.caption.has_value()) {
    PaintBlock(list, *row.caption,
               Scaled(style.text_primary, alpha * kSegmentLabelOpacity));
  }
  const float corner =
      pill ? row.hit.height / 2 : kSegmentChoiceCorner * look.scale;
  const GroupInk ink = PaintChoiceFill(
      list, row, paint, corner, pill ? kPillOpacity : 0.0F, hovered, current);
  if (hovered && !ink.marked) {
    list.FillRoundedRect(row.hit, corner, Scaled(style.menu_hover, alpha));
  }
  PaintBlock(list, row.label, Scaled(ink.text, alpha));
  if (row.value.has_value()) {
    Rgba value = style.text_primary;
    if (row.target &&
        row.target->answer == umbra::ui::MenuAnswerState::kCorrect) {
      value = style.plugin_choice_correct;
    } else if (row.target &&
               row.target->answer == umbra::ui::MenuAnswerState::kWrong) {
      value = style.plugin_choice_wrong;
    }
    if (row.disabled) {
      value = style.plugin_choice_disabled;
    }
    PaintBlock(list, *row.value, Scaled(value, alpha * kNowOpacity));
  }
  if (current && !look.television) {
    PaintFocusRing(list, row.hit, corner, paint);
  }
}

struct PanelRowColours {
  Rgba ink;
  float alpha = 1;
  float value_alpha = kPanelValueOpacity;
};

PanelRowColours PaintPanelRowSurface(DrawList& list, const MenuRowLayout& row,
                                     const PanelPaint& paint, bool hovered,
                                     bool current) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const float alpha =
      paint.alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const float corner = kPanelRowCorner * look.scale;
  Rgba ink = style.text_primary;
  float value_alpha = kPanelValueOpacity;
  if (row.action) {
    const ButtonColours& button =
        RowButton(style, row.disabled, current, hovered);
    list.FillRoundedRect(row.hit, corner, Scaled(button.background, alpha));
    list.StrokeRoundedRect(row.hit, corner, 1,
                           Scaled(button.foreground, alpha));
    ink = button.foreground;
  } else if (row.disabled) {
    ink = style.plugin_choice_disabled;
  }
  if (current && look.television && !row.action) {
    list.FillRoundedRect(row.hit, corner, Scaled(kPanelFocusFill, alpha));
    ink = kPanelFocusInk;
    value_alpha = kPanelFocusValueOpacity;
  } else if ((hovered || current) && !row.action) {
    list.FillRoundedRect(row.hit, corner, Scaled(style.menu_hover, alpha));
  }
  if (current && !look.television) {
    list.StrokeRoundedRect(row.hit.Inflated(kPanelRingOffset + kPanelRing),
                           corner + kPanelRingOffset + kPanelRing, kPanelRing,
                           Scaled(style.focus_ring, alpha));
  }
  return {.ink = ink, .alpha = alpha, .value_alpha = value_alpha};
}

void PaintPanelRowContent(DrawList& list, const MenuRowLayout& row,
                          const PanelPaint& paint, bool current,
                          const PanelRowColours& colours) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const Rgba& ink = colours.ink;
  const float alpha = colours.alpha;
  const float value_alpha = colours.value_alpha;
  if (row.divider.has_value()) {
    list.FillRoundedRect(*row.divider, 0,
                         Scaled(style.text_primary, alpha * kPanelLineOpacity));
  }
  if (row.leading.has_value()) {
    PaintLeading(list, *row.leading,
                 row.selected && !row.command ? *paint.motion : kStill,
                 Scaled(ink, alpha));
  }
  PaintBlock(list, row.label, Scaled(ink, alpha));
  if (row.value.has_value()) {
    PaintBlock(list, *row.value,
               Scaled(ChoiceValueText(row, style, ink), alpha * value_alpha));
  }
  if (row.tag.has_value()) {
    float tag_alpha = alpha;
    if (row.trailing.has_value()) {
      tag_alpha *= value_alpha;
    }
    const float fill =
        current && look.television ? kPanelFocusTagOpacity : kPanelTagOpacity;
    PaintTag(list, *row.tag, look.scale, Scaled(ink, tag_alpha * fill),
             Scaled(ink, tag_alpha));
  }
  if (row.trailing.has_value()) {
    list.DrawIcon(row.trailing->box, row.trailing->icon,
                  Scaled(ink, alpha * value_alpha));
  }
}

void PaintPanelRow(DrawList& list, const MenuRowLayout& row,
                   const PanelPaint& paint, bool hovered, bool current) {
  if (row.shape == MenuRowShape::kBar) {
    PaintBar(list, row, paint, hovered, current);
    return;
  }
  if (row.shape != MenuRowShape::kRow) {
    PaintChoice(list, row, paint, hovered, current);
    return;
  }
  const PanelRowColours colours =
      PaintPanelRowSurface(list, row, paint, hovered, current);
  PaintPanelRowContent(list, row, paint, current, colours);
}

void PaintPage(DrawList& list, const MenuLayout& menu,
               const PanelPaint& paint) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const Interaction& interaction = *paint.interaction;
  const float alpha = paint.alpha;
  if (menu.title) {
    PaintBlock(list, *menu.title, Scaled(style.text_primary, alpha));
  }
  for (const MenuText& text : menu.texts) {
    PaintBlock(
        list, text.text,
        Scaled(text.emphasis ? style.plugin_result : style.text_secondary,
               alpha * text.alpha));
  }
  const bool hovering = interaction.menu_row.has_value();
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    const bool cut = !row.header &&
                     (row.shape != MenuRowShape::kRow ||
                      row.label.origin.y - row.label.font_size < look.list_top);
    if (cut) {
      const float reach = kGroupBarReach * look.scale;
      const bool resting_bar = row.shape == MenuRowShape::kBar &&
                               row.bar.has_value() &&
                               row.bar->y >= look.list_top - reach;
      const float top = resting_bar ? look.list_top - reach : look.list_top;
      list.PushClip(
          Rect{menu.panel.x, top, menu.panel.width, menu.panel.Bottom() - top});
    }
    PaintPanelRow(list, row, paint, hovering && *interaction.menu_row == index,
                  !hovering && row.highlighted &&
                      (look.television || interaction.keyboard));
    if (cut) {
      list.PopClip();
    }
  }
}

void PaintPanel(DrawList& list, const MenuLayout& menu,
                const PanelPaint& paint) {
  const MenuPanelLook& look = *paint.look;
  const Style& style = *paint.style;
  const Interaction& interaction = *paint.interaction;
  const MenuPageMotion& motion = *paint.motion;
  const float alpha = paint.alpha;
  Rect panel = menu.panel;
  if (motion.height.has_value()) {
    panel.y = panel.Bottom() - *motion.height;
    panel.height = *motion.height;
  }
  if (!menu.full_player) {
    list.DrawSoftShadow(
        SoftShadowCommand{.rect = panel,
                          .radius = look.corner,
                          .offset = kPanelShadowOffset * look.scale,
                          .sigma = kPanelShadowSigma * look.scale,
                          .alpha = kPanelShadowOpacity * alpha});
  }
  list.FillRoundedRect(panel, look.corner, Scaled(style.overlay, alpha));
  if (look.opacity > 0) {
    list.FillRoundedRect(panel, look.corner,
                         Scaled(style.overlay, alpha * look.opacity));
  }
  list.PushClip(panel);
  const float lift = panel.y - menu.panel.y;
  if (motion.past != nullptr && motion.past->look.has_value()) {
    Interaction calm = interaction;
    calm.menu_row.reset();
    list.PushMotion(Shifted(motion.past_shift, panel.y - motion.past->panel.y),
                    motion.past_opacity);
    PaintPage(list, *motion.past,
              PanelPaint{.look = &*motion.past->look,
                         .style = &style,
                         .interaction = &calm,
                         .motion = &kStill,
                         .alpha = alpha});
    list.PopMotion();
  }
  const bool moving = motion.shift != 0 || lift != 0 || motion.opacity != 1;
  if (moving) {
    list.PushMotion(Shifted(motion.shift, lift), motion.opacity);
  }
  PaintPage(list, menu, paint);
  if (moving) {
    list.PopMotion();
  }
  if (menu.more_below) {
    PaintFade(list, panel, style.overlay, alpha);
  }
  if (menu.close && menu.close->icon) {
    Rect close = *menu.close->icon;
    close.y += lift;
    list.DrawIcon(close, IconId::kClose, Scaled(style.text_primary, alpha));
  }
  list.PopClip();
}

void PaintBuiltInRow(DrawList& list, const MenuRowLayout& row,
                     const Style& style, float alpha, bool hovered,
                     bool highlighted) {
  const Rect inner = row.hit.Inflated(-style.tight);
  if (hovered) {
    list.FillRoundedRect(inner, style.button_radius,
                         Scaled(style.hover.background, alpha));
  } else if (highlighted) {
    list.FillRoundedRect(inner, style.button_radius,
                         Scaled(style.focus.background, alpha));
    list.StrokeRoundedRect(inner, style.button_radius, style.tight / 2,
                           Scaled(style.focus_ring, alpha));
  }
  if (row.check.has_value()) {
    list.DrawIcon(*row.check, IconId::kDot, Scaled(style.accent, alpha));
  }
  const float row_alpha =
      alpha * (row.disabled ? style.disabled_opacity : 1.0F);
  const ButtonColours& button =
      RowButton(style, row.disabled, highlighted, hovered);
  Rgba row_ink = style.text_primary;
  if (row.action) {
    row_ink = button.foreground;
  } else if (row.selected) {
    row_ink = style.accent;
  } else if (hovered) {
    row_ink = style.hover.foreground;
  }
  const Rgba label_ink =
      row.action || !row.disabled ? row_ink : style.plugin_choice_disabled;
  const Rgba text = Scaled(label_ink, row_alpha);
  if (row.action) {
    list.FillRoundedRect(inner, style.button_radius,
                         Scaled(button.background, row_alpha));
    list.StrokeRoundedRect(inner, style.button_radius, style.tight / 2,
                           Scaled(button.foreground, row_alpha));
  }
  PaintBlock(list, row.label, text);
  if (row.value.has_value()) {
    PaintBlock(
        list, *row.value,
        Scaled(ChoiceValueText(row, style, style.text_secondary), row_alpha));
  }
  if (row.marker.has_value()) {
    PaintBlock(list, *row.marker, Scaled(style.text_secondary, alpha));
  }
}

void PaintBuiltInMenu(DrawList& list, const MenuLayout& menu,
                      const Style& style, const Interaction& interaction,
                      float alpha) {
  if (menu.full_player) {
    list.FillRoundedRect(menu.panel, 0, Scaled(style.elevated, alpha));
  } else {
    list.FillAndStrokeRoundedRect(menu.panel, style.radius_large,
                                  Scaled(style.elevated, alpha), 1,
                                  Scaled(style.border, alpha));
  }
  list.PushClip(menu.panel);
  if (menu.title) {
    PaintBlock(list, *menu.title, Scaled(style.text_primary, alpha));
  }
  for (const MenuText& text : menu.texts) {
    PaintBlock(
        list, text.text,
        Scaled(text.emphasis ? style.plugin_result : style.text_secondary,
               alpha * text.alpha));
  }
  const bool hovering = interaction.menu_row.has_value();
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    const bool hovered = hovering && *interaction.menu_row == index;
    const bool highlighted = !hovering && row.highlighted;
    PaintBuiltInRow(list, row, style, alpha, hovered, highlighted);
  }
  if (menu.more_below) {
    PaintFade(list, menu.panel, style.elevated, alpha);
  }
  if (menu.close) {
    PaintBlock(list, menu.close->glyph, Scaled(style.text_primary, alpha));
  }
  list.PopClip();
}

}

void PaintMenu(DrawList& list, const MenuLayout& menu, const Style& style,
               const Interaction& interaction, float alpha,
               const MenuPageMotion& motion, bool glass) {
  if (IsSheetMenu(menu)) {
    PaintSheetMenu(list, menu, style, interaction, alpha, motion, glass);
    return;
  }
  if (menu.look.has_value() && menu.look->kind == MenuLookKind::kList) {
    PaintListMenu(list, menu, style, interaction, alpha, motion);
    return;
  }
  if (menu.look.has_value()) {
    PaintPanel(list, menu,
               PanelPaint{.look = &*menu.look,
                          .style = &style,
                          .interaction = &interaction,
                          .motion = &motion,
                          .alpha = alpha});
    return;
  }
  PaintBuiltInMenu(list, menu, style, interaction, alpha);
}

}
