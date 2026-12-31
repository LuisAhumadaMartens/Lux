#include <algorithm>
#include <cstddef>
#include <optional>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"

namespace lux::desktop_ui {
namespace {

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

void PaintPanelRow(DrawList& list, const MenuRowLayout& row,
                   const MenuPanelLook& look, const Style& style, bool hovered,
                   bool current, float alpha) {
  const float corner = kPanelRowCorner * look.scale;
  Rgba ink = style.text_primary;
  float value_alpha = kPanelValueOpacity;
  if (current && look.television) {
    list.FillRoundedRect(row.hit, corner, Scaled(kPanelFocusFill, alpha));
    ink = kPanelFocusInk;
    value_alpha = kPanelFocusValueOpacity;
  } else if (hovered || current) {
    list.FillRoundedRect(row.hit, corner, Scaled(style.menu_hover, alpha));
  }
  if (current && !look.television) {
    list.StrokeRoundedRect(row.hit.Inflated(kPanelRingOffset + kPanelRing),
                           corner + kPanelRingOffset + kPanelRing, kPanelRing,
                           Scaled(style.focus_ring, alpha));
  }
  if (row.divider.has_value()) {
    list.FillRoundedRect(*row.divider, 0,
                         Scaled(style.text_primary, alpha * kPanelLineOpacity));
  }
  if (row.leading.has_value()) {
    list.DrawIcon(row.leading->box, row.leading->icon, Scaled(ink, alpha));
  }
  PaintBlock(list, row.label, Scaled(ink, alpha));
  if (row.value.has_value()) {
    PaintBlock(list, *row.value, Scaled(ink, alpha * value_alpha));
  }
  if (row.tag.has_value()) {
    const float tag_alpha =
        row.trailing.has_value() ? alpha * value_alpha : alpha;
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

void PaintPanel(DrawList& list, const MenuLayout& menu,
                const MenuPanelLook& look, const Style& style,
                const Interaction& interaction, float alpha) {
  if (!menu.full_player) {
    list.DrawSoftShadow(
        SoftShadowCommand{.rect = menu.panel,
                          .radius = look.corner,
                          .offset = kPanelShadowOffset * look.scale,
                          .sigma = kPanelShadowSigma * look.scale,
                          .alpha = kPanelShadowOpacity * alpha});
  }
  list.FillRoundedRect(menu.panel, look.corner, Scaled(style.overlay, alpha));
  if (look.opacity > 0) {
    list.FillRoundedRect(menu.panel, look.corner,
                         Scaled(style.overlay, alpha * look.opacity));
  }
  list.PushClip(menu.panel);
  if (menu.title) {
    PaintBlock(list, *menu.title, Scaled(style.text_primary, alpha));
  }
  const bool hovering = interaction.menu_row.has_value();
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    const bool cut =
        row.label.origin.y - row.label.font_size < look.list_top && !row.header;
    if (cut) {
      list.PushClip(Rect{menu.panel.x, look.list_top, menu.panel.width,
                         menu.panel.Bottom() - look.list_top});
    }
    PaintPanelRow(list, row, look, style,
                  hovering && *interaction.menu_row == index,
                  !hovering && row.highlighted &&
                      (look.television || interaction.keyboard),
                  alpha);
    if (cut) {
      list.PopClip();
    }
  }
  if (menu.more_below) {
    PaintFade(list, menu.panel, style.overlay, alpha);
  }
  if (menu.close && menu.close->icon) {
    list.DrawIcon(*menu.close->icon, IconId::kClose,
                  Scaled(style.text_primary, alpha));
  }
  list.PopClip();
}

}

void PaintMenu(DrawList& list, const MenuLayout& menu, const Style& style,
               const Interaction& interaction, float alpha) {
  if (menu.look.has_value()) {
    PaintPanel(list, menu, *menu.look, style, interaction, alpha);
    return;
  }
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
  const bool hovering = interaction.menu_row.has_value();
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    const MenuRowLayout& row = menu.rows[index];
    const bool hovered = hovering && *interaction.menu_row == index;
    const bool highlighted = !hovering && row.highlighted;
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
    const Rgba text = row.selected ? Scaled(style.accent, alpha)
                                   : Scaled(hovered ? style.hover.foreground
                                                    : style.text_primary,
                                            alpha);
    PaintBlock(list, row.label, text);
    if (row.value.has_value()) {
      PaintBlock(list, *row.value, Scaled(style.text_secondary, alpha));
    }
    if (row.marker.has_value()) {
      PaintBlock(list, *row.marker, Scaled(style.text_secondary, alpha));
    }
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
