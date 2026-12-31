#ifndef LUX_DESKTOP_UI_MENU_VALUES_H_
#define LUX_DESKTOP_UI_MENU_VALUES_H_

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
                                        const StringCatalogue& catalogue);

}

#endif
