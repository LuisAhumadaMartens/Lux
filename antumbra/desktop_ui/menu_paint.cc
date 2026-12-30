#include <algorithm>
#include <cstddef>
#include <optional>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/generated/player_widths.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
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

}

void PaintMenu(DrawList& list, const MenuLayout& menu, const Style& style,
               const Interaction& interaction, float alpha) {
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
    const float fade_height =
        std::min(menu.panel.height, static_cast<float>(kMenuFadeHeight));
    const float top = menu.panel.Bottom() - fade_height;
    for (int pixel = 0; static_cast<float>(pixel) < fade_height; pixel += 2) {
      const auto offset = static_cast<float>(pixel);
      const float height = std::min(2.0F, fade_height - offset);
      const float fraction = (offset + (height / 2)) / fade_height;
      list.FillRoundedRect(
          Rect{menu.panel.x, top + offset, menu.panel.width, height}, 0,
          Scaled(style.elevated, alpha * fraction * (1 - kMenuFadeMinimum)));
    }
  }
  if (menu.close) {
    PaintBlock(list, menu.close->glyph, Scaled(style.text_primary, alpha));
  }
  list.PopClip();
}

}
