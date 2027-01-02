#ifndef LUX_DESKTOP_UI_DRAW_LIST_H_
#define LUX_DESKTOP_UI_DRAW_LIST_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "penumbra/interface/port_types.h"
#include "umbra/player/text_track.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {

struct RoundedRectCommand {
  Rect rect;
  float radius = 0;
  Rgba fill;
  float border_width = 0;
  Rgba border;
  friend bool operator==(const RoundedRectCommand&,
                         const RoundedRectCommand&) = default;
};

struct ShapeCells {
  std::size_t needed = 0;
  bool stands_in = false;
  friend bool operator==(const ShapeCells&, const ShapeCells&) = default;
};

struct ShadowTap {
  float x = 0;
  float y = 0;
  float weight = 0;
};

inline constexpr auto kShadowTaps = std::to_array<ShadowTap>({
    {.x = 0, .y = 0, .weight = 36.0F / 220},
    {.x = -1, .y = 0, .weight = 24.0F / 220},
    {.x = 1, .y = 0, .weight = 24.0F / 220},
    {.x = 0, .y = -1, .weight = 24.0F / 220},
    {.x = 0, .y = 1, .weight = 24.0F / 220},
    {.x = -1, .y = -1, .weight = 16.0F / 220},
    {.x = 1, .y = -1, .weight = 16.0F / 220},
    {.x = -1, .y = 1, .weight = 16.0F / 220},
    {.x = 1, .y = 1, .weight = 16.0F / 220},
    {.x = -2, .y = 0, .weight = 6.0F / 220},
    {.x = 2, .y = 0, .weight = 6.0F / 220},
    {.x = 0, .y = -2, .weight = 6.0F / 220},
    {.x = 0, .y = 2, .weight = 6.0F / 220},
});

[[nodiscard]] float ShadowTapAlpha(float alpha, const ShadowTap& tap);

struct IconShadow {
  float offset = 0;
  float sigma = 0;
  float alpha = 0;
  friend bool operator==(const IconShadow&, const IconShadow&) = default;
};

struct IconCommand {
  Rect rect;
  IconId icon = IconId::kDot;
  Rgba color;
  std::shared_ptr<const umbra::theme::SvgIcon> shape;
  ShapeCells cells;
  std::optional<IconShadow> shadow;
  friend bool operator==(const IconCommand&, const IconCommand&) = default;
};

struct GlyphCommand {
  std::uint32_t glyph = 0;
  Point origin;
  float font_size = 0;
  Rgba color;
  std::size_t face_id = 0;
  GlyphStyle style;
  float blur = 0;
  friend bool operator==(const GlyphCommand&, const GlyphCommand&) = default;
};

struct ImageCommand {
  Rect rect;
  std::shared_ptr<const umbra::player::BitmapCue> image;
  float opacity = 1.0F;
  friend bool operator==(const ImageCommand&, const ImageCommand&) = default;
};

struct GlassCommand {
  Rect rect;
  penumbra::VideoFilterStack filter;
  std::optional<float> blur_radius;
  Rgba tint;
  Rgba fallback;
  float opacity = 1.0F;
  float radius = 0;
  friend bool operator==(const GlassCommand&, const GlassCommand&) = default;
};

struct ShadeCommand {
  Rect rect;
  float middle_alpha = 0;
  float bottom_alpha = 0;
  friend bool operator==(const ShadeCommand&, const ShadeCommand&) = default;
};

struct FadeCommand {
  Rect rect;
  Rgba colour;
  float fade_right = 0;
  float fade_bottom = 0;
  friend bool operator==(const FadeCommand&, const FadeCommand&) = default;
};

struct HaloCommand {
  Rect rect;
  float core = 0;
  Rgba colour;
  friend bool operator==(const HaloCommand&, const HaloCommand&) = default;
};

struct SoftShadowCommand {
  Rect rect;
  float radius = 0;
  float offset = 0;
  float sigma = 0;
  float alpha = 0;
  friend bool operator==(const SoftShadowCommand&,
                         const SoftShadowCommand&) = default;
};

struct CutBarCommand {
  Rect rect;
  float radius = 0;
  Rgba fill;
  std::vector<Point> cuts;
  float cut_radius = 0;
  friend bool operator==(const CutBarCommand&, const CutBarCommand&) = default;
};

struct PushClipCommand {
  Rect rect;
  friend bool operator==(const PushClipCommand&,
                         const PushClipCommand&) = default;
};

struct PopClipCommand {
  friend bool operator==(const PopClipCommand&,
                         const PopClipCommand&) = default;
};

struct PushMotionCommand {
  Affine transform;
  float opacity = 1.0F;
  friend bool operator==(const PushMotionCommand&,
                         const PushMotionCommand&) = default;
};

struct PopMotionCommand {
  friend bool operator==(const PopMotionCommand&,
                         const PopMotionCommand&) = default;
};

using DrawCommand =
    std::variant<RoundedRectCommand, IconCommand, GlyphCommand, ImageCommand,
                 PushClipCommand, PopClipCommand, GlassCommand,
                 PushMotionCommand, PopMotionCommand, ShadeCommand,
                 SoftShadowCommand, CutBarCommand, FadeCommand, HaloCommand>;

class DrawList {
 public:
  DrawList() = default;
  explicit DrawList(CaptionFontAttachments attachments);

  void FillRoundedRect(const Rect& rect, float radius, const Rgba& fill);
  void StrokeRoundedRect(const Rect& rect, float radius, float width,
                         const Rgba& border);
  void FillAndStrokeRoundedRect(const Rect& rect, float radius,
                                const Rgba& fill, float width,
                                const Rgba& border);
  void DrawIcon(const Rect& rect, IconId icon, const Rgba& color,
                const std::optional<IconShadow>& shadow = std::nullopt);
  void DrawShape(const Rect& rect, IconId icon,
                 std::shared_ptr<const umbra::theme::SvgIcon> shape,
                 const Rgba& color, const ShapeCells& cells,
                 const std::optional<IconShadow>& shadow = std::nullopt);
  void PushMotion(const Affine& transform, float opacity);
  void PopMotion();
  void DrawGlyph(std::uint32_t glyph, Point origin, float font_size,
                 const Rgba& color, std::size_t face_id = 0,
                 GlyphStyle style = {});
  void DrawBlurredGlyph(std::uint32_t glyph, Point origin, float font_size,
                        const Rgba& color, std::size_t face_id, float sigma,
                        GlyphStyle style = {});
  void DrawGlyphShadow(std::uint32_t glyph, Point origin, float font_size,
                       const Rgba& color, std::size_t face_id, float sigma);
  void DrawImage(const Rect& rect,
                 std::shared_ptr<const umbra::player::BitmapCue> image,
                 float opacity = 1.0F);
  void DrawGlass(const GlassCommand& glass);
  void DrawShade(const ShadeCommand& shade);
  void DrawSoftShadow(const SoftShadowCommand& shadow);
  void DrawFade(const FadeCommand& fade);
  void DrawHalo(const HaloCommand& halo);
  void DrawCutBar(CutBarCommand bar);
  void PushClip(const Rect& rect);
  void PopClip();
  void MoveToBack(std::size_t first, std::size_t background = 0);

  [[nodiscard]] const std::vector<DrawCommand>& Commands() const {
    return commands_;
  }
  [[nodiscard]] std::size_t Size() const { return commands_.size(); }
  [[nodiscard]] bool Empty() const { return commands_.empty(); }
  [[nodiscard]] std::string Describe() const;

  friend bool operator==(const DrawList&, const DrawList&) = default;

 private:
  CaptionFontAttachments caption_fonts_;
  std::vector<DrawCommand> commands_;
};

}

#endif
