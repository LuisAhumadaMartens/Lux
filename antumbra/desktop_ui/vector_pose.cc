#include "lux/desktop_ui/vector_pose.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {
namespace {

using umbra::theme::AnimationProperty;
using umbra::theme::SvgCommand;
using umbra::theme::SvgIcon;
using umbra::theme::SvgNode;
using umbra::theme::SvgOp;
using umbra::theme::SvgPoint;

constexpr int kLengthSteps = 16;
constexpr double kTrimEpsilon = 1e-6;
constexpr std::string_view kClipId = "lux-motion-clip";

struct Cubic {
  SvgPoint first;
  SvgPoint second;
  SvgPoint end;
};

struct Subpath {
  SvgPoint start{.x = 0, .y = 0};
  std::vector<Cubic> segments;
  bool closed = false;
};

struct Bounds {
  double left = 0;
  double top = 0;
  double right = 0;
  double bottom = 0;
  bool valid = false;

  void Add(const SvgPoint& point) {
    if (!valid) {
      left = right = point.x;
      top = bottom = point.y;
      valid = true;
      return;
    }
    left = std::min(left, point.x);
    top = std::min(top, point.y);
    right = std::max(right, point.x);
    bottom = std::max(bottom, point.y);
  }
};

SvgPoint Lerp(const SvgPoint& from, const SvgPoint& to, double t) {
  return {.x = from.x + ((to.x - from.x) * t),
          .y = from.y + ((to.y - from.y) * t)};
}

SvgCommand Command(SvgOp op, const SvgPoint& end) {
  return {.op = op, .end = end, .control1 = end, .control2 = end};
}

std::vector<Subpath> SubpathsOf(const std::vector<SvgCommand>& commands) {
  std::vector<Subpath> subpaths;
  SvgPoint cursor{.x = 0, .y = 0};
  for (const SvgCommand& command : commands) {
    if (command.op == SvgOp::kMove) {
      subpaths.push_back(
          Subpath{.start = command.end, .segments = {}, .closed = false});
    } else if (subpaths.empty()) {
      continue;
    } else if (command.op == SvgOp::kLine) {
      subpaths.back().segments.push_back(
          Cubic{.first = Lerp(cursor, command.end, 1.0 / 3),
                .second = Lerp(cursor, command.end, 2.0 / 3),
                .end = command.end});
    } else if (command.op == SvgOp::kCubic) {
      subpaths.back().segments.push_back(Cubic{.first = command.control1,
                                               .second = command.control2,
                                               .end = command.end});
    } else {
      subpaths.back().closed = true;
      cursor = subpaths.back().start;
      continue;
    }
    cursor = command.end;
  }
  return subpaths;
}

std::vector<SvgCommand> CommandsOf(const std::vector<Subpath>& subpaths) {
  std::vector<SvgCommand> commands;
  for (const Subpath& subpath : subpaths) {
    commands.push_back(Command(SvgOp::kMove, subpath.start));
    for (const Cubic& segment : subpath.segments) {
      commands.push_back({.op = SvgOp::kCubic,
                          .end = segment.end,
                          .control1 = segment.first,
                          .control2 = segment.second});
    }
    if (subpath.closed) {
      commands.push_back(Command(SvgOp::kClose, subpath.start));
    }
  }
  return commands;
}

std::optional<std::vector<SvgCommand>> Mix(const std::vector<SvgCommand>& from,
                                           const std::vector<SvgCommand>& to,
                                           double amount) {
  std::vector<Subpath> first = SubpathsOf(from);
  const std::vector<Subpath> second = SubpathsOf(to);
  if (first.size() != second.size()) {
    return std::nullopt;
  }
  for (std::size_t i = 0; i < first.size(); ++i) {
    Subpath& out = first[i];
    const Subpath& other = second[i];
    if (out.segments.size() != other.segments.size()) {
      return std::nullopt;
    }
    out.start = Lerp(out.start, other.start, amount);
    for (std::size_t s = 0; s < out.segments.size(); ++s) {
      Cubic& segment = out.segments[s];
      const Cubic& goal = other.segments[s];
      segment.first = Lerp(segment.first, goal.first, amount);
      segment.second = Lerp(segment.second, goal.second, amount);
      segment.end = Lerp(segment.end, goal.end, amount);
    }
  }
  return CommandsOf(first);
}

std::optional<std::string_view> Attribute(const SvgNode& node,
                                          std::string_view name) {
  const auto found = node.attributes.find(name);
  if (found == node.attributes.end()) {
    return std::nullopt;
  }
  return found->second;
}

std::vector<std::string> PartKeys(const SvgIcon& icon) {
  std::vector<std::string> keys(icon.nodes.size());
  std::size_t ordinal = 0;
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    const SvgNode& node = icon.nodes[i];
    if (node.commands.empty()) {
      continue;
    }
    const std::optional<std::string_view> id = Attribute(node, "id");
    keys[i] = id.has_value() ? std::string(*id) : absl::StrCat("#", ordinal);
    ++ordinal;
  }
  return keys;
}

const SvgNode* FindKey(const SvgIcon& icon,
                       const std::vector<std::string>& keys,
                       std::string_view key) {
  for (std::size_t i = 0; i < keys.size(); ++i) {
    if (keys[i] == key) {
      return &icon.nodes[i];
    }
  }
  return nullptr;
}

std::vector<bool> Scope(const SvgIcon& icon, std::string_view part) {
  std::vector<bool> inside(icon.nodes.size(), part.empty());
  if (part.empty()) {
    return inside;
  }
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    const SvgNode& node = icon.nodes[i];
    inside[i] = Attribute(node, "id") == part ||
                (node.parent.has_value() && inside[*node.parent]);
  }
  return inside;
}

std::optional<std::size_t> Top(const SvgIcon& icon, std::string_view part) {
  if (icon.nodes.empty()) {
    return std::nullopt;
  }
  if (part.empty()) {
    return 0;
  }
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    if (Attribute(icon.nodes[i], "id") == part) {
      return i;
    }
  }
  return std::nullopt;
}

void MorphShapes(SvgIcon& icon, const ShapeEdit& edit) {
  if (edit.from == nullptr || edit.to == nullptr) {
    return;
  }
  if (edit.part.empty()) {
    icon = edit.mix < 0.5 ? *edit.from : *edit.to;
  }
  const std::vector<std::string> keys = PartKeys(icon);
  const std::vector<std::string> from_keys = PartKeys(*edit.from);
  const std::vector<std::string> to_keys = PartKeys(*edit.to);
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    if (keys[i].empty() || (!edit.part.empty() && keys[i] != edit.part)) {
      continue;
    }
    const SvgNode* first = FindKey(*edit.from, from_keys, keys[i]);
    const SvgNode* second = FindKey(*edit.to, to_keys, keys[i]);
    if (first == nullptr || second == nullptr) {
      continue;
    }
    if (std::optional<std::vector<SvgCommand>> mixed =
            Mix(first->commands, second->commands, edit.mix)) {
      icon.nodes[i].commands = *std::move(mixed);
    }
  }
}

struct PartMotion {
  std::string part;
  double opacity = 1;
  double move_x = 0;
  double move_y = 0;
  double scale_x = 1;
  double scale_y = 1;
  double rotate = 0;
  std::array<double, 2> scale_origin = {0.5, 0.5};
  std::array<double, 2> rotate_origin = {0.5, 0.5};
};

void MovePart(SvgIcon& icon, const PartMotion& motion) {
  const std::vector<bool> inside = Scope(icon, motion.part);
  const std::optional<std::size_t> top = Top(icon, motion.part);
  if (!top.has_value()) {
    return;
  }
  Bounds bounds;
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    if (!inside[i]) {
      continue;
    }
    for (const SvgCommand& command : icon.nodes[i].commands) {
      if (command.op == SvgOp::kClose) {
        continue;
      }
      bounds.Add(command.end);
      if (command.op == SvgOp::kCubic) {
        bounds.Add(command.control1);
        bounds.Add(command.control2);
      }
    }
  }
  if (motion.opacity < 1) {
    icon.nodes[*top].attributes.insert_or_assign(
        "opacity", absl::StrCat(std::clamp(motion.opacity, 0.0, 1.0)));
  }
  if (!bounds.valid) {
    return;
  }
  const double width = bounds.right - bounds.left;
  const double height = bounds.bottom - bounds.top;
  const SvgPoint scale_at{.x = bounds.left + (width * motion.scale_origin[0]),
                          .y = bounds.top + (height * motion.scale_origin[1])};
  const SvgPoint rotate_at{
      .x = bounds.left + (width * motion.rotate_origin[0]),
      .y = bounds.top + (height * motion.rotate_origin[1])};
  const double angle = motion.rotate * std::numbers::pi / 180;
  const double cosine = std::cos(angle);
  const double sine = std::sin(angle);
  const auto apply = [&](SvgPoint& point) {
    const double scaled_x =
        scale_at.x + ((point.x - scale_at.x) * motion.scale_x);
    const double scaled_y =
        scale_at.y + ((point.y - scale_at.y) * motion.scale_y);
    const double dx = scaled_x - rotate_at.x;
    const double dy = scaled_y - rotate_at.y;
    point = {.x = rotate_at.x + (dx * cosine) - (dy * sine) +
                  (motion.move_x * width),
             .y = rotate_at.y + (dx * sine) + (dy * cosine) +
                  (motion.move_y * height)};
  };
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    if (!inside[i]) {
      continue;
    }
    for (SvgCommand& command : icon.nodes[i].commands) {
      apply(command.end);
      apply(command.control1);
      apply(command.control2);
    }
  }
}

SvgPoint PointOn(const SvgPoint& start, const Cubic& segment, double t) {
  const SvgPoint a = Lerp(start, segment.first, t);
  const SvgPoint b = Lerp(segment.first, segment.second, t);
  const SvgPoint c = Lerp(segment.second, segment.end, t);
  return Lerp(Lerp(a, b, t), Lerp(b, c, t), t);
}

Cubic Head(const SvgPoint& start, const Cubic& segment, double t) {
  const SvgPoint a = Lerp(start, segment.first, t);
  const SvgPoint b = Lerp(segment.first, segment.second, t);
  return Cubic{
      .first = a, .second = Lerp(a, b, t), .end = PointOn(start, segment, t)};
}

Cubic Tail(const Cubic& segment, double t) {
  const SvgPoint b = Lerp(segment.first, segment.second, t);
  const SvgPoint c = Lerp(segment.second, segment.end, t);
  return Cubic{.first = Lerp(b, c, t), .second = c, .end = segment.end};
}

std::array<double, kLengthSteps + 1> Lengths(const SvgPoint& start,
                                             const Cubic& segment) {
  std::array<double, kLengthSteps + 1> lengths{};
  SvgPoint previous = start;
  for (int step = 1; step <= kLengthSteps; ++step) {
    const SvgPoint point =
        PointOn(start, segment, static_cast<double>(step) / kLengthSteps);
    lengths.at(step) = lengths.at(step - 1) +
                       std::hypot(point.x - previous.x, point.y - previous.y);
    previous = point;
  }
  return lengths;
}

double ParameterAt(const std::array<double, kLengthSteps + 1>& lengths,
                   double distance) {
  for (int step = 1; step <= kLengthSteps; ++step) {
    if (distance <= lengths.at(step)) {
      const double span = lengths.at(step) - lengths.at(step - 1);
      const double within =
          span > 0 ? (distance - lengths.at(step - 1)) / span : 0.0;
      return (step - 1 + within) / kLengthSteps;
    }
  }
  return 1;
}

double CloseAndMeasure(std::vector<Subpath>& subpaths) {
  double total = 0;
  for (Subpath& subpath : subpaths) {
    SvgPoint cursor = subpath.start;
    if (subpath.closed && !subpath.segments.empty()) {
      const SvgPoint last = subpath.segments.back().end;
      if (last.x != subpath.start.x || last.y != subpath.start.y) {
        subpath.segments.push_back(
            Cubic{.first = Lerp(last, subpath.start, 1.0 / 3),
                  .second = Lerp(last, subpath.start, 2.0 / 3),
                  .end = subpath.start});
      }
    }
    for (const Cubic& segment : subpath.segments) {
      total += Lengths(cursor, segment).back();
      cursor = segment.end;
    }
  }
  return total;
}

std::vector<SvgCommand> Trimmed(const std::vector<SvgCommand>& commands,
                                double start, double end) {
  std::vector<Subpath> subpaths = SubpathsOf(commands);
  const double total = CloseAndMeasure(subpaths);
  const double from = start * total;
  const double to = end * total;
  std::vector<Subpath> kept;
  double walked = 0;
  for (const Subpath& subpath : subpaths) {
    SvgPoint cursor = subpath.start;
    bool drawing = false;
    for (const Cubic& segment : subpath.segments) {
      const std::array<double, kLengthSteps + 1> lengths =
          Lengths(cursor, segment);
      const double length = lengths.back();
      const double low = std::max(from, walked);
      const double high = std::min(to, walked + length);
      if (high - low > kTrimEpsilon && length > 0) {
        const double t0 = ParameterAt(lengths, low - walked);
        const double t1 = ParameterAt(lengths, high - walked);
        const Cubic head = Head(cursor, segment, t1);
        SvgPoint begin = cursor;
        Cubic piece = head;
        if (t0 > 0 && t1 > 0) {
          begin = PointOn(cursor, segment, t0);
          piece = Tail(head, t0 / t1);
        }
        if (!drawing) {
          kept.push_back(
              Subpath{.start = begin, .segments = {}, .closed = false});
          drawing = true;
        }
        kept.back().segments.push_back(piece);
      } else {
        drawing = false;
      }
      walked += length;
      cursor = segment.end;
    }
  }
  return CommandsOf(kept);
}

void TrimShapes(SvgIcon& icon, const ShapeEdit& edit) {
  const double start = std::clamp(edit.numbers[0], 0.0, 1.0);
  const double end = std::clamp(edit.numbers[1], 0.0, 1.0);
  const double low = std::min(start, end);
  const double high = std::max(start, end);
  if (low <= 0 && high >= 1) {
    return;
  }
  const std::vector<bool> inside = Scope(icon, edit.part);
  const std::size_t count = icon.nodes.size();
  for (std::size_t i = 0; i < count; ++i) {
    if (!inside[i] || icon.nodes[i].commands.empty()) {
      continue;
    }
    SvgNode stroke = icon.nodes[i];
    stroke.attributes.erase("id");
    stroke.attributes.insert_or_assign("fill", "none");
    stroke.commands = Trimmed(stroke.commands, low, high);
    icon.nodes[i].attributes.insert_or_assign("stroke", "none");
    icon.nodes.push_back(std::move(stroke));
  }
}

void SetOnShapes(SvgIcon& icon, std::string_view part, const std::string& name,
                 const std::string& value) {
  const std::vector<bool> inside = Scope(icon, part);
  for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
    if (inside[i] && !icon.nodes[i].commands.empty()) {
      icon.nodes[i].attributes.insert_or_assign(name, value);
    }
  }
}

void SetStop(SvgIcon& icon, const ShapeEdit& edit) {
  std::vector<std::int64_t> seen(icon.nodes.size(), 0);
  for (SvgNode& node : icon.nodes) {
    if (node.element != "stop" || !node.parent.has_value()) {
      continue;
    }
    if (seen[*node.parent]++ != edit.stop) {
      continue;
    }
    if (edit.property == AnimationProperty::kStopOffset) {
      node.attributes.insert_or_assign(
          "offset", absl::StrCat(std::clamp(edit.numbers[0], 0.0, 1.0)));
    } else if (edit.colour.has_value()) {
      node.attributes.insert_or_assign("stop-opacity",
                                       absl::StrCat(edit.colour->alpha));
    }
  }
}

void ClipTo(SvgIcon& icon, const ShapeEdit& edit) {
  const std::optional<std::size_t> top = Top(icon, edit.part);
  if (edit.from == nullptr || edit.to == nullptr || !top.has_value()) {
    return;
  }
  const std::size_t clip = icon.nodes.size();
  SvgNode holder;
  holder.element = "clipPath";
  holder.attributes.emplace("id", std::string(kClipId));
  holder.parent = 0;
  icon.nodes.push_back(std::move(holder));
  const std::vector<std::string> from_keys = PartKeys(*edit.from);
  const std::vector<std::string> to_keys = PartKeys(*edit.to);
  for (std::size_t i = 0; i < edit.from->nodes.size(); ++i) {
    if (from_keys[i].empty()) {
      continue;
    }
    const SvgNode* second = FindKey(*edit.to, to_keys, from_keys[i]);
    SvgNode shape;
    shape.element = "path";
    shape.parent = clip;
    shape.commands = edit.from->nodes[i].commands;
    if (second != nullptr) {
      if (std::optional<std::vector<SvgCommand>> mixed =
              Mix(shape.commands, second->commands, edit.mix)) {
        shape.commands = *std::move(mixed);
      }
    }
    icon.nodes.push_back(std::move(shape));
  }
  icon.nodes[*top].attributes.insert_or_assign(
      "clip-path", absl::StrCat("url(#", kClipId, ")"));
}

SvgIcon Keeping(const SvgIcon& icon, const std::vector<bool>& keep) {
  SvgIcon out = icon;
  for (std::size_t i = 0; i < out.nodes.size(); ++i) {
    const std::optional<std::size_t> parent = out.nodes[i].parent;
    const bool clip =
        parent.has_value() && out.nodes[*parent].element == "clipPath";
    if (!keep[i] && !clip) {
      out.nodes[i].commands.clear();
    }
  }
  return out;
}

PartMotion& MotionOf(std::vector<PartMotion>& motions,
                     const std::string& part) {
  const auto found = std::ranges::find(motions, part, &PartMotion::part);
  if (found != motions.end()) {
    return *found;
  }
  PartMotion motion;
  motion.part = part;
  motions.push_back(std::move(motion));
  return motions.back();
}

}

std::vector<IconLayer> PoseShape(const SvgIcon& base,
                                 std::span<const ShapeEdit> edits) {
  SvgIcon icon = base;
  for (const ShapeEdit& edit : edits) {
    if (edit.property == AnimationProperty::kPath) {
      MorphShapes(icon, edit);
    }
  }
  std::vector<PartMotion> motions;
  std::vector<ShapeEdit> colours;
  for (const ShapeEdit& edit : edits) {
    switch (edit.property) {
      case AnimationProperty::kOpacity:
        MotionOf(motions, edit.part).opacity *= edit.numbers[0];
        break;
      case AnimationProperty::kTranslate: {
        PartMotion& motion = MotionOf(motions, edit.part);
        motion.move_x += edit.numbers[0];
        motion.move_y += edit.numbers[1];
        break;
      }
      case AnimationProperty::kScale: {
        PartMotion& motion = MotionOf(motions, edit.part);
        motion.scale_x *= edit.numbers[0];
        motion.scale_y *= edit.numbers[1];
        motion.scale_origin = edit.origin;
        break;
      }
      case AnimationProperty::kRotate: {
        PartMotion& motion = MotionOf(motions, edit.part);
        motion.rotate += edit.numbers[0];
        motion.rotate_origin = edit.origin;
        break;
      }
      case AnimationProperty::kTrim:
        TrimShapes(icon, edit);
        break;
      case AnimationProperty::kDashOffset:
        SetOnShapes(icon, edit.part, "stroke-dashoffset",
                    absl::StrCat(edit.numbers[0]));
        break;
      case AnimationProperty::kStopColor:
      case AnimationProperty::kStopOffset:
        SetStop(icon, edit);
        break;
      case AnimationProperty::kClip:
        ClipTo(icon, edit);
        break;
      case AnimationProperty::kFill:
      case AnimationProperty::kStroke:
        colours.push_back(edit);
        break;
      case AnimationProperty::kPath:
        break;
    }
  }
  for (const PartMotion& motion : motions) {
    MovePart(icon, motion);
  }
  std::vector<IconLayer> layers;
  std::vector<bool> rest(icon.nodes.size(), true);
  std::vector<IconLayer> coloured;
  for (const ShapeEdit& edit : colours) {
    const std::vector<bool> inside = Scope(icon, edit.part);
    std::vector<bool> only(icon.nodes.size(), false);
    bool any = false;
    for (std::size_t i = 0; i < icon.nodes.size(); ++i) {
      if (inside[i] && rest[i]) {
        only[i] = true;
        rest[i] = false;
        any = true;
      }
    }
    if (any) {
      coloured.push_back(IconLayer{
          .shape = std::make_shared<const SvgIcon>(Keeping(icon, only)),
          .colour = edit.colour});
    }
  }
  layers.push_back(
      IconLayer{.shape = std::make_shared<const SvgIcon>(
                    coloured.empty() ? std::move(icon) : Keeping(icon, rest)),
                .colour = std::nullopt});
  layers.insert(layers.end(), std::make_move_iterator(coloured.begin()),
                std::make_move_iterator(coloured.end()));
  return layers;
}

}
