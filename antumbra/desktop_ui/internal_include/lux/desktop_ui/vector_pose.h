#ifndef LUX_DESKTOP_UI_VECTOR_POSE_H_
#define LUX_DESKTOP_UI_VECTOR_POSE_H_

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {

struct IconLayer {
  std::shared_ptr<const umbra::theme::SvgIcon> shape;
  std::optional<Rgba> colour;
};

struct ShapeEdit {
  std::string part;
  umbra::theme::AnimationProperty property =
      umbra::theme::AnimationProperty::kOpacity;
  std::array<double, 2> numbers = {0, 0};
  std::array<double, 2> origin = {0.5, 0.5};
  std::int64_t stop = 0;
  const umbra::theme::SvgIcon* from = nullptr;
  const umbra::theme::SvgIcon* to = nullptr;
  double mix = 0;
  std::optional<Rgba> colour;
};

[[nodiscard]] bool PaintsOnly(const umbra::theme::SvgIcon& icon,
                              umbra::theme::AnimationProperty property);

[[nodiscard]] std::vector<IconLayer> PoseShape(
    const umbra::theme::SvgIcon& base, std::span<const ShapeEdit> edits);

}

#endif
