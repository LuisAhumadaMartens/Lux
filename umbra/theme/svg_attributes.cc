#include "svg_attributes.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "svg_shape.h"

namespace umbra::theme {
namespace {

bool OneOf(std::string_view value,
           std::initializer_list<std::string_view> choices) {
  return std::ranges::find(choices, value) != choices.end();
}

bool Identifier(std::string_view value) {
  auto letter = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  };
  return !value.empty() && letter(value.front()) &&
         std::ranges::all_of(value, [letter](char c) {
           return letter(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
         });
}

bool LocalReference(std::string_view value) {
  return value.starts_with("url(#") && value.ends_with(')') &&
         Identifier(value.substr(5, value.size() - 6));
}

bool GeometryAttribute(std::string_view element, std::string_view name) {
  if (element == "path") {
    return name == "d";
  }
  if (element == "rect") {
    return OneOf(name, {"x", "y", "width", "height", "rx", "ry"});
  }
  if (element == "ellipse") {
    return OneOf(name, {"cx", "cy", "rx", "ry"});
  }
  if (element == "circle") {
    return OneOf(name, {"cx", "cy", "r"});
  }
  if (element == "line") {
    return OneOf(name, {"x1", "y1", "x2", "y2"});
  }
  return OneOf(element, {"polygon", "polyline"}) && name == "points";
}

std::optional<double> LengthOrPercent(std::string_view value) {
  if (value.ends_with('%')) {
    auto number = ParseSvgNumber(value.substr(0, value.size() - 1));
    if (number) {
      return *number / 100;
    }
    return std::nullopt;
  }
  return ParseSvgNumber(value);
}

bool GradientAttribute(std::string_view element, std::string_view name,
                       std::string_view value) {
  if (name == "gradientUnits") {
    return OneOf(value, {"userSpaceOnUse", "objectBoundingBox"});
  }
  if (name == "spreadMethod") {
    return OneOf(value, {"pad", "repeat", "reflect"});
  }
  if (element == "linearGradient") {
    return OneOf(name, {"x1", "y1", "x2", "y2"}) &&
           LengthOrPercent(value).has_value();
  }
  if (OneOf(name, {"cx", "cy", "fx", "fy"})) {
    return LengthOrPercent(value).has_value();
  }
  if (OneOf(name, {"r", "fr"})) {
    const auto radius = LengthOrPercent(value);
    return radius && *radius >= 0;
  }
  return false;
}

bool UnitInterval(std::string_view value) {
  const auto number = LengthOrPercent(value);
  return number && *number >= 0 && *number <= 1;
}

bool Presentation(std::string_view name, std::string_view value) {
  if (OneOf(name, {"fill", "stroke"})) {
    return OneOf(value, {"currentColor", "none"}) || LocalReference(value);
  }
  if (name == "clip-path") {
    return value == "none" || LocalReference(value);
  }
  if (OneOf(name, {"fill-rule", "clip-rule"})) {
    return OneOf(value, {"evenodd", "nonzero"});
  }
  if (name == "stroke-linecap") {
    return OneOf(value, {"butt", "round", "square"});
  }
  if (name == "stroke-linejoin") {
    return OneOf(value, {"round", "bevel", "miter"});
  }
  if (OneOf(name, {"stroke-width", "stroke-miterlimit", "stroke-dashoffset"})) {
    const auto number = ParseSvgNumber(value);
    return number && (name == "stroke-dashoffset" ||
                      *number >= (name == "stroke-miterlimit" ? 1 : 0));
  }
  if (name == "stroke-dasharray") {
    if (value == "none") {
      return true;
    }
    auto numbers = ParseSvgNumberList(value, value.size());
    return numbers && !numbers->empty() &&
           std::ranges::all_of(*numbers, [](double n) { return n >= 0; });
  }
  return OneOf(name, {"opacity", "fill-opacity", "stroke-opacity"}) &&
         UnitInterval(value);
}

bool Allowed(std::string_view element, std::string_view name,
             std::string_view value) {
  if (name == "id") {
    return Identifier(value) && !OneOf(value, {"airplay", "cast"});
  }
  if (name == "data-token") {
    return (IsSvgShape(element) || element == "stop") && Identifier(value);
  }
  if (element == "svg") {
    if (name == "viewBox") {
      return true;
    }
    if (name == "xmlns") {
      return value == "http://www.w3.org/2000/svg";
    }
  }
  if (IsSvgGradient(element)) {
    return GradientAttribute(element, name, value);
  }
  if (element == "stop") {
    if (name == "stop-color") {
      return value == "currentColor";
    }
    return OneOf(name, {"offset", "stop-opacity"}) && UnitInterval(value);
  }
  if (element == "clipPath" && name == "clipPathUnits") {
    return OneOf(value, {"userSpaceOnUse", "objectBoundingBox"});
  }
  if (GeometryAttribute(element, name)) {
    return true;
  }
  return (IsSvgShape(element) ||
          OneOf(element, {"svg", "g", "defs", "clipPath"})) &&
         Presentation(name, value);
}

}

bool IsSvgShape(std::string_view element) {
  return OneOf(element, {"path", "rect", "circle", "ellipse", "line",
                         "polyline", "polygon"});
}

bool IsSvgGradient(std::string_view element) {
  return OneOf(element, {"linearGradient", "radialGradient"});
}

bool IsSvgChild(std::string_view parent, std::string_view child) {
  if (parent.empty()) {
    return child == "svg";
  }
  if (IsSvgGradient(parent)) {
    return child == "stop";
  }
  if (parent == "clipPath") {
    return IsSvgShape(child);
  }
  return OneOf(parent, {"svg", "g", "defs"}) &&
         (IsSvgShape(child) || IsSvgGradient(child) ||
          OneOf(child, {"clipPath", "defs", "g"}));
}

absl::Status CheckSvgAttribute(std::string_view element, std::string_view name,
                               std::string_view value) {
  if (Allowed(element, name, value)) {
    return absl::OkStatus();
  }
  return absl::InvalidArgumentError(
      absl::StrCat("invalid SVG attribute ", name, " on ", element));
}

}
