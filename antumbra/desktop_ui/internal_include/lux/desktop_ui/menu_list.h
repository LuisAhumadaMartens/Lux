#ifndef LUX_DESKTOP_UI_MENU_LIST_H_
#define LUX_DESKTOP_UI_MENU_LIST_H_

#include <cstdint>
#include <optional>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/style.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

[[nodiscard]] std::optional<MenuLayout> PlaceListMenu(const LayoutInput& input);

[[nodiscard]] std::uint32_t ShownCategory(const umbra::ui::MenuSection& menu);

[[nodiscard]] std::optional<float> ListDotY(const MenuLayout& menu);

void PoseListOpening(float ms, float way, MenuPose& pose);
void PoseListClosing(float ms, float way, MenuPose& pose);
void PoseListTurn(float ms, float scale, MenuPageMotion& page);
void PoseListChoice(float ms, float travel, MenuPageMotion& page);

void PaintListMenu(DrawList& list, const MenuLayout& menu, const Style& style,
                   const Interaction& interaction, float alpha,
                   const MenuPageMotion& motion);

}

#endif
