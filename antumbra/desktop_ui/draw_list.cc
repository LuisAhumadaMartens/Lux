#include "lux/desktop_ui/draw_list.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/player/text_track.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {
namespace {

std::string Format(const Rect& rect) {
  return absl::StrCat("[", rect.x, " ", rect.y, " ", rect.width, " ",
                      rect.height, "]");
}

std::string Format(const Rgba& color) {
  return absl::StrCat("#", color.red, ",", color.green, ",", color.blue, ",",
                      color.alpha);
}

struct Describer {
  std::string operator()(const RoundedRectCommand& command) const {
    return absl::StrCat("rrect ", Format(command.rect), " r=", command.radius,
                        " fill=", Format(command.fill),
                        " border=", command.border_width, " ",
                        Format(command.border));
  }
  std::string operator()(const IconCommand& command) const {
    return absl::StrCat(
        "icon ", Format(command.rect), " id=", static_cast<int>(command.icon),
        " ", Format(command.color), command.shape == nullptr ? "" : " reshaped",
        command.shadow.has_value() ? " shadowed" : "");
  }
  std::string operator()(const GlyphCommand& command) const {
    return absl::StrCat("glyph ", command.glyph, " at ",
                        absl::StrCat(command.origin.x, ",", command.origin.y),
                        " size=", command.font_size, " ", Format(command.color),
                        command.style.bold ? " bold" : "",
                        command.style.italic ? " italic" : "",
                        command.style.sideways ? " sideways" : "");
  }
  std::string operator()(const ImageCommand& command) const {
    return absl::StrCat("image ", Format(command.rect), " ",
                        command.image == nullptr ? 0 : command.image->width,
                        "x",
                        command.image == nullptr ? 0 : command.image->height,
                        " opacity=", command.opacity);
  }
  std::string operator()(const GlassCommand& command) const {
    return absl::StrCat(
        "glass ", Format(command.rect),
        " blur=", command.blur_radius.value_or(command.filter.blur_percent),
        command.blur_radius.has_value() ? "px" : "%",
        " operations=", static_cast<int>(command.filter.operation_count),
        " tint=", Format(command.tint), " fallback=", Format(command.fallback),
        " opacity=", command.opacity,
        command.radius > 0 ? absl::StrCat(" radius=", command.radius) : "");
  }
  std::string operator()(const ShadeCommand& command) const {
    return absl::StrCat("shade ", Format(command.rect),
                        " middle=", command.middle_alpha,
                        " bottom=", command.bottom_alpha);
  }
  std::string operator()(const FadeCommand& command) const {
    return absl::StrCat(
        "fade ", Format(command.rect), " colour=", Format(command.colour),
        " right=", command.fade_right, " bottom=", command.fade_bottom);
  }
  std::string operator()(const HaloCommand& command) const {
    return absl::StrCat("halo ", Format(command.rect), " core=", command.core,
                        " colour=", Format(command.colour));
  }
  std::string operator()(const SoftShadowCommand& command) const {
    return absl::StrCat("shadow ", Format(command.rect),
                        " radius=", command.radius, " offset=", command.offset,
                        " sigma=", command.sigma, " alpha=", command.alpha);
  }
  std::string operator()(const CutBarCommand& command) const {
    return absl::StrCat(
        "cut bar ", Format(command.rect), " radius=", command.radius,
        " fill=", Format(command.fill), " cuts=", command.cuts.size(),
        " cut_radius=", command.cut_radius);
  }
  std::string operator()(const PushClipCommand& command) const {
    return absl::StrCat("clip ", Format(command.rect));
  }
  std::string operator()([[maybe_unused]] const PopClipCommand& command) const {
    return "unclip";
  }
  std::string operator()(const PushMotionCommand& command) const {
    const Affine& t = command.transform;
    return absl::StrCat("motion [", t.a, " ", t.b, " ", t.c, " ", t.d, " ", t.e,
                        " ", t.f, "] opacity=", command.opacity);
  }
  std::string operator()(
      [[maybe_unused]] const PopMotionCommand& command) const {
    return "unmotion";
  }
};

}

float ShadowTapAlpha(float alpha, const ShadowTap& tap) {
  return 1 - std::pow(1 - std::clamp(alpha, 0.0F, 1.0F), tap.weight);
}

DrawList::DrawList(CaptionFontAttachments attachments)
    : caption_fonts_(attachments != nullptr && !attachments->empty()
                         ? std::move(attachments)
                         : nullptr) {}

void DrawList::FillRoundedRect(const Rect& rect, float radius,
                               const Rgba& fill) {
  commands_.emplace_back(RoundedRectCommand{.rect = rect,
                                            .radius = radius,
                                            .fill = fill,
                                            .border_width = 0.0F,
                                            .border = Rgba{}});
}

void DrawList::StrokeRoundedRect(const Rect& rect, float radius, float width,
                                 const Rgba& border) {
  commands_.emplace_back(RoundedRectCommand{.rect = rect,
                                            .radius = radius,
                                            .fill = Rgba{},
                                            .border_width = width,
                                            .border = border});
}

void DrawList::FillAndStrokeRoundedRect(const Rect& rect, float radius,
                                        const Rgba& fill, float width,
                                        const Rgba& border) {
  commands_.emplace_back(RoundedRectCommand{.rect = rect,
                                            .radius = radius,
                                            .fill = fill,
                                            .border_width = width,
                                            .border = border});
}

void DrawList::DrawIcon(const Rect& rect, IconId icon, const Rgba& color,
                        const std::optional<IconShadow>& shadow) {
  commands_.emplace_back(IconCommand{.rect = rect,
                                     .icon = icon,
                                     .color = color,
                                     .shape = nullptr,
                                     .cells = {},
                                     .shadow = shadow});
}

void DrawList::DrawShape(const Rect& rect, IconId icon,
                         std::shared_ptr<const umbra::theme::SvgIcon> shape,
                         const Rgba& color, const ShapeCells& cells,
                         const std::optional<IconShadow>& shadow) {
  commands_.emplace_back(IconCommand{.rect = rect,
                                     .icon = icon,
                                     .color = color,
                                     .shape = std::move(shape),
                                     .cells = cells,
                                     .shadow = shadow});
}

void DrawList::PushMotion(const Affine& transform, float opacity) {
  commands_.emplace_back(
      PushMotionCommand{.transform = transform, .opacity = opacity});
}

void DrawList::PopMotion() { commands_.emplace_back(PopMotionCommand{}); }

void DrawList::DrawGlyph(std::uint32_t glyph, Point origin, float font_size,
                         const Rgba& color, std::size_t face_id,
                         GlyphStyle style) {
  commands_.emplace_back(GlyphCommand{.glyph = glyph,
                                      .origin = origin,
                                      .font_size = font_size,
                                      .color = color,
                                      .face_id = face_id,
                                      .style = style,
                                      .blur = 0});
}

void DrawList::DrawBlurredGlyph(std::uint32_t glyph, Point origin,
                                float font_size, const Rgba& color,
                                std::size_t face_id, float sigma,
                                GlyphStyle style) {
  commands_.emplace_back(GlyphCommand{.glyph = glyph,
                                      .origin = origin,
                                      .font_size = font_size,
                                      .color = color,
                                      .face_id = face_id,
                                      .style = style,
                                      .blur = sigma});
}

void DrawList::DrawGlyphShadow(std::uint32_t glyph, Point origin,
                               float font_size, const Rgba& color,
                               std::size_t face_id, float sigma) {
  for (const ShadowTap& tap : kShadowTaps) {
    Rgba tint = color;
    tint.alpha = ShadowTapAlpha(color.alpha, tap);
    DrawGlyph(glyph,
              Point{origin.x + (tap.x * sigma), origin.y + (tap.y * sigma)},
              font_size, tint, face_id);
  }
}

void DrawList::DrawImage(const Rect& rect,
                         std::shared_ptr<const umbra::player::BitmapCue> image,
                         float opacity) {
  commands_.emplace_back(ImageCommand{
      .rect = rect, .image = std::move(image), .opacity = opacity});
}

void DrawList::DrawGlass(const GlassCommand& glass) {
  commands_.emplace_back(glass);
}

void DrawList::DrawShade(const ShadeCommand& shade) {
  commands_.emplace_back(shade);
}

void DrawList::DrawFade(const FadeCommand& fade) {
  commands_.emplace_back(fade);
}

void DrawList::DrawHalo(const HaloCommand& halo) {
  commands_.emplace_back(halo);
}

void DrawList::DrawSoftShadow(const SoftShadowCommand& shadow) {
  commands_.emplace_back(shadow);
}

void DrawList::DrawCutBar(CutBarCommand bar) {
  commands_.emplace_back(std::move(bar));
}

void DrawList::PushClip(const Rect& rect) {
  commands_.emplace_back(PushClipCommand{rect});
}

void DrawList::MoveToBack(std::size_t first, std::size_t background) {
  std::ranges::rotate(
      commands_.begin() + static_cast<std::ptrdiff_t>(background),
      commands_.begin() + static_cast<std::ptrdiff_t>(first), commands_.end());
}

void DrawList::PopClip() { commands_.emplace_back(PopClipCommand{}); }

std::string DrawList::Describe() const {
  std::string text;
  for (const DrawCommand& command : commands_) {
    absl::StrAppend(&text, std::visit(Describer{}, command), "\n");
  }
  return text;
}

}
