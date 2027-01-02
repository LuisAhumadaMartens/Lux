#ifndef LUX_DESKTOP_UI_MENU_VALUES_H_
#define LUX_DESKTOP_UI_MENU_VALUES_H_

#include <cstdint>
#include <optional>
#include <string>

#include "lux/desktop_ui/strings.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {

struct MenuRowText {
  std::string label;
  std::string value;
  std::string tag;
};

[[nodiscard]] MenuRowText MenuRowTextOf(const umbra::ui::MenuNode& item,
                                        const umbra::ui::MenuNode& level,
                                        const StringCatalogue& catalogue,
                                        bool detailed = false);

[[nodiscard]] std::string MenuPercent(const StringCatalogue& catalogue,
                                      std::uint8_t value);

[[nodiscard]] std::string MegabitsText(std::int64_t bits_per_second);

[[nodiscard]] std::string PlayingText(
    const std::optional<umbra::ui::MenuVideo>& video);

[[nodiscard]] std::string BarText(
    const std::optional<umbra::ui::MenuVideo>& video, const std::string& label);

}

#endif
