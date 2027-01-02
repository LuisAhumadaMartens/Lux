#include "lux/desktop_ui/menu_motion.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_list.h"
#include "lux/desktop_ui/menu_sheet.h"
#include "lux/desktop_ui/menu_style.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr CubicBezier kLeaveEase{.x1 = 0.4, .y1 = 0, .x2 = 0.9, .y2 = 0.6};
constexpr float kUsPerMs = 1000;
constexpr float kEnterMs = 180;
constexpr float kLeaveMs = 110;
constexpr float kEnterScale = 0.9F;
constexpr float kLeaveScale = 0.94F;
constexpr float kGearMs = 220;
constexpr float kGearTurn = 45;
constexpr float kCoveredEnterMs = 160;
constexpr float kCoveredDrop = 8;
constexpr float kCentreScale = 0.86F;
constexpr float kPageMs = 200;
constexpr float kPageShift = 32;
constexpr float kPageFadeMs = 130;
constexpr float kPageFadeDelayMs = 45;
constexpr float kPastMs = 50;
constexpr float kPastShift = 14;
constexpr float kHeightMs = 190;
constexpr float kHeightChange = 1;
constexpr float kCheckMs = 170;
constexpr float kCheckScale = 0.4F;

float Since(std::int64_t start_us, std::int64_t now_us) {
  return static_cast<float>(now_us - start_us) / kUsPerMs;
}

float Linear(float ms, float duration) {
  return std::clamp(ms / duration, 0.0F, 1.0F);
}

float Enter(float ms, float duration) {
  return EvaluateEasing(kMenuEnterEase, Linear(ms, duration));
}

float Leave(float ms) {
  return EvaluateEasing(kLeaveEase, Linear(ms, kLeaveMs));
}

float Between(float from, float to, float progress) {
  return from + ((to - from) * progress);
}

std::optional<std::size_t> Chosen(const MenuLayout& menu) {
  for (std::size_t index = 0; index < menu.rows.size(); ++index) {
    if (menu.rows[index].selected && !menu.rows[index].category) {
      return index;
    }
  }
  return std::nullopt;
}

float ListScale(const std::optional<MenuLayout>& menu) {
  return menu.has_value() && menu->look.has_value() ? menu->look->scale : 1.0F;
}

bool IsList(const std::optional<MenuLayout>& menu) {
  return menu.has_value() && menu->look.has_value() &&
         menu->look->kind == MenuLookKind::kList;
}

bool Within(const std::optional<std::int64_t>& start_us, std::int64_t now_us,
            float duration) {
  return start_us.has_value() && Since(*start_us, now_us) < duration;
}

}

void MenuMotion::SetTracks(MenuMotionTracks tracks) {
  if (tracks_ != tracks) {
    Stop();
    tracks_ = tracks;
  }
}

void MenuMotion::Stop() {
  opened_us_.reset();
  closed_us_.reset();
  turned_us_.reset();
  chosen_us_.reset();
  past_.reset();
  centre_moves_ = false;
}

void MenuMotion::Open(const Layout& layout, std::int64_t now_us) {
  Stop();
  if (!tracks_.open) {
    return;
  }
  opened_us_ = now_us;
  covers_ = layout.MenuCoversChrome();
  centre_moves_ = centre_.has_value() && centre_->shown;
  const ControlLayout* gear = layout.Find(umbra::ui::ControlId::kSettings);
  gear_ = gear != nullptr && !covers_;
  origin_ = 0.5F;
  if (gear_ && layout.menu.has_value() && layout.menu->panel.width > 0) {
    const Rect& panel = layout.menu->panel;
    origin_ = (gear->icon.Centre().x - panel.x) / panel.width;
  }
}

void MenuMotion::Close(const Layout& layout, std::int64_t now_us) {
  Stop();
  if (!tracks_.close) {
    return;
  }
  closed_us_ = now_us;
  centre_moves_ = layout.centre_play.has_value();
  const ControlLayout* gear = layout.Find(umbra::ui::ControlId::kSettings);
  gear_ = gear != nullptr;
  origin_ = 0.5F;
  if (gear_ && menu_.has_value() && menu_->panel.width > 0) {
    origin_ = (gear->icon.Centre().x - menu_->panel.x) / menu_->panel.width;
  }
}

void MenuMotion::Turn(bool backwards, std::int64_t now_us) {
  chosen_us_.reset();
  turned_us_.reset();
  past_.reset();
  if (!tracks_.page) {
    return;
  }
  past_ = menu_;
  turned_us_ = now_us;
  direction_ = backwards ? -1.0F : 1.0F;
}

void MenuMotion::Change(const umbra::ui::ViewModel& view_model,
                        const MenuLayout& menu, std::int64_t now_us) {
  const auto& path = view_model.menu.path;
  if (menu_.has_value() && IsSheetMenu(menu_) && menu_->page != nullptr &&
      menu.page != nullptr) {
    const bool plugin = view_model.menu.plugin;
    if (plugin ? path != path_ : menu_->page->id != menu.page->id) {
      const bool forwards =
          plugin ? path.size() > path_.size()
                 : !menu.rows.empty() && menu.rows.front().header;
      Turn(forwards == view_model.modes.rtl, now_us);
      return;
    }
    if (tracks_.choice && Chosen(*menu_) != Chosen(menu) &&
        !menu.rows.empty() && menu.rows.front().header) {
      chosen_us_ = now_us;
    }
    return;
  }
  if (menu_.has_value() && IsList(menu_)) {
    const std::uint32_t shown = ShownCategory(view_model.menu);
    const bool plugin = view_model.menu.plugin;
    if (plugin ? path != path_ : shown != category_) {
      Turn(plugin ? path.size() < path_.size() : shown < category_, now_us);
      return;
    }
    const std::optional<float> before = ListDotY(*menu_);
    const std::optional<float> after = ListDotY(menu);
    if (tracks_.choice && before.has_value() && after.has_value() &&
        *before != *after && Chosen(*menu_) != Chosen(menu)) {
      chosen_us_ = now_us;
      dot_from_ = *before - *after;
    }
    return;
  }
  if (path.size() != path_.size()) {
    const bool forwards = path.size() > path_.size();
    Turn(forwards == view_model.modes.rtl, now_us);
    return;
  }
  const std::optional<std::size_t> chosen = Chosen(menu);
  if (tracks_.choice && menu_.has_value() && path == path_ &&
      chosen.has_value() && Chosen(*menu_) != chosen) {
    chosen_us_ = now_us;
  }
}

void MenuMotion::Follow(const umbra::ui::ViewModel& view_model,
                        const Layout& layout, std::int64_t now_us,
                        bool reduced) {
  const bool open = layout.menu.has_value();
  const bool styled = open ? layout.menu->look.has_value()
                           : menu_.has_value() && menu_->look.has_value();
  if (reduced || !followed_ || !styled || view_model.modes.ad_active ||
      layout.error.has_value()) {
    Stop();
  } else if (open && !open_) {
    Open(layout, now_us);
  } else if (!open && open_) {
    Close(layout, now_us);
  } else if (open) {
    Change(view_model, *layout.menu, now_us);
  }
  if (!Active(now_us)) {
    Stop();
  }
  followed_ = true;
  open_ = open;
  if (open) {
    menu_ = layout.menu;
    covers_ = layout.MenuCoversChrome();
    path_ = view_model.menu.path;
    mirrored_ = view_model.modes.rtl;
    category_ = ShownCategory(view_model.menu);
  } else {
    centre_ = layout.centre_play;
  }
}

void MenuMotion::PoseOpening(float ms, MenuPose& pose) const {
  const float entered = Enter(ms, kEnterMs);
  pose.opacity = entered;
  pose.scale = Between(kEnterScale, 1, entered);
  if (gear_) {
    pose.gear_turn = -kGearTurn * (1 - Enter(ms, kGearMs));
  }
  if (ms >= kLeaveMs) {
    return;
  }
  const float left = Leave(ms);
  if (covers_) {
    pose.shows_covered = true;
    pose.covered_opacity = 1 - left;
    pose.covered_drop = kCoveredDrop * left;
  }
  if (centre_moves_ && centre_.has_value()) {
    pose.centre = &*centre_;
    pose.centre_opacity = 1 - left;
    pose.centre_scale = Between(1, kCentreScale, left);
  }
}

void MenuMotion::PoseClosing(float ms, MenuPose& pose) const {
  if (ms < kLeaveMs && menu_.has_value()) {
    const float left = Leave(ms);
    pose.leaving = &*menu_;
    pose.opacity = 1 - left;
    pose.scale = Between(1, kLeaveScale, left);
  }
  if (gear_) {
    pose.gear_turn = kGearTurn * (1 - Enter(ms, kGearMs));
  }
  const float entered = Enter(ms, kCoveredEnterMs);
  if (covers_) {
    pose.covered_opacity = entered;
    pose.covered_drop = kCoveredDrop * (1 - entered);
  }
  if (centre_moves_) {
    pose.centre_opacity = entered;
    pose.centre_scale = Between(kCentreScale, 1, entered);
  }
}

void MenuMotion::PosePage(std::int64_t now_us, MenuPageMotion& page) const {
  if (IsList(menu_)) {
    if (chosen_us_.has_value()) {
      PoseListChoice(Since(*chosen_us_, now_us), dot_from_, page);
    }
    if (turned_us_.has_value() && past_.has_value()) {
      page.past = &*past_;
      page.turn_way = direction_;
      PoseListTurn(Since(*turned_us_, now_us), ListScale(menu_), page);
    }
    return;
  }
  if (chosen_us_.has_value()) {
    const float grown = Enter(Since(*chosen_us_, now_us), kCheckMs);
    page.check_opacity = grown;
    page.check_scale = Between(kCheckScale, 1, grown);
  }
  if (!turned_us_.has_value() || !past_.has_value() || !menu_.has_value()) {
    return;
  }
  const float ms = Since(*turned_us_, now_us);
  const float unit = menu_->look.has_value() ? menu_->look->scale : 1.0F;
  const float way = direction_ * unit;
  page.shift = way * kPageShift * (1 - Enter(ms, kPageMs));
  page.opacity = Linear(ms - kPageFadeDelayMs, kPageFadeMs);
  if (ms < kPastMs) {
    const float left = Linear(ms, kPastMs);
    page.past = &*past_;
    page.past_shift = -way * kPastShift * left;
    page.past_opacity = 1 - left;
  }
  const float before = past_->panel.height;
  const float after = menu_->panel.height;
  const bool drawer =
      menu_->look.has_value() && menu_->look->kind == MenuLookKind::kDrawer;
  if (!drawer && ms < kHeightMs && std::abs(after - before) > kHeightChange) {
    page.height = Between(before, after, Enter(ms, kHeightMs));
  }
}

MenuPose MenuMotion::PoseAt(std::int64_t now_us) const {
  MenuPose pose;
  pose.origin = origin_;
  const float side = mirrored_ ? -1.0F : 1.0F;
  const float way = IsList(menu_) ? side * ListScale(menu_) : 0.0F;
  if (opened_us_.has_value()) {
    PoseOpening(Since(*opened_us_, now_us), pose);
    if (IsList(menu_)) {
      PoseListOpening(Since(*opened_us_, now_us), way, pose);
    } else if (menu_.has_value() && IsSheetMenu(menu_)) {
      PoseSheetOpening(Since(*opened_us_, now_us), *menu_, side, pose);
    }
  } else if (closed_us_.has_value()) {
    PoseClosing(Since(*closed_us_, now_us), pose);
    if (IsList(menu_) && pose.leaving != nullptr) {
      PoseListClosing(Since(*closed_us_, now_us), way, pose);
    } else if (menu_.has_value() && IsSheetMenu(menu_) &&
               pose.leaving != nullptr) {
      PoseSheetClosing(Since(*closed_us_, now_us), *menu_, side, pose);
    }
  }
  PosePage(now_us, pose.page);
  return pose;
}

bool MenuMotion::Active(std::int64_t now_us) const {
  return Within(opened_us_, now_us, kGearMs) ||
         Within(closed_us_, now_us, kGearMs) ||
         Within(turned_us_, now_us, kPageMs) ||
         Within(chosen_us_, now_us, kCheckMs);
}

}
