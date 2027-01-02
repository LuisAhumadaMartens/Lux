#include "umbra/theme/raster.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "raster_geometry.h"
#include "raster_paint.h"
#include "raster_scan.h"
#include "raster_stroke.h"
#include "svg_shape.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr int kMaxDepth = 48;
constexpr size_t kMaxWork = size_t{1} << 28;

enum class PaintKind { kNone, kColour, kGradient };

struct Paint {
  PaintKind kind = PaintKind::kNone;
  size_t gradient = 0;
};

struct Style {
  Paint fill{.kind = PaintKind::kColour, .gradient = 0};
  Paint stroke{.kind = PaintKind::kNone, .gradient = 0};
  FillRule fill_rule = FillRule::kNonZero;
  FillRule clip_rule = FillRule::kNonZero;
  double fill_opacity = 1;
  double stroke_opacity = 1;
  StrokeStyle stroke_style;
};

using Layer = std::vector<float>;

FillRule ReadRule(std::string_view value) {
  return value == "evenodd" ? FillRule::kEvenOdd : FillRule::kNonZero;
}

StrokeCap ReadCap(std::string_view value) {
  if (value == "round") {
    return StrokeCap::kRound;
  }
  if (value == "square") {
    return StrokeCap::kSquare;
  }
  return StrokeCap::kButt;
}

StrokeJoin ReadJoin(std::string_view value) {
  if (value == "round") {
    return StrokeJoin::kRound;
  }
  if (value == "bevel") {
    return StrokeJoin::kBevel;
  }
  return StrokeJoin::kMiter;
}

std::optional<std::string_view> Attribute(const SvgNode& node,
                                          std::string_view name) {
  const auto found = node.attributes.find(name);
  if (found == node.attributes.end()) {
    return std::nullopt;
  }
  return found->second;
}

double Number(const SvgNode& node, std::string_view name, double fallback) {
  const auto text = Attribute(node, name);
  if (!text) {
    return fallback;
  }
  if (text->ends_with('%')) {
    const auto percent = ParseSvgNumber(text->substr(0, text->size() - 1));
    return percent ? *percent / 100 : fallback;
  }
  return ParseSvgNumber(*text).value_or(fallback);
}

std::string_view Reference(std::string_view value) {
  return value.substr(5, value.size() - 6);
}

std::uint8_t Byte(float value) {
  const float scaled = std::clamp(value, 0.0F, 1.0F) * 255.0F;
  const int whole = static_cast<int>(scaled);
  return static_cast<std::uint8_t>(
      whole + static_cast<int>(scaled - static_cast<float>(whole) >= 0.5F));
}

class Rasteriser {
 public:
  Rasteriser(const SvgIcon& icon, int width, int height)
      : icon_(&icon), width_(width), height_(height) {}

  absl::StatusOr<CoverageBitmap> Run() {
    Prepare();
    Layer canvas = NewLayer();
    if (auto status = Render(0, Style{}, canvas, 0); !status.ok()) {
      return status;
    }
    CoverageBitmap bitmap{.width = width_, .height = height_, .pixels = {}};
    bitmap.pixels.resize(canvas.size());
    std::ranges::transform(canvas, bitmap.pixels.begin(), Byte);
    return bitmap;
  }

 private:
  [[nodiscard]] size_t Pixels() const {
    return static_cast<size_t>(width_) * static_cast<size_t>(height_);
  }

  Layer NewLayer() {
    Layer layer(Pixels(), 0.0F);
    return layer;
  }

  absl::Status Charge() {
    work_ += Pixels();
    if (work_ > kMaxWork) {
      return absl::ResourceExhaustedError("icon rasterisation is too costly");
    }
    return absl::OkStatus();
  }

  void Prepare() {
    const double vx = icon_->view_box[0];
    const double vy = icon_->view_box[1];
    const double vw = icon_->view_box[2];
    const double vh = icon_->view_box[3];
    const double scale = std::min(width_ / vw, height_ / vh);
    base_ = {.sx = scale,
             .sy = scale,
             .tx = ((width_ - vw * scale) / 2) - (vx * scale),
             .ty = ((height_ - vh * scale) / 2) - (vy * scale)};
    children_.assign(icon_->nodes.size(), {});
    for (size_t i = 0; i < icon_->nodes.size(); ++i) {
      const SvgNode& node = icon_->nodes[i];
      if (node.parent) {
        children_[*node.parent].push_back(i);
      }
      if (const auto id = Attribute(node, "id")) {
        ids_.emplace(std::string(*id), i);
      }
    }
  }

  [[nodiscard]] Style Inherit(const SvgNode& node, Style style) const {
    if (const auto fill = Attribute(node, "fill")) {
      style.fill = ReadPaint(*fill);
    }
    if (const auto stroke = Attribute(node, "stroke")) {
      style.stroke = ReadPaint(*stroke);
    }
    if (const auto rule = Attribute(node, "fill-rule")) {
      style.fill_rule = ReadRule(*rule);
    }
    if (const auto rule = Attribute(node, "clip-rule")) {
      style.clip_rule = ReadRule(*rule);
    }
    style.fill_opacity = Number(node, "fill-opacity", style.fill_opacity);
    style.stroke_opacity = Number(node, "stroke-opacity", style.stroke_opacity);
    StrokeStyle& line = style.stroke_style;
    line.width = Number(node, "stroke-width", line.width);
    line.miter_limit = Number(node, "stroke-miterlimit", line.miter_limit);
    line.dash_offset = Number(node, "stroke-dashoffset", line.dash_offset);
    if (const auto cap = Attribute(node, "stroke-linecap")) {
      line.cap = ReadCap(*cap);
    }
    if (const auto join = Attribute(node, "stroke-linejoin")) {
      line.join = ReadJoin(*join);
    }
    if (const auto dashes = Attribute(node, "stroke-dasharray")) {
      line.dashes.clear();
      if (*dashes != "none") {
        line.dashes = ParseSvgNumberList(*dashes, dashes->size())
                          .value_or(std::vector<double>());
      }
    }
    return style;
  }

  [[nodiscard]] Paint ReadPaint(std::string_view value) const {
    if (value == "none") {
      return {.kind = PaintKind::kNone, .gradient = 0};
    }
    if (value == "currentColor") {
      return {.kind = PaintKind::kColour, .gradient = 0};
    }
    const auto found = ids_.find(Reference(value));
    if (found == ids_.end()) {
      return {.kind = PaintKind::kNone, .gradient = 0};
    }
    return {.kind = PaintKind::kGradient, .gradient = found->second};
  }

  [[nodiscard]] Style StyleOf(size_t index) const {
    std::vector<size_t> chain;
    for (std::optional<size_t> at = index; at; at = icon_->nodes[*at].parent) {
      chain.push_back(*at);
    }
    std::ranges::reverse(chain);
    Style style;
    for (const size_t at : chain) {
      style = Inherit(icon_->nodes[at], style);
    }
    return style;
  }

  [[nodiscard]] std::optional<size_t> ClipOf(const SvgNode& node) const {
    const auto clip = Attribute(node, "clip-path");
    if (!clip || *clip == "none") {
      return std::nullopt;
    }
    const auto found = ids_.find(Reference(*clip));
    if (found == ids_.end()) {
      return std::nullopt;
    }
    return found->second;
  }

  static bool IsShape(std::string_view element) {
    return element == "path" || element == "rect" || element == "circle" ||
           element == "ellipse" || element == "line" || element == "polyline" ||
           element == "polygon";
  }

  static bool Skipped(std::string_view element) {
    return element == "defs" || element == "clipPath" ||
           element == "linearGradient" || element == "radialGradient" ||
           element == "stop";
  }

  [[nodiscard]] Box UserBox(size_t index, const Transform& transform,
                            int depth) const {
    const SvgNode& node = icon_->nodes[index];
    Box box;
    if (IsShape(node.element)) {
      const auto lines = FlattenCommands(node.commands, transform);
      if (lines.ok()) {
        const Box pixel = BoundsOf(*lines);
        if (pixel.valid) {
          box.Add(base_.Invert({.x = pixel.x0, .y = pixel.y0}));
          box.Add(base_.Invert({.x = pixel.x1, .y = pixel.y1}));
        }
      }
    } else if (!Skipped(node.element) && depth < kMaxDepth) {
      for (const size_t child : children_[index]) {
        box.Add(UserBox(child, transform, depth + 1));
      }
    }
    return box;
  }

  absl::Status Render(size_t index, const Style& parent, Layer& target,
                      int depth) {
    if (depth > kMaxDepth) {
      return absl::ResourceExhaustedError("icon nesting is too deep");
    }
    const SvgNode& node = icon_->nodes[index];
    if (Skipped(node.element)) {
      return absl::OkStatus();
    }
    const Style style = Inherit(node, parent);
    const double opacity = std::clamp(Number(node, "opacity", 1.0), 0.0, 1.0);
    const std::optional<size_t> clip = ClipOf(node);
    const bool layered = opacity < 1 || clip.has_value();
    Layer local;
    if (layered) {
      if (auto status = Charge(); !status.ok()) {
        return status;
      }
      local = NewLayer();
    }
    Layer& destination = layered ? local : target;
    if (IsShape(node.element)) {
      if (auto status = Shape(index, style, destination); !status.ok()) {
        return status;
      }
    } else {
      for (const size_t child : children_[index]) {
        if (auto status = Render(child, style, destination, depth + 1);
            !status.ok()) {
          return status;
        }
      }
    }
    if (!layered) {
      return absl::OkStatus();
    }
    if (clip) {
      absl::StatusOr<Layer> mask =
          ClipMask(*clip, UserBox(index, base_, 0), base_, 0);
      if (!mask.ok()) {
        return mask.status();
      }
      for (size_t i = 0; i < local.size(); ++i) {
        local[i] *= (*mask)[i];
      }
    }
    for (size_t i = 0; i < local.size(); ++i) {
      const auto alpha = static_cast<float>(local[i] * opacity);
      target[i] = alpha + (target[i] * (1 - alpha));
    }
    return absl::OkStatus();
  }

  absl::StatusOr<Layer> ClipShapeCover(size_t child, const Style& clip_style,
                                       const Transform& transform, int depth) {
    const SvgNode& shape = icon_->nodes[child];
    const Style style = Inherit(shape, clip_style);
    absl::StatusOr<std::vector<Polyline>> lines =
        FlattenCommands(shape.commands, transform);
    if (!lines.ok()) {
      return lines.status();
    }
    if (auto status = Charge(); !status.ok()) {
      return status;
    }
    Layer cover;
    ScanRings(FillRings(*lines), style.clip_rule, width_, height_, cover);
    const auto nested = ClipOf(shape);
    if (!nested) {
      return cover;
    }
    const Box pixel = BoundsOf(*lines);
    Box own;
    if (pixel.valid) {
      own.Add(transform.Invert({.x = pixel.x0, .y = pixel.y0}));
      own.Add(transform.Invert({.x = pixel.x1, .y = pixel.y1}));
    }
    absl::StatusOr<Layer> inner = ClipMask(*nested, own, transform, depth + 1);
    if (!inner.ok()) {
      return inner.status();
    }
    for (size_t i = 0; i < cover.size(); ++i) {
      cover[i] *= (*inner)[i];
    }
    return cover;
  }

  absl::StatusOr<Layer> ClipMask(size_t clip, const Box& box,
                                 const Transform& context, int depth) {
    if (depth > kMaxDepth) {
      return absl::ResourceExhaustedError("clip path nesting is too deep");
    }
    const SvgNode& node = icon_->nodes[clip];
    Transform transform = context;
    const auto units = Attribute(node, "clipPathUnits");
    if (units && *units == "objectBoundingBox") {
      if (!box.valid || box.x1 <= box.x0 || box.y1 <= box.y0) {
        if (auto status = Charge(); !status.ok()) {
          return status;
        }
        return NewLayer();
      }
      transform = Transform{.sx = box.x1 - box.x0,
                            .sy = box.y1 - box.y0,
                            .tx = box.x0,
                            .ty = box.y0}
                      .Then(context);
    }
    const Style clip_style = StyleOf(clip);
    Layer mask = NewLayer();
    if (auto status = Charge(); !status.ok()) {
      return status;
    }
    for (const size_t child : children_[clip]) {
      absl::StatusOr<Layer> cover =
          ClipShapeCover(child, clip_style, transform, depth);
      if (!cover.ok()) {
        return cover.status();
      }
      for (size_t i = 0; i < mask.size(); ++i) {
        mask[i] = (*cover)[i] + (mask[i] * (1 - (*cover)[i]));
      }
    }
    if (const auto outer = ClipOf(node)) {
      absl::StatusOr<Layer> inner = ClipMask(*outer, box, context, depth + 1);
      if (!inner.ok()) {
        return inner.status();
      }
      for (size_t i = 0; i < mask.size(); ++i) {
        mask[i] *= (*inner)[i];
      }
    }
    return mask;
  }

  absl::Status Shape(size_t index, const Style& style, Layer& destination) {
    const SvgNode& node = icon_->nodes[index];
    absl::StatusOr<std::vector<Polyline>> lines =
        FlattenCommands(node.commands, base_);
    if (!lines.ok()) {
      return lines.status();
    }
    if (lines->empty()) {
      return absl::OkStatus();
    }
    Box user;
    const Box pixel = BoundsOf(*lines);
    user.Add(base_.Invert({.x = pixel.x0, .y = pixel.y0}));
    user.Add(base_.Invert({.x = pixel.x1, .y = pixel.y1}));
    if (style.fill.kind != PaintKind::kNone) {
      if (auto status = Charge(); !status.ok()) {
        return status;
      }
      Layer cover;
      const PixelBounds bounds =
          ScanRings(FillRings(*lines), style.fill_rule, width_, height_, cover);
      if (auto status = Composite(cover, bounds, style.fill, style.fill_opacity,
                                  user, destination);
          !status.ok()) {
        return status;
      }
    }
    if (style.stroke.kind != PaintKind::kNone) {
      StrokeStyle line = style.stroke_style;
      line.width *= base_.sx;
      line.dash_offset *= base_.sx;
      for (double& dash : line.dashes) {
        dash *= base_.sx;
      }
      absl::StatusOr<Rings> outline = StrokeLines(*lines, line);
      if (!outline.ok()) {
        return outline.status();
      }
      if (auto status = Charge(); !status.ok()) {
        return status;
      }
      Layer cover;
      const PixelBounds bounds =
          ScanRings(*outline, FillRule::kNonZero, width_, height_, cover);
      return Composite(cover, bounds, style.stroke, style.stroke_opacity, user,
                       destination);
    }
    return absl::OkStatus();
  }

  absl::Status Composite(const Layer& cover, const PixelBounds& bounds,
                         const Paint& paint, double opacity, const Box& user,
                         Layer& destination) {
    std::optional<Gradient> gradient;
    if (paint.kind == PaintKind::kGradient) {
      std::vector<size_t> stops;
      for (const size_t child : children_[paint.gradient]) {
        if (icon_->nodes[child].element == "stop") {
          stops.push_back(child);
        }
      }
      absl::StatusOr<Gradient> read =
          ReadGradient(*icon_, stops, paint.gradient);
      if (!read.ok()) {
        return read.status();
      }
      gradient = std::move(*read);
      if (gradient->object_units &&
          (user.x1 <= user.x0 || user.y1 <= user.y0)) {
        return absl::OkStatus();
      }
    }
    if (!gradient) {
      for (int y = bounds.top; y < bounds.bottom; ++y) {
        const size_t start = (static_cast<size_t>(y) * width_) + bounds.left;
        const size_t length = bounds.right - bounds.left;
        const auto under = std::span(destination).subspan(start, length);
        std::ranges::transform(
            std::span(cover).subspan(start, length), under, under.begin(),
            [opacity](float covered, float below) {
              const auto source = static_cast<float>(covered * opacity);
              return source + (below * (1 - source));
            });
      }
      return absl::OkStatus();
    }
    for (int y = bounds.top; y < bounds.bottom; ++y) {
      for (int x = bounds.left; x < bounds.right; ++x) {
        const size_t at = (static_cast<size_t>(y) * width_) + x;
        if (cover[at] <= 0) {
          continue;
        }
        Vec2 point = base_.Invert({.x = x + 0.5, .y = y + 0.5});
        if (gradient->object_units) {
          point = {.x = (point.x - user.x0) / (user.x1 - user.x0),
                   .y = (point.y - user.y0) / (user.y1 - user.y0)};
        }
        const auto source = static_cast<float>(cover[at] * opacity *
                                               GradientAlpha(*gradient, point));
        destination[at] = source + (destination[at] * (1 - source));
      }
    }
    return absl::OkStatus();
  }

  const SvgIcon* icon_;
  int width_;
  int height_;
  Transform base_;
  std::vector<std::vector<size_t>> children_;
  std::map<std::string, size_t, std::less<>> ids_;
  size_t work_ = 0;
};

}

absl::StatusOr<CoverageBitmap> RasteriseIcon(const SvgIcon& icon, int width,
                                             int height) {
  if (width <= 0 || height <= 0 || width > kMaxRasterDimension ||
      height > kMaxRasterDimension) {
    return absl::InvalidArgumentError("icon raster size is out of range");
  }
  if (icon.nodes.empty() || icon.nodes.front().element != "svg" ||
      !(icon.view_box[2] > 0) || !(icon.view_box[3] > 0)) {
    return absl::InvalidArgumentError("icon has no valid root");
  }
  return Rasteriser(icon, width, height).Run();
}

}
