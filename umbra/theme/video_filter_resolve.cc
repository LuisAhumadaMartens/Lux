#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "penumbra/interface/port_types.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/resolver.h"

namespace umbra::theme {
namespace {

std::optional<penumbra::VideoFilterKind> FilterKind(std::string_view name) {
  using Kind = penumbra::VideoFilterKind;
  constexpr std::array<std::pair<std::string_view, Kind>, 7> kKinds = {
      {{"brightness", Kind::kBrightness},
       {"contrast", Kind::kContrast},
       {"saturate", Kind::kSaturate},
       {"tint", Kind::kTint},
       {"opacity", Kind::kOpacity},
       {"vignette", Kind::kVignette},
       {"noise", Kind::kNoise}}};
  for (const auto& [text, kind] : kKinds) {
    if (text == name) {
      return kind;
    }
  }
  return std::nullopt;
}

std::optional<double> Parameter(const ResolvedFilterOperation& operation,
                                const char* name) {
  const auto found = operation.parameters.find(name);
  if (found == operation.parameters.end()) {
    return std::nullopt;
  }
  return found->second;
}

void AddOperation(const ResolvedFilterOperation& operation, Palette palette,
                  PortFilterStack& stack) {
  if (operation.op == "blur") {
    if (const std::optional<double> radius =
            Parameter(operation, "radius_px")) {
      stack.blur_radius_px = radius;
    }
    stack.filter.blur_percent = static_cast<float>(
        Parameter(operation, "radius_percent").value_or(0.0));
    return;
  }
  const std::optional<penumbra::VideoFilterKind> kind =
      FilterKind(operation.op);
  penumbra::VideoFilterStack& filter = stack.filter;
  if (!kind.has_value() ||
      filter.operation_count >= penumbra::kMaxVideoFilterOperations) {
    return;
  }
  penumbra::VideoFilterOperation& target =
      filter.operations.at(filter.operation_count);
  target.kind = *kind;
  target.amount =
      static_cast<float>(Parameter(operation, "amount").value_or(1.0));
  if (*kind == penumbra::VideoFilterKind::kTint) {
    const auto colour = operation.colours.find("color");
    if (colour == operation.colours.end()) {
      return;
    }
    target.colour = ToVideoColour(colour->second, palette);
  }
  ++filter.operation_count;
}

}

penumbra::VideoColour ToVideoColour(const Rgba& colour, Palette palette) {
  constexpr double kMaxChannel = 255.0;
  const auto channel = [](double value) {
    return static_cast<uint8_t>(
        std::lround(std::clamp(value, 0.0, 1.0) * kMaxChannel));
  };
  const Rgba rgba = ToExtendedSrgb(colour, palette);
  return penumbra::VideoColour{.red = channel(rgba.red),
                               .green = channel(rgba.green),
                               .blue = channel(rgba.blue),
                               .alpha = channel(rgba.alpha)};
}

PortFilterStack ToVideoFilterStack(const ResolvedFilterStack& stack,
                                   Palette palette) {
  PortFilterStack result;
  for (const ResolvedFilterOperation& operation : stack.operations) {
    AddOperation(operation, palette, result);
  }
  return result;
}

}
