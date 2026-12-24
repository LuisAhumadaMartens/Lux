#ifndef LUX_DESKTOP_UI_INTERFACE_FONTS_H_
#define LUX_DESKTOP_UI_INTERFACE_FONTS_H_

#include <cstdint>
#include <memory>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"

namespace lux::desktop_ui {

struct InterfaceFonts {
  std::shared_ptr<const FontFace> face;
  std::shared_ptr<const FontFace> system_face;
  std::shared_ptr<TextShaper> shaper;
};

[[nodiscard]] absl::StatusOr<InterfaceFonts> BuildInterfaceFonts(
    const std::shared_ptr<const std::vector<std::uint8_t>>& inherited,
    const std::shared_ptr<const std::vector<std::uint8_t>>& system,
    std::shared_ptr<const SystemFallback> fallback = nullptr);

}

#endif
