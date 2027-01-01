#include "svg_path.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

void SkipSpace(std::string_view& input) {
  const auto first = input.find_first_not_of(" \n\r\t");
  input.remove_prefix(std::min(first, input.size()));
}

bool ConsumeDigits(std::string_view& input) {
  const auto count =
      std::min(input.find_first_not_of("0123456789"), input.size());
  input.remove_prefix(count);
  return count != 0;
}

void ConsumeSign(std::string_view& input) {
  if (input.starts_with('-') || input.starts_with('+')) {
    input.remove_prefix(1);
  }
}

bool Finite(SvgPoint point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

SvgPoint Add(SvgPoint a, SvgPoint b) {
  return {.x = a.x + b.x, .y = a.y + b.y};
}

SvgPoint Scale(SvgPoint point, double factor) {
  return {.x = point.x * factor, .y = point.y * factor};
}

SvgPoint Reflect(SvgPoint point, SvgPoint centre) {
  return {.x = centre.x + (centre.x - point.x),
          .y = centre.y + (centre.y - point.y)};
}

SvgPoint QuadraticHandle(SvgPoint end, SvgPoint control) {
  return {.x = std::lerp(end.x, control.x, 2.0 / 3.0),
          .y = std::lerp(end.y, control.y, 2.0 / 3.0)};
}

absl::Status LimitError() {
  return absl::ResourceExhaustedError("SVG path command limit exceeded");
}

absl::Status GeometryError() {
  return absl::InvalidArgumentError("SVG path coordinates out of range");
}

absl::Status Emit(std::vector<SvgCommand>& commands, size_t limit,
                  SvgCommand command) {
  if (commands.size() >= limit) {
    return LimitError();
  }
  if (!Finite(command.end) || !Finite(command.control1) ||
      !Finite(command.control2)) {
    return GeometryError();
  }
  commands.push_back(command);
  return absl::OkStatus();
}

struct Ellipse {
  SvgPoint radii;
  double cosine;
  double sine;

  [[nodiscard]] SvgPoint Map(SvgPoint unit) const {
    const SvgPoint scaled{.x = unit.x * radii.x, .y = unit.y * radii.y};
    return {.x = (cosine * scaled.x) - (sine * scaled.y),
            .y = (sine * scaled.x) + (cosine * scaled.y)};
  }

  [[nodiscard]] SvgPoint Tangent(double angle) const {
    return Map({.x = -std::sin(angle), .y = std::cos(angle)});
  }
};

SvgPoint Rounded(SvgPoint point) {
  constexpr double kScale = 1e9;
  const auto round = [](double value) {
    const double scaled = std::round(value * kScale);
    return std::isfinite(scaled) ? (scaled / kScale) + 0.0 : value;
  };
  return {.x = round(point.x), .y = round(point.y)};
}

struct ArcAngles {
  double start;
  double extent;
};

std::optional<ArcAngles> FitArc(Ellipse& ellipse, SvgPoint start, SvgPoint end,
                                bool large_arc, bool sweep) {
  const SvgPoint half_chord{.x = (start.x - end.x) * 0.5,
                            .y = (start.y - end.y) * 0.5};
  const SvgPoint unit{
      .x = (ellipse.cosine * half_chord.x + ellipse.sine * half_chord.y) /
           ellipse.radii.x,
      .y = (-ellipse.sine * half_chord.x + ellipse.cosine * half_chord.y) /
           ellipse.radii.y};
  double length = std::hypot(unit.x, unit.y);
  if (!std::isfinite(length) || length == 0) {
    return std::nullopt;
  }
  const SvgPoint direction{.x = unit.x / length, .y = unit.y / length};
  if (length > 1) {
    ellipse.radii = Scale(ellipse.radii, length);
    length = 1;
  }
  const double offset =
      (large_arc == sweep ? -1 : 1) * std::sqrt((1 - length) * (1 + length));
  const double start_angle =
      std::atan2((length * direction.y) + (offset * direction.x),
                 (length * direction.x) - (offset * direction.y));
  const double minor = 2 * std::asin(length);
  const double extent = large_arc ? (2 * std::numbers::pi) - minor : minor;
  return ArcAngles{.start = start_angle, .extent = sweep ? extent : -extent};
}

std::optional<size_t> ArgumentCount(char command) {
  switch (command) {
    case 'Z':
      return 0;
    case 'H':
    case 'V':
      return 1;
    case 'M':
    case 'L':
    case 'T':
      return 2;
    case 'Q':
    case 'S':
      return 4;
    case 'C':
      return 6;
    case 'A':
      return 7;
    default:
      return std::nullopt;
  }
}

using Arguments = std::array<double, 7>;

bool ReadArguments(std::string_view& data, char command, size_t count,
                   bool repeated, Arguments& args) {
  for (size_t i = 0; i < count; ++i) {
    SkipSpace(data);
    if ((repeated || i != 0) && data.starts_with(',')) {
      data.remove_prefix(1);
      SkipSpace(data);
    }
    if (command == 'A' && (i == 3 || i == 4)) {
      if (!data.starts_with('0') && !data.starts_with('1')) {
        return false;
      }
      args.at(i) = data.front() == '1' ? 1.0 : 0.0;
      data.remove_prefix(1);
    } else {
      auto value = ReadSvgNumber(data);
      if (!value) {
        return false;
      }
      args.at(i) = *value;
    }
  }
  return true;
}

class PathBuilder {
 public:
  explicit PathBuilder(size_t limit) : limit_(limit) {}

  absl::Status Apply(char command, bool relative, const Arguments& args) {
    const SvgPoint origin = relative ? current_ : SvgPoint{};
    const auto point = [&](size_t i) {
      return Add(origin, SvgPoint{.x = args.at(i), .y = args.at(i + 1)});
    };
    SvgCommand next{
        .op = SvgOp::kLine, .end = current_, .control1 = {}, .control2 = {}};
    switch (command) {
      case 'M':
        next = {.op = SvgOp::kMove,
                .end = point(0),
                .control1 = {},
                .control2 = {}};
        start_ = next.end;
        break;
      case 'Z':
        next = {
            .op = SvgOp::kClose, .end = start_, .control1 = {}, .control2 = {}};
        break;
      case 'H':
        next.end.x = origin.x + args[0];
        break;
      case 'V':
        next.end.y = origin.y + args[0];
        break;
      case 'L':
        next.end = point(0);
        break;
      case 'Q':
      case 'T': {
        const bool smooth = command == 'T';
        const auto quad = smooth ? Reflected('Q', 'T') : point(0);
        const auto end = point(smooth ? 0 : 2);
        next = {.op = SvgOp::kCubic,
                .end = end,
                .control1 = QuadraticHandle(current_, quad),
                .control2 = QuadraticHandle(end, quad)};
        control_ = quad;
        break;
      }
      case 'C':
      case 'S': {
        const bool smooth = command == 'S';
        next = {.op = SvgOp::kCubic,
                .end = point(smooth ? 2 : 4),
                .control1 = smooth ? Reflected('C', 'S') : point(0),
                .control2 = point(smooth ? 0 : 2)};
        control_ = next.control2;
        break;
      }
      case 'A': {
        const auto end = point(5);
        auto status = AppendSvgArc(commands_, limit_, current_,
                                   {.x = args[0], .y = args[1]}, args[2],
                                   args[3] != 0, args[4] != 0, end);
        previous_ = command;
        current_ = end;
        return status;
      }
      default:
        return absl::InvalidArgumentError("Unknown SVG path command");
    }
    previous_ = command;
    current_ = next.end;
    return Emit(commands_, limit_, next);
  }

  std::vector<SvgCommand> Finish() && { return std::move(commands_); }

 private:
  [[nodiscard]] SvgPoint Reflected(char first, char second) const {
    return previous_ == first || previous_ == second
               ? Reflect(control_, current_)
               : current_;
  }

  size_t limit_;
  std::vector<SvgCommand> commands_;
  SvgPoint current_{};
  SvgPoint start_{};
  SvgPoint control_{};
  char previous_ = 0;
};

}

std::optional<double> ReadSvgNumber(std::string_view& input) {
  auto rest = input;
  ConsumeSign(rest);
  const bool integer = ConsumeDigits(rest);
  bool fraction = false;
  if (rest.starts_with('.')) {
    rest.remove_prefix(1);
    fraction = ConsumeDigits(rest);
  }
  if (!integer && !fraction) {
    return std::nullopt;
  }
  if (rest.starts_with('e') || rest.starts_with('E')) {
    rest.remove_prefix(1);
    ConsumeSign(rest);
    if (!ConsumeDigits(rest)) {
      return std::nullopt;
    }
  }
  double value = 0;
  if (!absl::SimpleAtod(input.substr(0, input.size() - rest.size()), &value) ||
      !std::isfinite(value)) {
    return std::nullopt;
  }
  input = rest;
  return value;
}

absl::Status AppendSvgArc(std::vector<SvgCommand>& commands, size_t limit,
                          SvgPoint start, SvgPoint radii, double rotation,
                          bool large_arc, bool sweep, SvgPoint end) {
  if (!Finite(start) || !Finite(end) || !Finite(radii) || radii.x < 0 ||
      radii.y < 0) {
    return GeometryError();
  }
  if (start.x == end.x && start.y == end.y) {
    return absl::OkStatus();
  }
  if (radii.x == 0 || radii.y == 0) {
    return Emit(
        commands, limit,
        {.op = SvgOp::kLine, .end = end, .control1 = {}, .control2 = {}});
  }
  const double phi = std::remainder(rotation, 360.0) * (std::numbers::pi / 180);
  Ellipse ellipse{
      .radii = radii, .cosine = std::cos(phi), .sine = std::sin(phi)};
  const auto angles = FitArc(ellipse, start, end, large_arc, sweep);
  if (!angles || !Finite(ellipse.radii)) {
    return GeometryError();
  }

  constexpr double kInterpolationTolerance = 0.005;
  const double max_radius = std::max(ellipse.radii.x, ellipse.radii.y);
  const double max_step = std::min(
      std::numbers::pi / 2,
      std::sqrt(std::sqrt(384 * kInterpolationTolerance / max_radius)));
  const double count =
      std::max(1.0, std::ceil(std::abs(angles->extent) / max_step));
  if (commands.size() >= limit ||
      count > static_cast<double>(
                  std::min(kMaxSvgCommands, limit - commands.size()))) {
    return LimitError();
  }
  const auto segments = static_cast<size_t>(count);
  const double step = angles->extent / count;
  auto current = start;
  for (size_t i = 0; i < segments; ++i) {
    const double delta = static_cast<double>(i + 1) * step;
    const double angle = angles->start + delta;
    const auto point =
        i + 1 == segments
            ? end
            : Rounded(
                  Add(start, Scale(ellipse.Tangent(angles->start + (delta / 2)),
                                   2 * std::sin(delta / 2))));
    const auto first =
        Rounded(Add(current, Scale(ellipse.Tangent(angle - step), step / 3)));
    const auto second =
        Rounded(Add(point, Scale(ellipse.Tangent(angle), -step / 3)));
    const auto status = Emit(commands, limit,
                             {.op = SvgOp::kCubic,
                              .end = point,
                              .control1 = first,
                              .control2 = second});
    if (!status.ok()) {
      return status;
    }
    current = point;
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<SvgCommand>> ParseSvgPath(
    std::string_view data, size_t remaining,
    size_t& source_commands_remaining) {
  PathBuilder path(remaining);
  char implicit = 0;
  bool first = true;
  SkipSpace(data);
  while (!data.empty()) {
    const bool repeated = !absl::ascii_isalpha(data.front());
    const char letter = repeated ? implicit : data.front();
    if (!repeated) {
      data.remove_prefix(1);
    }
    const char command = absl::ascii_toupper(letter);
    const auto count = ArgumentCount(command);
    if (!count || (first && command != 'M')) {
      return absl::InvalidArgumentError(
          "Invalid SVG path command or missing moveto");
    }
    if (source_commands_remaining == 0) {
      return LimitError();
    }
    --source_commands_remaining;
    const bool relative = absl::ascii_islower(letter);
    Arguments args{};
    if (!ReadArguments(data, command, *count, repeated, args)) {
      return absl::InvalidArgumentError("Invalid SVG path arguments");
    }
    auto status = path.Apply(command, relative, args);
    if (!status.ok()) {
      return status;
    }
    implicit = letter;
    if (command == 'Z') {
      implicit = 0;
    } else if (command == 'M') {
      implicit = relative ? 'l' : 'L';
    }
    first = false;
    SkipSpace(data);
  }
  return std::move(path).Finish();
}

}
