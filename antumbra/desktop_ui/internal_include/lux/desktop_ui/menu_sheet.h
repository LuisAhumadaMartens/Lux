#ifndef LUX_DESKTOP_UI_MENU_SHEET_H_
#define LUX_DESKTOP_UI_MENU_SHEET_H_

#include <optional>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/style.h"

namespace lux::desktop_ui {

[[nodiscard]] bool IsSheetMenu(const std::optional<MenuLayout>& menu);

[[nodiscard]] std::optional<MenuLayout> PlaceSheetMenu(
    const LayoutInput& input);

void PoseSheetOpening(float ms, const MenuLayout& menu, float way,
                      MenuPose& pose);
void PoseSheetClosing(float ms, const MenuLayout& menu, float way,
                      MenuPose& pose);

void PaintSheetMenu(DrawList& list, const MenuLayout& menu, const Style& style,
                    const Interaction& interaction, float alpha,
                    const MenuPageMotion& motion, bool glass);

}

#endif
