#include "svg_shape.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "svg_path.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

namespace {

void SkipWhitespace(std::string_view& input) {
  input.remove_prefix(
      std::min(input.size(), input.find_first_not_of(" \t\n\r")));
}

class NumberList {
 public:
  explicit NumberList(std::string_view input) : input_(input) {
    SkipWhitespace(input_);
  }

  [[nodiscard]] bool Empty() const { return input_.empty(); }

  std::optional<double> Next() {
    const auto value = ReadSvgNumber(input_);
    if (!value.has_value()) {
      return std::nullopt;
    }
    const size_t before = input_.size();
    SkipWhitespace(input_);
    if (input_.starts_with(',')) {
      input_.remove_prefix(1);
      SkipWhitespace(input_);
      if (input_.empty()) {
        return std::nullopt;
      }
    } else if (!input_.empty() && input_.size() == before) {
      return std::nullopt;
    }
    return value;
  }

 private:
  std::string_view input_;
};

class ShapeReader {
 public:
  ShapeReader(const SvgAttributes& attributes, size_t remaining)
      : attributes_(&attributes), limit_(remaining) {}

  absl::StatusOr<std::vector<SvgCommand>> Read(std::string_view element) {
    if (element == "rect") {
      Rectangle();
    } else if (element == "circle" || element == "ellipse") {
      Ellipse(element == "circle");
    } else if (element == "line") {
      Add(SvgOp::kMove, {.x = Number("x1"), .y = Number("y1")});
      Add(SvgOp::kLine, {.x = Number("x2"), .y = Number("y2")});
    } else if (element == "polygon" || element == "polyline") {
      Points(element == "polygon");
    } else {
      return absl::InvalidArgumentError(
          absl::StrCat("unknown SVG shape ", element));
    }
    if (!status_.ok()) {
      return status_;
    }
    return std::move(commands_);
  }

 private:
  double Number(std::string_view name, bool nonnegative = false,
                double fallback = 0) {
    const auto found = attributes_->find(name);
    if (found == attributes_->end()) {
      return fallback;
    }
    const auto value = ParseSvgNumber(found->second);
    if (!value.has_value() || (nonnegative && *value < 0)) {
      status_.Update(absl::InvalidArgumentError(
          absl::StrCat("invalid SVG attribute ", name)));
      return 0;
    }
    return *value;
  }

  SvgPoint Radii() {
    const double rx = Number("rx", true);
    const double ry = Number("ry", true, rx);
    return {.x = attributes_->contains("rx") ? rx : ry, .y = ry};
  }

  void Add(SvgOp op, SvgPoint end) {
    if (!status_.ok()) {
      return;
    }
    if (commands_.size() == limit_) {
      status_ = absl::ResourceExhaustedError(
          "SVG icon exceeds the 4096-command limit");
    } else if (!std::isfinite(end.x) || !std::isfinite(end.y)) {
      status_ = absl::InvalidArgumentError("SVG shape coordinate overflow");
    } else {
      commands_.push_back(
          {.op = op, .end = end, .control1 = {}, .control2 = {}});
    }
  }

  void Corner(SvgPoint radii, SvgPoint end) {
    if (status_.ok() && radii.x > 0 && radii.y > 0) {
      status_ = AppendSvgArc(commands_, limit_, commands_.back().end, radii, 0,
                             false, true, end);
    }
  }

  void Rectangle() {
    const double x = Number("x");
    const double y = Number("y");
    const double width = Number("width", true);
    const double height = Number("height", true);
    auto radii = Radii();
    if (width == 0 || height == 0) {
      return;
    }
    if (radii.x == 0 || radii.y == 0) {
      radii = {};
    }
    radii.x = std::min(radii.x, width / 2);
    radii.y = std::min(radii.y, height / 2);
    const double right = x + width;
    const double bottom = y + height;
    const SvgPoint start{.x = x + radii.x, .y = y};
    Add(SvgOp::kMove, start);
    Add(SvgOp::kLine, {.x = right - radii.x, .y = y});
    Corner(radii, {.x = right, .y = y + radii.y});
    Add(SvgOp::kLine, {.x = right, .y = bottom - radii.y});
    Corner(radii, {.x = right - radii.x, .y = bottom});
    Add(SvgOp::kLine, {.x = x + radii.x, .y = bottom});
    Corner(radii, {.x = x, .y = bottom - radii.y});
    if (radii.x > 0) {
      Add(SvgOp::kLine, {.x = x, .y = y + radii.y});
      Corner(radii, start);
    }
    Add(SvgOp::kClose, start);
  }

  void Ellipse(bool circle) {
    const double cx = Number("cx");
    const double cy = Number("cy");
    SvgPoint radii{};
    if (circle) {
      radii.x = Number("r", true);
      radii.y = radii.x;
    } else {
      radii = Radii();
    }
    if (radii.x == 0 || radii.y == 0) {
      return;
    }
    const SvgPoint start{.x = cx + radii.x, .y = cy};
    Add(SvgOp::kMove, start);
    Corner(radii, {.x = cx, .y = cy + radii.y});
    Corner(radii, {.x = cx - radii.x, .y = cy});
    Corner(radii, {.x = cx, .y = cy - radii.y});
    Corner(radii, start);
    Add(SvgOp::kClose, start);
  }

  void Points(bool closed) {
    const auto found = attributes_->find("points");
    if (found == attributes_->end()) {
      return;
    }
    NumberList list(found->second);
    while (status_.ok() && !list.Empty()) {
      const auto x = list.Next();
      const auto y = list.Next();
      if (!x.has_value() || !y.has_value()) {
        status_ =
            absl::InvalidArgumentError("invalid SVG points coordinate pair");
        return;
      }
      Add(commands_.empty() ? SvgOp::kMove : SvgOp::kLine, {.x = *x, .y = *y});
    }
    if (closed && !commands_.empty()) {
      Add(SvgOp::kClose, commands_.front().end);
    }
  }

  const SvgAttributes* attributes_;
  size_t limit_;
  absl::Status status_;
  std::vector<SvgCommand> commands_;
};

}

std::optional<double> ParseSvgNumber(std::string_view input) {
  SkipWhitespace(input);
  const auto value = ReadSvgNumber(input);
  SkipWhitespace(input);
  return input.empty() ? value : std::nullopt;
}

std::optional<std::vector<double>> ParseSvgNumberList(std::string_view input,
                                                      size_t max_values) {
  NumberList list(input);
  std::vector<double> values;
  while (!list.Empty()) {
    const auto value = list.Next();
    if (!value.has_value() || values.size() == max_values) {
      return std::nullopt;
    }
    values.push_back(*value);
  }
  return values;
}

absl::StatusOr<std::vector<SvgCommand>> NormaliseSvgShape(
    std::string_view element, const SvgAttributes& attributes, size_t remaining,
    size_t& source_commands_remaining) {
  if (element == "path") {
    const auto found = attributes.find("d");
    if (found == attributes.end()) {
      return std::vector<SvgCommand>();
    }
    return ParseSvgPath(found->second, remaining, source_commands_remaining);
  }
  return ShapeReader(attributes, remaining).Read(element);
}

}
