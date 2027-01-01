#ifndef UMBRA_UI_FLAT_MENU_H_
#define UMBRA_UI_FLAT_MENU_H_

#include <cstdint>
#include <optional>

#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

[[nodiscard]] bool OpensPage(const MenuNode& node);

[[nodiscard]] bool ShownInline(const MenuNode& node);

[[nodiscard]] bool ShowsFlat(const UiConfig& config, const menu::Open& open);

[[nodiscard]] bool OnFlatFirstPage(const menu::Open& open,
                                   const MenuNode& root);

[[nodiscard]] menu::Open FlatLanded(const menu::Open& open,
                                    const MenuNode& root, std::uint32_t item);

[[nodiscard]] menu::Open FlatSettled(const menu::Open& open,
                                     const MenuNode& before,
                                     const MenuNode& root);

[[nodiscard]] menu::Open FlatMoved(const menu::Open& open, const MenuNode& root,
                                   const UiConfig& config, Direction direction);

[[nodiscard]] std::optional<menu::Open> FlatPicked(const menu::Open& open,
                                                   const MenuNode& root,
                                                   const MenuPick& pick);

}

#endif
