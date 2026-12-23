#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "svg_attributes.h"
#include "svg_shape.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr auto kGeometry = std::to_array<std::string_view>(
    {"d", "x", "y", "width", "height", "rx", "ry", "cx", "cy", "r", "x1", "y1",
     "x2", "y2", "points"});
constexpr auto kScalars = std::to_array<std::string_view>(
    {"stroke-width", "stroke-miterlimit", "stroke-dashoffset", "opacity",
     "fill-opacity", "stroke-opacity", "offset", "stop-opacity"});
constexpr auto kLengths = std::to_array<std::string_view>(
    {"x1", "y1", "x2", "y2", "cx", "cy", "fx", "fy", "r", "fr"});

template <size_t N>
bool Contains(const std::array<std::string_view, N>& names,
              std::string_view name) {
  return std::ranges::find(names, name) != names.end();
}

std::string FormatNumber(double value) {
  if (value == 0 || !std::isfinite(value)) {
    return "0";
  }
  std::array<char, 40> buffer{};
  const auto encoded =
      std::to_chars(buffer.data(), std::to_address(buffer.end()), value);
  return encoded.ec == std::errc() ? std::string(buffer.data(), encoded.ptr)
                                   : std::string("0");
}

std::string FormatLength(std::string_view value) {
  const bool percent = value.ends_with('%');
  const std::optional<double> number =
      ParseSvgNumber(percent ? value.substr(0, value.size() - 1) : value);
  if (!number.has_value()) {
    return std::string(value);
  }
  return absl::StrCat(FormatNumber(*number), percent ? "%" : "");
}

std::string FormatDashArray(std::string_view value) {
  const std::optional<std::vector<double>> numbers =
      ParseSvgNumberList(value, value.size());
  if (!numbers.has_value() || numbers->empty()) {
    return std::string(value);
  }
  std::vector<std::string> parts;
  parts.reserve(numbers->size());
  for (const double number : *numbers) {
    parts.push_back(FormatNumber(number));
  }
  return absl::StrJoin(parts, ",");
}

std::string FormatPath(const std::vector<SvgCommand>& commands) {
  std::vector<std::string> parts;
  parts.reserve(commands.size());
  const auto point = [](const SvgPoint& at) {
    return absl::StrCat(FormatNumber(at.x), " ", FormatNumber(at.y));
  };
  for (const SvgCommand& command : commands) {
    switch (command.op) {
      case SvgOp::kMove:
        parts.push_back(absl::StrCat("M", point(command.end)));
        break;
      case SvgOp::kLine:
        parts.push_back(absl::StrCat("L", point(command.end)));
        break;
      case SvgOp::kCubic:
        parts.push_back(absl::StrCat("C", point(command.control1), " ",
                                     point(command.control2), " ",
                                     point(command.end)));
        break;
      case SvgOp::kClose:
        parts.emplace_back("Z");
        break;
    }
  }
  return absl::StrJoin(parts, " ");
}

std::string Escape(std::string_view value) {
  return absl::StrReplaceAll(
      value, {{"&", "&amp;"}, {"<", "&lt;"}, {">", "&gt;"}, {"\"", "&quot;"}});
}

std::string AttributeText(const SvgIcon& icon, const SvgNode& node,
                          const std::string& name, const std::string& value) {
  if (node.element == "svg" && name == "viewBox") {
    return absl::StrJoin(
        {FormatNumber(icon.view_box[0]), FormatNumber(icon.view_box[1]),
         FormatNumber(icon.view_box[2]), FormatNumber(icon.view_box[3])},
        " ");
  }
  if (Contains(kScalars, name) ||
      (Contains(kLengths, name) && !IsSvgShape(node.element))) {
    return FormatLength(value);
  }
  if (name == "stroke-dasharray" && value != "none") {
    return FormatDashArray(value);
  }
  return value;
}

}

absl::StatusOr<std::string> WriteSvgIcon(const SvgIcon& icon) {
  if (icon.nodes.empty()) {
    return absl::InvalidArgumentError("an SVG icon has a root element");
  }
  std::string text;
  std::vector<size_t> open;
  for (size_t index = 0; index < icon.nodes.size(); ++index) {
    const SvgNode& node = icon.nodes[index];
    while (!open.empty() &&
           (!node.parent.has_value() || open.back() != *node.parent)) {
      absl::StrAppend(&text, "</", icon.nodes[open.back()].element, ">");
      open.pop_back();
    }
    const bool shape = IsSvgShape(node.element);
    const std::string element = shape ? "path" : node.element;
    absl::StrAppend(&text, "<", element);
    if (shape && !node.commands.empty()) {
      absl::StrAppend(&text, " d=\"", FormatPath(node.commands), "\"");
    }
    for (const auto& [name, value] : node.attributes) {
      if (shape && Contains(kGeometry, name)) {
        continue;
      }
      absl::StrAppend(&text, " ", name, "=\"",
                      Escape(AttributeText(icon, node, name, value)), "\"");
    }
    const bool parent =
        index + 1 < icon.nodes.size() && icon.nodes[index + 1].parent == index;
    if (parent) {
      absl::StrAppend(&text, ">");
      open.push_back(index);
    } else {
      absl::StrAppend(&text, "/>");
    }
  }
  while (!open.empty()) {
    absl::StrAppend(&text, "</", icon.nodes[open.back()].element, ">");
    open.pop_back();
  }
  return text;
}

}
