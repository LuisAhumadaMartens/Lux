#include "lux/desktop_ui/overlay_builder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/glyph_atlas.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/port_types.h"
#include "umbra/observability/log.h"
#include "umbra/player/text_track.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::OverlayAtlas;
using penumbra::desktop::OverlayAtlasUpdate;
using penumbra::desktop::OverlayBatch;
using penumbra::desktop::OverlayFrame;
using penumbra::desktop::OverlayImageUpdate;
using penumbra::desktop::OverlayTargetInfo;
using penumbra::desktop::OverlayVertex;
using penumbra::desktop::PixelRect;
using penumbra::desktop::PixelSize;

constexpr std::size_t kVerticesPerQuad = 6;
constexpr std::size_t kCornerSegments = 12;
constexpr float kFringe = 1.0F;
constexpr std::size_t kShadowCornerSegments = 6;
constexpr std::size_t kShadowEdgeSteps = 5;
constexpr float kShadowStep = 0.4F;
constexpr float kShadowReach = 2.5F;
constexpr std::size_t kCutRows = 8;
constexpr float kKindBox = 0.0F;
constexpr float kKindGlyph = 1.0F;
constexpr float kKindIcon = 2.0F;
constexpr float kKindImage = 3.0F;
constexpr std::uint32_t kPremultiplyRound = 127;
constexpr std::uint32_t kMaxChannel = 255;

PixelRect DeviceClip(const Rect& rect, float density) {
  const int left = static_cast<int>(std::floor(rect.x * density));
  const int top = static_cast<int>(std::floor(rect.y * density));
  const int right = static_cast<int>(std::ceil(rect.Right() * density));
  const int bottom = static_cast<int>(std::ceil(rect.Bottom() * density));
  return PixelRect{.x = left,
                   .y = top,
                   .width = std::max(0, right - left),
                   .height = std::max(0, bottom - top)};
}

float BlurredSpan(float at, float start, float end, float sigma) {
  const float scale = std::numbers::sqrt2_v<float> * sigma;
  return (std::erf((at - start) / scale) - std::erf((at - end) / scale)) / 2;
}

struct RimPoint {
  Point at;
  Point normal;
};

std::vector<RimPoint> ShadowRim(const Rect& box, float radius, float sigma) {
  const Point centre = box.Centre();
  const float across = (box.width / 2) - radius;
  const float down = (box.height / 2) - radius;
  std::vector<RimPoint> rim;
  for (std::size_t corner = 0; corner < 4; ++corner) {
    const bool right = corner == 0 || corner == 3;
    const Point pivot{centre.x + (right ? across : -across),
                      centre.y + (corner < 2 ? down : -down)};
    const float quarter = static_cast<float>(corner) * kPi / 2;
    for (std::size_t step = 0; step <= kShadowCornerSegments; ++step) {
      const float angle =
          quarter + (static_cast<float>(step) * kPi /
                     (2 * static_cast<float>(kShadowCornerSegments)));
      const Point normal{std::cos(angle), std::sin(angle)};
      rim.push_back({.at = Point{pivot.x + (radius * normal.x),
                                 pivot.y + (radius * normal.y)},
                     .normal = normal});
    }
    const RimPoint from = rim.back();
    const Point along{-from.normal.y, from.normal.x};
    const float length = corner % 2 == 0 ? 2 * across : 2 * down;
    const float step = std::min(
        sigma / 2, length / (2 * static_cast<float>(kShadowEdgeSteps)));
    const auto place = [&](float distance) {
      rim.push_back({.at = Point{from.at.x + (along.x * distance),
                                 from.at.y + (along.y * distance)},
                     .normal = from.normal});
    };
    for (std::size_t index = 1; index <= kShadowEdgeSteps; ++index) {
      place(step * static_cast<float>(index));
    }
    for (std::size_t index = kShadowEdgeSteps; index > 0; --index) {
      place(length - (step * static_cast<float>(index)));
    }
  }
  return rim;
}

PixelRect Intersect(const PixelRect& first, const PixelRect& second) {
  const int left = std::max(first.x, second.x);
  const int top = std::max(first.y, second.y);
  const int right = std::min(first.x + first.width, second.x + second.width);
  const int bottom = std::min(first.y + first.height, second.y + second.height);
  return PixelRect{.x = left,
                   .y = top,
                   .width = std::max(0, right - left),
                   .height = std::max(0, bottom - top)};
}

std::span<const std::uint8_t> RegionPixels(
    const std::vector<std::uint8_t>& atlas, int stride, const PixelRect& region,
    std::vector<std::uint8_t>& scratch) {
  const std::span<const std::uint8_t> pixels(atlas);
  if (region.x == 0 && region.y == 0 && region.width == stride &&
      static_cast<std::size_t>(region.height) *
              static_cast<std::size_t>(region.width) ==
          pixels.size()) {
    return pixels;
  }
  scratch.clear();
  scratch.reserve(static_cast<std::size_t>(region.width) *
                  static_cast<std::size_t>(region.height));
  for (int row = 0; row < region.height; ++row) {
    const std::size_t offset = (static_cast<std::size_t>(region.y + row) *
                                static_cast<std::size_t>(stride)) +
                               static_cast<std::size_t>(region.x);
    const std::span<const std::uint8_t> line =
        pixels.subspan(offset, static_cast<std::size_t>(region.width));
    scratch.insert(scratch.end(), line.begin(), line.end());
  }
  return scratch;
}

struct StripSide {
  float top = 0;
  float bottom = 0;

  [[nodiscard]] StripSide Shifted(float distance) const {
    return {.top = top + distance, .bottom = bottom + distance};
  }
};

struct CutStrip {
  StripSide left;
  StripSide right;
  float from = 1;
  float to = 1;
};

void AddCutStrips(std::vector<CutStrip>& strips, const CutBarCommand& bar,
                  float density, float top, float bottom) {
  constexpr float kHalfFringe = kFringe / 2;
  const float radius = bar.cut_radius * density;
  const auto reach = [radius](float down) {
    return std::sqrt(std::max((radius * radius) - (down * down), 0.0F));
  };
  const float start = (bar.rect.x * density) - kFringe;
  const float end = (bar.rect.Right() * density) + kFringe;
  StripSide left{.top = start, .bottom = start};
  for (std::size_t part = 0; part <= bar.cuts.size(); ++part) {
    const bool cut_before = part > 0;
    const bool cut_after = part < bar.cuts.size();
    StripSide right{.top = end, .bottom = end};
    StripSide next = right;
    if (cut_after) {
      const float x = bar.cuts[part].x * density;
      const float y = bar.cuts[part].y * density;
      const StripSide half{.top = reach(top - y), .bottom = reach(bottom - y)};
      right = {.top = x - half.top, .bottom = x - half.bottom};
      next = {.top = x + half.top, .bottom = x + half.bottom};
    }
    if (std::min(right.top - left.top, right.bottom - left.bottom) > kFringe) {
      const StripSide from = left.Shifted(cut_before ? kHalfFringe : 0);
      const StripSide to = right.Shifted(cut_after ? -kHalfFringe : 0);
      if (cut_before) {
        strips.push_back({.left = left.Shifted(-kHalfFringe),
                          .right = from,
                          .from = 0,
                          .to = 1});
      }
      strips.push_back({.left = from, .right = to});
      if (cut_after) {
        strips.push_back({.left = to,
                          .right = right.Shifted(kHalfFringe),
                          .from = 1,
                          .to = 0});
      }
    }
    left = next;
  }
}

constexpr std::size_t kCornerPoints = kCornerSegments + 1;
using Rim = std::array<Point, 4 * kCornerPoints>;

Rim RoundedRim(float left, float top, float right, float bottom, float reach) {
  Rim rim;
  for (std::size_t index = 0; index < rim.size(); ++index) {
    const std::size_t corner = index / kCornerPoints;
    const float x = corner == 0 || corner == 3 ? right - reach : left + reach;
    const float y = corner < 2 ? bottom - reach : top + reach;
    const float angle = (static_cast<float>(corner) +
                         (static_cast<float>(index % kCornerPoints) /
                          static_cast<float>(kCornerSegments))) *
                        kPi / 2;
    rim.at(index) =
        Point{x + (reach * std::cos(angle)), y + (reach * std::sin(angle))};
  }
  return rim;
}

}

absl::StatusOr<std::shared_ptr<UiOverlayBuilder>> UiOverlayBuilder::Create(
    std::shared_ptr<const FontFace> font, int glyph_atlas_size) {
  if (font == nullptr || glyph_atlas_size <= 0) {
    return absl::InvalidArgumentError(
        "A font and a positive glyph atlas size are required");
  }
  absl::StatusOr<std::shared_ptr<const IconSet>> icons = DefaultIconSet();
  if (!icons.ok()) {
    return icons.status();
  }
  return std::shared_ptr<UiOverlayBuilder>(new UiOverlayBuilder(
      std::move(font), glyph_atlas_size, IconSet(**icons)));
}

UiOverlayBuilder::UiOverlayBuilder(std::shared_ptr<const FontFace> font,
                                   int glyph_atlas_size, IconSet icons)
    : font_(std::move(font)),
      atlas_(glyph_atlas_size),
      icon_set_(std::move(icons)) {}

absl::Status UiOverlayBuilder::EnsureIcons(float density) {
  const int scale = IconPixelsPerUnit(density);
  if (icons_.has_value() && icons_->PixelsPerUnit() == scale) {
    return absl::OkStatus();
  }
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(icon_set_, scale, kAnimationCells);
  if (!atlas.ok()) {
    return atlas.status();
  }
  icons_.emplace(*std::move(atlas));
  icons_sent_ = false;
  return absl::OkStatus();
}

absl::Status UiOverlayBuilder::SetIcons(IconSet icons) {
  const int scale =
      icons_.has_value() ? icons_->PixelsPerUnit() : IconPixelsPerUnit(1.0F);
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(icons, scale, kAnimationCells);
  if (!atlas.ok()) {
    return atlas.status();
  }
  icon_set_ = std::move(icons);
  icons_.emplace(*std::move(atlas));
  icons_sent_ = false;
  return absl::OkStatus();
}

absl::Status UiOverlayBuilder::RedrawIcon(IconId icon,
                                          const umbra::theme::SvgIcon& source) {
  if (!icons_.has_value()) {
    if (absl::Status status = EnsureIcons(1.0F); !status.ok()) {
      return status;
    }
  }
  if (!icons_.has_value()) {
    return absl::InternalError("icon atlas is unavailable");
  }
  if (absl::Status status = icons_->Redraw(icon, source); !status.ok()) {
    return status;
  }
  icon_set_.insert_or_assign(std::string(IconName(icon)), source);
  return absl::OkStatus();
}

void UiOverlayBuilder::AppendQuad(const Quad& quad,
                                  const OverlayVertex& prototype,
                                  std::optional<float> bottom_alpha) {
  struct Corner {
    float x;
    float y;
    float u;
    float v;
  };
  const std::array<Corner, 4> corners = {{
      {.x = quad.left, .y = quad.top, .u = quad.u0, .v = quad.v0},
      {.x = quad.right, .y = quad.top, .u = quad.u1, .v = quad.v0},
      {.x = quad.left, .y = quad.bottom, .u = quad.u0, .v = quad.v1},
      {.x = quad.right, .y = quad.bottom, .u = quad.u1, .v = quad.v1},
  }};
  constexpr std::array<std::size_t, kVerticesPerQuad> kOrder = {0, 1, 2,
                                                                1, 3, 2};
  for (const std::size_t index : kOrder) {
    const Corner& corner = corners.at(index);
    OverlayVertex vertex = prototype;
    if (index >= 2) {
      vertex.alpha = bottom_alpha.value_or(vertex.alpha);
    }
    Point at{corner.x, corner.y};
    if (!motions_.empty()) {
      const Motion& motion = motions_.back();
      at = motion.transform.Apply(at);
      vertex.alpha *= motion.opacity;
      vertex.border_alpha *= motion.opacity;
    }
    vertex.x = at.x;
    vertex.y = at.y;
    vertex.u = corner.u;
    vertex.v = corner.v;
    vertex.local_x = corner.x - quad.centre_x;
    vertex.local_y = corner.y - quad.centre_y;
    vertices_.push_back(vertex);
  }
}

void UiOverlayBuilder::AppendRounded(const Quad& quad, float radius,
                                     const OverlayVertex& prototype) {
  const float width = quad.right - quad.left;
  const float height = quad.bottom - quad.top;
  const float reach = std::min({radius, width / 2, height / 2});
  const auto place = [&](float x, float y) {
    OverlayVertex vertex = prototype;
    Point at{x, y};
    if (!motions_.empty()) {
      at = motions_.back().transform.Apply(at);
    }
    vertex.x = at.x;
    vertex.y = at.y;
    vertex.local_x = x - quad.centre_x;
    vertex.local_y = y - quad.centre_y;
    vertices_.push_back(vertex);
  };
  const Rim rim =
      RoundedRim(quad.left, quad.top, quad.right, quad.bottom, reach);
  for (std::size_t index = 0; index < rim.size(); ++index) {
    const Point& from = rim.at(index);
    const Point& to = rim.at((index + 1) % rim.size());
    place(quad.centre_x, quad.centre_y);
    place(from.x, from.y);
    place(to.x, to.y);
  }
}

void UiOverlayBuilder::CloseBatch(const PixelRect& scissor) {
  const auto end = static_cast<std::uint32_t>(vertices_.size());
  if (end <= batch_start_) {
    return;
  }
  if (scissor.width <= 0 || scissor.height <= 0) {
    vertices_.resize(batch_start_);
    return;
  }
  OverlayBatch batch;
  batch.image = batch_image_;
  batch.scissor = scissor;
  batch.first_vertex = batch_start_;
  batch.vertex_count = end - batch_start_;
  batches_.push_back(batch);
  batch_start_ = end;
}

void UiOverlayBuilder::AppendBox(const RoundedRectCommand& box, float density) {
  const float width = box.rect.width * density;
  const float height = box.rect.height * density;
  if (width <= 0 || height <= 0) {
    return;
  }
  OverlayVertex prototype;
  prototype.red = box.fill.red;
  prototype.green = box.fill.green;
  prototype.blue = box.fill.blue;
  prototype.alpha = box.fill.alpha;
  prototype.half_width = width / 2;
  prototype.half_height = height / 2;
  prototype.radius =
      std::min(box.radius * density, std::min(width, height) / 2);
  prototype.border_width = box.border_width * density;
  prototype.border_red = box.border.red;
  prototype.border_green = box.border.green;
  prototype.border_blue = box.border.blue;
  prototype.border_alpha = box.border.alpha;
  prototype.kind = kKindBox;
  Quad quad;
  quad.centre_x = (box.rect.x * density) + (width / 2);
  quad.centre_y = (box.rect.y * density) + (height / 2);
  quad.left = (box.rect.x * density) - kFringe;
  quad.top = (box.rect.y * density) - kFringe;
  quad.right = (box.rect.x * density) + width + kFringe;
  quad.bottom = (box.rect.y * density) + height + kFringe;
  AppendQuad(quad, prototype);
}

void UiOverlayBuilder::AppendShade(const ShadeCommand& shade, float density) {
  if (shade.rect.Empty()) {
    return;
  }
  constexpr float kMiddleFromTop = 0.45F;
  const float top = shade.rect.y * density;
  const float bottom = (shade.rect.y + shade.rect.height) * density;
  const float middle = std::lerp(top, bottom, kMiddleFromTop);
  const float left = shade.rect.x * density;
  const float right = (shade.rect.x + shade.rect.width) * density;
  const auto strip = [&](float start, float end, float from, float to) {
    Quad quad;
    quad.left = left;
    quad.right = right;
    quad.top = start;
    quad.bottom = end;
    quad.centre_x = (left + right) / 2;
    quad.centre_y = (start + end) / 2;
    OverlayVertex prototype;
    prototype.alpha = from;
    prototype.half_width = ((right - left) / 2) + kFringe;
    prototype.half_height = ((end - start) / 2) + kFringe;
    prototype.kind = kKindBox;
    AppendQuad(quad, prototype, to);
  };
  strip(top, middle, 0, shade.middle_alpha);
  strip(middle, bottom, shade.middle_alpha, shade.bottom_alpha);
}

void UiOverlayBuilder::AppendFade(const FadeCommand& fade, float density) {
  if (fade.rect.Empty()) {
    return;
  }
  constexpr int kSteps = 6;
  struct Stop {
    float at;
    float share;
  };
  const auto stops = [density](float start, float length, float ramp) {
    std::vector<Stop> result{{.at = start * density, .share = 1.0F}};
    const float fading = std::min(ramp, length);
    if (fading > 0) {
      for (int step = 0; step <= kSteps; ++step) {
        const float share = static_cast<float>(step) / kSteps;
        result.push_back(
            {.at = (start + length - fading + (fading * share)) * density,
             .share = (1.0F - share) * (fading / ramp)});
      }
      result.front().share = result.at(1).share;
    } else {
      result.push_back({.at = (start + length) * density, .share = 1.0F});
    }
    return result;
  };
  const std::vector<Stop> columns =
      stops(fade.rect.x, fade.rect.width, fade.fade_right);
  const std::vector<Stop> rows =
      stops(fade.rect.y, fade.rect.height, fade.fade_bottom);
  for (std::size_t row = 1; row < rows.size(); ++row) {
    for (std::size_t column = 1; column < columns.size(); ++column) {
      const Stop& left = columns[column - 1];
      const Stop& right = columns[column];
      const Stop& top = rows[row - 1];
      const Stop& bottom = rows[row];
      if (right.at <= left.at || bottom.at <= top.at) {
        continue;
      }
      Quad quad;
      quad.left = left.at;
      quad.right = right.at;
      quad.top = top.at;
      quad.bottom = bottom.at;
      quad.centre_x = (left.at + right.at) / 2;
      quad.centre_y = (top.at + bottom.at) / 2;
      OverlayVertex prototype;
      prototype.red = fade.colour.red;
      prototype.green = fade.colour.green;
      prototype.blue = fade.colour.blue;
      prototype.alpha = fade.colour.alpha;
      prototype.half_width = ((right.at - left.at) / 2) + kFringe;
      prototype.half_height = ((bottom.at - top.at) / 2) + kFringe;
      prototype.kind = kKindBox;
      const std::size_t first = vertices_.size();
      AppendQuad(quad, prototype);
      for (std::size_t index = first; index < vertices_.size(); ++index) {
        OverlayVertex& vertex = vertices_[index];
        const float across = vertex.local_x < 0 ? left.share : right.share;
        const float down = vertex.local_y < 0 ? top.share : bottom.share;
        vertex.alpha *= across * down;
      }
    }
  }
}

void UiOverlayBuilder::AppendCutBar(const CutBarCommand& bar, float density) {
  const Rect box{bar.rect.x * density, bar.rect.y * density,
                 bar.rect.width * density, bar.rect.height * density};
  if (box.Empty()) {
    return;
  }
  OverlayVertex prototype;
  prototype.red = bar.fill.red;
  prototype.green = bar.fill.green;
  prototype.blue = bar.fill.blue;
  prototype.alpha = bar.fill.alpha;
  prototype.half_width = box.width / 2;
  prototype.half_height = box.height / 2;
  prototype.radius =
      std::min(bar.radius * density, std::min(box.width, box.height) / 2);
  prototype.kind = kKindBox;
  const float opacity = motions_.empty() ? 1.0F : motions_.back().opacity;
  const auto place = [&](Point at, float alpha) {
    OverlayVertex vertex = prototype;
    vertex.alpha *= alpha * opacity;
    vertex.local_x = at.x - box.Centre().x;
    vertex.local_y = at.y - box.Centre().y;
    const Point moved =
        motions_.empty() ? at : motions_.back().transform.Apply(at);
    vertex.x = moved.x;
    vertex.y = moved.y;
    vertices_.push_back(vertex);
  };
  const float row = (box.height + (2 * kFringe)) / kCutRows;
  std::vector<CutStrip> strips;
  for (std::size_t index = 0; index < kCutRows; ++index) {
    const float top = box.y - kFringe + (row * static_cast<float>(index));
    const float bottom = top + row;
    strips.clear();
    AddCutStrips(strips, bar, density, top, bottom);
    for (const auto& [left, right, from, to] : strips) {
      place(Point{left.top, top}, from);
      place(Point{right.top, top}, to);
      place(Point{left.bottom, bottom}, from);
      place(Point{right.top, top}, to);
      place(Point{right.bottom, bottom}, to);
      place(Point{left.bottom, bottom}, from);
    }
  }
}

void UiOverlayBuilder::AppendHalo(const HaloCommand& halo, float density) {
  if (halo.rect.Empty()) {
    return;
  }
  const float left = halo.rect.x * density;
  const float top = halo.rect.y * density;
  const float right = (halo.rect.x + halo.rect.width) * density;
  const float bottom = (halo.rect.y + halo.rect.height) * density;
  const Point centre{(left + right) / 2, (top + bottom) / 2};
  const Rim outer = RoundedRim(left, top, right, bottom,
                               std::min(right - left, bottom - top) / 2);
  OverlayVertex prototype;
  prototype.red = halo.colour.red;
  prototype.green = halo.colour.green;
  prototype.blue = halo.colour.blue;
  prototype.half_width = ((right - left) / 2) + kFringe;
  prototype.half_height = ((bottom - top) / 2) + kFringe;
  prototype.kind = kKindBox;
  const auto place = [&](const Point& rim, float scale, float alpha) {
    const Point local{(rim.x - centre.x) * scale, (rim.y - centre.y) * scale};
    Point at{centre.x + local.x, centre.y + local.y};
    OverlayVertex vertex = prototype;
    vertex.alpha = alpha;
    if (!motions_.empty()) {
      at = motions_.back().transform.Apply(at);
      vertex.alpha *= motions_.back().opacity;
    }
    vertex.x = at.x;
    vertex.y = at.y;
    vertex.local_x = local.x;
    vertex.local_y = local.y;
    vertices_.push_back(vertex);
  };
  const float peak = halo.colour.alpha;
  for (std::size_t index = 0; index < outer.size(); ++index) {
    const Point& from = outer.at(index);
    const Point& to = outer.at((index + 1) % outer.size());
    place(centre, 1, peak);
    place(from, halo.core, peak);
    place(to, halo.core, peak);
    place(from, halo.core, peak);
    place(from, 1, 0);
    place(to, halo.core, peak);
    place(to, halo.core, peak);
    place(from, 1, 0);
    place(to, 1, 0);
  }
}

void UiOverlayBuilder::AppendSoftShadow(const SoftShadowCommand& shadow,
                                        float density) {
  if (shadow.rect.Empty() || shadow.sigma <= 0 || shadow.alpha <= 0) {
    return;
  }
  const Rect box{shadow.rect.x * density, shadow.rect.y * density,
                 shadow.rect.width * density, shadow.rect.height * density};
  const float sigma = shadow.sigma * density;
  const float offset = shadow.offset * density;
  const float radius =
      std::min({shadow.radius * density, box.width / 2, box.height / 2});
  const std::vector<RimPoint> rim = ShadowRim(box, radius, sigma);
  const float opacity = motions_.empty() ? 1.0F : motions_.back().opacity;
  const auto rings = static_cast<std::size_t>(
      std::ceil((kShadowReach + (std::abs(offset) / sigma)) / kShadowStep));
  const float extent = box.width + box.height +
                       (static_cast<float>(rings) * kShadowStep * sigma);
  const auto place = [&](const RimPoint& point, float distance, bool last) {
    const Point at{point.at.x + (point.normal.x * distance),
                   point.at.y + (point.normal.y * distance)};
    OverlayVertex vertex;
    vertex.kind = kKindBox;
    vertex.alpha = last ? 0.0F
                        : opacity * shadow.alpha *
                              BlurredSpan(at.x, box.x, box.Right(), sigma) *
                              BlurredSpan(at.y, box.y + offset,
                                          box.Bottom() + offset, sigma);
    vertex.local_x = at.x - box.Centre().x;
    vertex.local_y = at.y - box.Centre().y;
    vertex.half_width = extent;
    vertex.half_height = extent;
    const Point moved =
        motions_.empty() ? at : motions_.back().transform.Apply(at);
    vertex.x = moved.x;
    vertex.y = moved.y;
    vertices_.push_back(vertex);
  };
  for (std::size_t ring = 0; ring < rings; ++ring) {
    const float inner = static_cast<float>(ring) * kShadowStep * sigma;
    const float outer = inner + (kShadowStep * sigma);
    const bool last = ring + 1 == rings;
    for (std::size_t index = 0; index < rim.size(); ++index) {
      const RimPoint& from = rim[index];
      const RimPoint& to = rim[(index + 1) % rim.size()];
      place(from, inner, false);
      place(to, inner, false);
      place(from, outer, last);
      place(to, inner, false);
      place(to, outer, last);
      place(from, outer, last);
    }
  }
}

void UiOverlayBuilder::AppendIcon(const IconCommand& icon, float density) {
  const float width = icon.rect.width * density;
  const float height = icon.rect.height * density;
  if (width <= 0 || height <= 0 || !icons_.has_value()) {
    return;
  }
  const float scale = icons_->CellScale();
  const Point centre = icon.rect.Centre();
  IconAtlasCell cell = icons_->Cell(icon.icon);
  if (icon.shape != nullptr) {
    if (icon.cells.needed > 0) {
      short_of_cells_ = icon.cells.needed > icons_->SpareCells() - spare_used_;
    }
    if (!short_of_cells_ &&
        icons_->RedrawSpare(spare_used_, *icon.shape).ok()) {
      cell = icons_->SpareCell(spare_used_);
      ++spare_used_;
    } else if (!icon.cells.stands_in) {
      return;
    }
  }
  OverlayVertex prototype;
  prototype.red = icon.color.red;
  prototype.green = icon.color.green;
  prototype.blue = icon.color.blue;
  prototype.alpha = icon.color.alpha;
  prototype.kind = kKindIcon;
  Quad quad;
  quad.left = (centre.x * density) - (width * scale / 2);
  quad.right = (centre.x * density) + (width * scale / 2);
  quad.top = (centre.y * density) - (height * scale / 2);
  quad.bottom = (centre.y * density) + (height * scale / 2);
  quad.u0 = cell.u0;
  quad.v0 = cell.v0;
  quad.u1 = cell.u1;
  quad.v1 = cell.v1;
  if (icon.shadow.has_value()) {
    AppendIconShadow(*icon.shadow, quad, density);
  }
  AppendQuad(quad, prototype);
}

void UiOverlayBuilder::AppendIconShadow(const IconShadow& shadow,
                                        const Quad& icon, float density) {
  for (const ShadowTap& tap : kShadowTaps) {
    OverlayVertex prototype;
    prototype.alpha = ShadowTapAlpha(shadow.alpha, tap);
    prototype.kind = kKindIcon;
    const float x = tap.x * shadow.sigma * density;
    const float y = (shadow.offset + (tap.y * shadow.sigma)) * density;
    Quad quad = icon;
    quad.left += x;
    quad.right += x;
    quad.top += y;
    quad.bottom += y;
    AppendQuad(quad, prototype);
  }
}

void UiOverlayBuilder::PushMotion(const PushMotionCommand& command,
                                  float density) {
  Affine transform = command.transform;
  transform.e *= density;
  transform.f *= density;
  float opacity = command.opacity;
  if (!motions_.empty()) {
    transform = motions_.back().transform.After(transform);
    opacity *= motions_.back().opacity;
  }
  motions_.push_back(Motion{.transform = transform, .opacity = opacity});
}

Rect UiOverlayBuilder::Moved(const Rect& rect, float density) const {
  if (motions_.empty()) {
    return rect;
  }
  const Affine& t = motions_.back().transform;
  const Affine linear{.a = t.a,
                      .b = t.b,
                      .c = t.c,
                      .d = t.d,
                      .e = t.e / density,
                      .f = t.f / density};
  return linear.Bounds(rect);
}

void UiOverlayBuilder::SelectImage(std::uint64_t key,
                                   const PixelRect& scissor) {
  if (key != batch_image_) {
    CloseBatch(scissor);
    batch_image_ = key;
  }
}

std::uint64_t UiOverlayBuilder::ImageKeyFor(
    const std::shared_ptr<const umbra::player::BitmapCue>& image) {
  if (image == nullptr || image->width == 0 || image->height == 0 ||
      image->width > static_cast<std::uint32_t>(
                         penumbra::desktop::kMaxOverlayImageDimension) ||
      image->height > static_cast<std::uint32_t>(
                          penumbra::desktop::kMaxOverlayImageDimension) ||
      image->rgba.size() != static_cast<std::size_t>(image->width) *
                                image->height *
                                penumbra::desktop::kOverlayImageBytesPerPixel) {
    return penumbra::desktop::kNoOverlayImage;
  }
  ResidentImage& resident = images_[image.get()];
  if (resident.cue == nullptr) {
    resident.cue = image;
    resident.key = next_image_key_++;
  }
  resident.used = true;
  return resident.key;
}

void UiOverlayBuilder::AppendImage(const ImageCommand& image, float density,
                                   const PixelRect& scissor) {
  const std::uint64_t key = ImageKeyFor(image.image);
  if (key == penumbra::desktop::kNoOverlayImage) {
    return;
  }
  SelectImage(key, scissor);
  const float width = image.rect.width * density;
  const float height = image.rect.height * density;
  if (width <= 0 || height <= 0) {
    return;
  }
  OverlayVertex prototype;
  prototype.red = 1.0F;
  prototype.green = 1.0F;
  prototype.blue = 1.0F;
  prototype.alpha = std::clamp(image.opacity, 0.0F, 1.0F);
  prototype.kind = kKindImage;
  Quad quad;
  quad.left = image.rect.x * density;
  quad.top = image.rect.y * density;
  quad.right = quad.left + width;
  quad.bottom = quad.top + height;
  quad.centre_x = quad.left + (width / 2);
  quad.centre_y = quad.top + (height / 2);
  quad.u0 = 0.0F;
  quad.v0 = 0.0F;
  quad.u1 = 1.0F;
  quad.v1 = 1.0F;
  AppendQuad(quad, prototype);
}

penumbra::desktop::OverlayVertexRange UiOverlayBuilder::AppendGlassBackdrop(
    const Rect& rect, float radius, float density, const PixelRect& box) {
  const std::size_t first = vertices_.size();
  OverlayVertex prototype;
  prototype.red = 1.0F;
  prototype.green = 1.0F;
  prototype.blue = 1.0F;
  prototype.alpha = 1.0F;
  prototype.kind = kKindImage;
  Quad quad;
  quad.left = rect.x * density;
  quad.top = rect.y * density;
  quad.right = rect.Right() * density;
  quad.bottom = rect.Bottom() * density;
  quad.centre_x = (quad.left + quad.right) / 2;
  quad.centre_y = (quad.top + quad.bottom) / 2;
  if (radius > 0) {
    AppendRounded(quad, radius * density, prototype);
  } else {
    AppendQuad(quad, prototype);
  }
  for (std::size_t index = first; index < vertices_.size(); ++index) {
    OverlayVertex& vertex = vertices_[index];
    vertex.alpha = 1.0F;
    vertex.u =
        (vertex.x - static_cast<float>(box.x)) / static_cast<float>(box.width);
    vertex.v =
        (vertex.y - static_cast<float>(box.y)) / static_cast<float>(box.height);
  }
  return {.first_vertex = static_cast<std::uint32_t>(first),
          .vertex_count = static_cast<std::uint32_t>(vertices_.size() - first)};
}

penumbra::desktop::OverlayVertexRange UiOverlayBuilder::AppendGlassSolid(
    const Rect& rect, float radius, const Rgba& colour, float density) {
  const std::size_t first = vertices_.size();
  if (colour.alpha > 0.0F) {
    AppendBox(RoundedRectCommand{.rect = rect,
                                 .radius = radius,
                                 .fill = colour,
                                 .border_width = 0.0F,
                                 .border = Rgba{}},
              density);
  }
  return {.first_vertex = static_cast<std::uint32_t>(first),
          .vertex_count = static_cast<std::uint32_t>(vertices_.size() - first)};
}

void UiOverlayBuilder::AppendGlass(const GlassCommand& glass,
                                   const OverlayTargetInfo& target,
                                   const PixelRect& scissor) {
  const float density = target.pixel_density;
  const auto pixel = [density](float value) {
    return static_cast<int>(std::lround(value * density));
  };
  const Rect bounds = Moved(glass.rect, density);
  const float motion = motions_.empty() ? 1.0F : motions_.back().opacity;
  const PixelRect box =
      Intersect(PixelRect{.x = pixel(bounds.x),
                          .y = pixel(bounds.y),
                          .width = pixel(bounds.Right()) - pixel(bounds.x),
                          .height = pixel(bounds.Bottom()) - pixel(bounds.y)},
                PixelRect{.x = 0,
                          .y = 0,
                          .width = target.pixels.width,
                          .height = target.pixels.height});
  const PixelRect visible = Intersect(box, scissor);
  if (visible.width <= 0 || visible.height <= 0 ||
      glass_.size() >= penumbra::desktop::kMaxOverlayGlass) {
    return;
  }
  penumbra::VideoFilterStack filter = glass.filter;
  if (glass.blur_radius.has_value()) {
    constexpr float kPercent = 100.0F;
    filter.blur_percent = std::max(0.0F, *glass.blur_radius) * density *
                          kPercent /
                          static_cast<float>(std::min(box.width, box.height));
  }
  CloseBatch(scissor);
  penumbra::desktop::OverlayGlass surface;
  surface.box = box;
  surface.scissor = scissor;
  surface.filter = filter;
  surface.backdrop =
      AppendGlassBackdrop(glass.rect, glass.radius, density, box);
  surface.tint = AppendGlassSolid(glass.rect, glass.radius,
                                  Scaled(glass.tint, glass.opacity), density);
  surface.fallback = AppendGlassSolid(
      glass.rect, glass.radius, Scaled(glass.fallback, glass.opacity), density);
  surface.opacity = std::clamp(glass.opacity * motion, 0.0F, 1.0F);
  batch_start_ = static_cast<std::uint32_t>(vertices_.size());
  glass_.push_back(surface);
}

void UiOverlayBuilder::ApplyUnbatched(const DrawCommand& command,
                                      const OverlayTargetInfo& target,
                                      const PixelRect& scissor) {
  if (const auto* glass = std::get_if<GlassCommand>(&command)) {
    AppendGlass(*glass, target, scissor);
  } else if (const auto* motion = std::get_if<PushMotionCommand>(&command)) {
    PushMotion(*motion, target.pixel_density);
  } else if (std::holds_alternative<PopMotionCommand>(command)) {
    if (!motions_.empty()) {
      motions_.pop_back();
    }
  }
}

void UiOverlayBuilder::CollectImageUpdates() {
  image_updates_.clear();
  image_pixels_.clear();
  if (!std::exchange(keep_releases_, false)) {
    released_images_.clear();
  }
  for (auto it = images_.begin(); it != images_.end();) {
    ResidentImage& resident = it->second;
    if (!resident.used) {
      if (resident.sent) {
        released_images_.push_back(resident.key);
      }
      it = images_.erase(it);
      continue;
    }
    if (!resident.sent) {
      const umbra::player::BitmapCue& cue = *resident.cue;
      std::vector<std::uint8_t>& pixels = image_pixels_.emplace_back(cue.rgba);
      for (std::size_t offset = 0; offset + 3 < pixels.size(); offset += 4) {
        const std::uint32_t alpha = pixels[offset + 3];
        for (std::size_t channel = 0; channel < 3; ++channel) {
          pixels[offset + channel] = static_cast<std::uint8_t>(
              ((pixels[offset + channel] * alpha) + kPremultiplyRound) /
              kMaxChannel);
        }
      }
      OverlayImageUpdate update;
      update.id = resident.key;
      update.size = PixelSize{.width = static_cast<int>(cue.width),
                              .height = static_cast<int>(cue.height)};
      update.rgba = pixels;
      image_updates_.push_back(update);
      resident.sent = true;
    }
    ++it;
  }
}

void UiOverlayBuilder::SetInterfaceFaces(
    std::shared_ptr<const FontFace> primary,
    std::shared_ptr<const FontFace> system,
    std::shared_ptr<const SystemFallback> fallback,
    std::vector<std::shared_ptr<const FontFace>> intermediate_faces) {
  if (primary == nullptr) {
    return;
  }
  font_ = std::move(primary);
  system_font_ = std::move(system);
  intermediate_faces_ = std::move(intermediate_faces);
  system_fallback_ = std::move(fallback);
  atlas_.Reset();
}

void UiOverlayBuilder::SetDrawList(DrawList list,
                                   std::shared_ptr<const CaptionFonts> fonts) {
  draw_list_ = std::move(list);
  if (caption_fonts_ != fonts) {
    atlas_.Reset();
    caption_fonts_ = std::move(fonts);
  }
}

bool UiOverlayBuilder::AppendGlyph(const GlyphCommand& glyph, float density,
                                   bool allow_failure) {
  if (allow_failure && glyph.blur > 0) {
    return true;
  }
  const bool system = glyph.face_id == kSystemFaceId;
  const bool fallback = !system && glyph.face_id >= kFirstFallbackFaceId;
  const auto* attached =
      glyph.face_id == 0 || system || fallback || caption_fonts_ == nullptr
          ? nullptr
          : caption_fonts_->Find(glyph.face_id);
  const FontFace* face = nullptr;
  if (attached != nullptr) {
    face = attached->rasteriser.get();
  } else if (!system &&
             kSystemFaceId - glyph.face_id <= intermediate_faces_.size()) {
    face = intermediate_faces_[kSystemFaceId - glyph.face_id - 1].get();
  } else if (fallback && system_fallback_ != nullptr) {
    face = system_fallback_->Find(glyph.face_id);
  }
  if (glyph.face_id != 0 && face == nullptr &&
      !(system && system_font_ != nullptr)) {
    return true;
  }
  const FontFace& plain = system ? *system_font_ : *font_;
  const float pixel_size = glyph.font_size * density;
  auto found =
      atlas_.Lookup(face == nullptr ? plain : *face, glyph.glyph, pixel_size,
                    glyph.face_id, glyph.style, glyph.blur * density);
  if (!found.ok() && attached != nullptr &&
      absl::IsInvalidArgument(found.status())) {
    if (!attached->reported_invalid_outline) {
      attached->reported_invalid_outline = true;
      LUX_LOG(kText, kWarning) << "ASS caption glyph could not be drawn; using "
                                  "the bundled missing glyph";
    }
    found = atlas_.Lookup(*font_, 0, pixel_size, 0, glyph.style,
                          glyph.blur * density);
  }
  if (!found.ok()) {
    return allow_failure || !absl::IsResourceExhausted(found.status());
  }
  if (found->width <= 0 || found->height <= 0) {
    return true;
  }
  const float origin_x = std::round(glyph.origin.x * density);
  const float origin_y = std::round(glyph.origin.y * density);
  OverlayVertex prototype;
  prototype.red = glyph.color.red;
  prototype.green = glyph.color.green;
  prototype.blue = glyph.color.blue;
  prototype.alpha = glyph.color.alpha;
  prototype.kind = kKindGlyph;
  Quad quad;
  quad.left = origin_x + static_cast<float>(found->left);
  quad.top = origin_y - static_cast<float>(found->top);
  quad.right = quad.left + static_cast<float>(found->width);
  quad.bottom = quad.top + static_cast<float>(found->height);
  quad.u0 = found->u0;
  quad.v0 = found->v0;
  quad.u1 = found->u1;
  quad.v1 = found->v1;
  AppendQuad(quad, prototype);
  return true;
}

bool UiOverlayBuilder::Build(const OverlayTargetInfo& target,
                             bool allow_failure) {
  vertices_.clear();
  batches_.clear();
  glass_.clear();
  batch_start_ = 0;
  batch_image_ = 0;
  for (auto& [pointer, resident] : images_) {
    resident.used = false;
  }
  const float density = target.pixel_density;
  const PixelRect full{.x = 0,
                       .y = 0,
                       .width = target.pixels.width,
                       .height = target.pixels.height};
  std::vector<PixelRect> clips;
  motions_.clear();
  spare_used_ = 0;
  short_of_cells_ = false;
  const auto current = [&]() -> PixelRect {
    return clips.empty() ? full : clips.back();
  };
  for (const DrawCommand& command : draw_list_.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      SelectImage(0, current());
      AppendBox(*box, density);
    } else if (const auto* bar = std::get_if<CutBarCommand>(&command)) {
      AppendCutBar(*bar, density);
    } else if (const auto* shadow = std::get_if<SoftShadowCommand>(&command)) {
      AppendSoftShadow(*shadow, density);
    } else if (const auto* shade = std::get_if<ShadeCommand>(&command)) {
      SelectImage(0, current());
      AppendShade(*shade, density);
    } else if (const auto* fade = std::get_if<FadeCommand>(&command)) {
      SelectImage(0, current());
      AppendFade(*fade, density);
    } else if (const auto* halo = std::get_if<HaloCommand>(&command)) {
      SelectImage(0, current());
      AppendHalo(*halo, density);
    } else if (const auto* icon = std::get_if<IconCommand>(&command)) {
      SelectImage(0, current());
      AppendIcon(*icon, density);
    } else if (const auto* image = std::get_if<ImageCommand>(&command)) {
      AppendImage(*image, density, current());
    } else if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      SelectImage(0, current());
      if (!AppendGlyph(*glyph, density, allow_failure)) {
        return false;
      }
    } else if (const auto* push = std::get_if<PushClipCommand>(&command)) {
      CloseBatch(current());
      clips.push_back(Intersect(
          current(), DeviceClip(Moved(push->rect, density), density)));
    } else if (std::holds_alternative<PopClipCommand>(command)) {
      CloseBatch(current());
      if (!clips.empty()) {
        clips.pop_back();
      }
    } else {
      ApplyUnbatched(command, target, current());
    }
  }
  CloseBatch(current());
  return true;
}

void UiOverlayBuilder::CollectAtlasUpdates() {
  updates_.clear();
  if (icons_.has_value()) {
    const PixelSize atlas_size{.width = icons_->Width(),
                               .height = icons_->Height()};
    const PixelRect whole{
        .x = 0, .y = 0, .width = atlas_size.width, .height = atlas_size.height};
    std::optional<PixelRect> region;
    if (!icons_sent_) {
      region = whole;
    } else if (icons_->DirtyRegion().has_value()) {
      const IconAtlasRegion& dirty = *icons_->DirtyRegion();
      region = PixelRect{.x = dirty.x,
                         .y = dirty.y,
                         .width = dirty.width,
                         .height = dirty.height};
    }
    if (region.has_value()) {
      OverlayAtlasUpdate update;
      update.atlas = OverlayAtlas::kIcons;
      update.atlas_size = atlas_size;
      update.region = *region;
      update.coverage = RegionPixels(icons_->Pixels(), atlas_size.width,
                                     *region, icon_region_);
      updates_.push_back(update);
      icons_->ClearDirty();
      icons_sent_ = true;
    }
  }
  const int size = atlas_.Size();
  const PixelRect whole{.x = 0, .y = 0, .width = size, .height = size};
  PixelRect region = whole;
  if (glyphs_sent_) {
    const std::optional<AtlasRegion>& dirty = atlas_.DirtyRegion();
    if (!dirty.has_value()) {
      return;
    }
    region = PixelRect{.x = dirty->x,
                       .y = dirty->y,
                       .width = dirty->width,
                       .height = dirty->height};
  }
  OverlayAtlasUpdate update;
  update.atlas = OverlayAtlas::kGlyphs;
  update.atlas_size = PixelSize{.width = size, .height = size};
  update.region = region;
  update.coverage = RegionPixels(atlas_.Pixels(), size, region, glyph_region_);
  updates_.push_back(update);
  atlas_.ClearDirty();
  glyphs_sent_ = true;
}

void UiOverlayBuilder::DiscardOverlay() {
  for (const OverlayAtlasUpdate& update : updates_) {
    bool& sent =
        update.atlas == OverlayAtlas::kIcons ? icons_sent_ : glyphs_sent_;
    sent = false;
  }
  for (const OverlayImageUpdate& update : image_updates_) {
    for (auto& [cue, resident] : images_) {
      if (resident.key == update.id) {
        resident.sent = false;
      }
    }
  }
  keep_releases_ = true;
}

absl::StatusOr<OverlayFrame> UiOverlayBuilder::BuildOverlay(
    const OverlayTargetInfo& target) {
  if (before_build_) {
    before_build_(target);
  }
  if (absl::Status status = EnsureIcons(target.pixel_density); !status.ok()) {
    return status;
  }
  if (!Build(target, false)) {
    atlas_.Reset();
    Build(target, true);
  }
  CollectAtlasUpdates();
  CollectImageUpdates();
  return OverlayFrame{.vertices = vertices_,
                      .batches = batches_,
                      .atlas_updates = updates_,
                      .image_updates = image_updates_,
                      .released_images = released_images_,
                      .glass = glass_};
}

}
