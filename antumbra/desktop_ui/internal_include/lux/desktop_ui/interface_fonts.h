#ifndef LUX_DESKTOP_UI_INTERFACE_FONTS_H_
#define LUX_DESKTOP_UI_INTERFACE_FONTS_H_

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"

namespace lux::desktop_ui {

using InterfaceFontBytes = std::shared_ptr<const std::vector<std::uint8_t>>;

using ThemeFontStack = std::vector<InterfaceFontBytes>;

[[nodiscard]] absl::StatusOr<ThemeFontStack> ReadThemeFontStack(
    std::string_view section, std::span<const std::string> families);

struct InterfaceFonts {
  std::shared_ptr<const FontFace> face;
  std::shared_ptr<const FontFace> system_face;
  std::shared_ptr<TextShaper> shaper;
  std::vector<std::shared_ptr<const FontFace>> intermediate_faces;
};

[[nodiscard]] absl::StatusOr<InterfaceFonts> BuildInterfaceFonts(
    const std::shared_ptr<const std::vector<std::uint8_t>>& inherited,
    const std::shared_ptr<const std::vector<std::uint8_t>>& system,
    std::shared_ptr<const SystemFallback> fallback = nullptr,
    const ThemeFontStack& stack = {nullptr});

}

#endif
