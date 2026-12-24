#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string_view>

#include "umbra/theme/raster.h"
#include "umbra/theme/svg_icon.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const auto icon = umbra::theme::ReadSvgIcon(
      std::string_view(reinterpret_cast<const char*>(data), size));
  if (icon.ok()) {
    std::size_t remaining = umbra::theme::kMaxSvgCommands;
    for (const auto& node : icon->nodes) {
      if (node.commands.size() > remaining) {
        std::abort();
      }
      remaining -= node.commands.size();
      for (const auto& command : node.commands) {
        for (const auto point :
             {command.end, command.control1, command.control2}) {
          if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            std::abort();
          }
        }
      }
    }
    constexpr int kWidth = 24;
    constexpr int kHeight = 16;
    const auto bitmap = umbra::theme::RasteriseIcon(*icon, kWidth, kHeight);
    if (bitmap.ok() &&
        bitmap->pixels.size() != static_cast<std::size_t>(kWidth) * kHeight) {
      std::abort();
    }
  }
  return 0;
}
