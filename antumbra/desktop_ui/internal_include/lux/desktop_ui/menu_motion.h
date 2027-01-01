#ifndef LUX_DESKTOP_UI_MENU_MOTION_H_
#define LUX_DESKTOP_UI_MENU_MOTION_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "lux/desktop_ui/layout.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct MenuPageMotion {
  const MenuLayout* past = nullptr;
  float past_shift = 0;
  float past_opacity = 0;
  float shift = 0;
  float opacity = 1;
  std::optional<float> height;
  float check_scale = 1;
  float check_opacity = 1;
  float categories_shift = 0;
  float categories_opacity = 1;
  float options_shift = 0;
  float options_opacity = 1;
  std::optional<float> turn_ms;
  float turn_way = 1;
  float dot_travel = 0;
};

struct MenuPose {
  const MenuLayout* leaving = nullptr;
  float scale = 1;
  float opacity = 1;
  float shift_x = 0;
  float shift_y = 0;
  float origin = 0.5F;
  float gear_turn = 0;
  bool shows_covered = false;
  float covered_opacity = 1;
  float covered_drop = 0;
  const CentrePlayLayout* centre = nullptr;
  float centre_scale = 1;
  float centre_opacity = 1;
  MenuPageMotion page;
};

struct MenuMotionTracks {
  bool open = false;
  bool page = false;
  bool choice = false;
  bool close = false;

  bool operator==(const MenuMotionTracks&) const = default;
};

class MenuMotion {
 public:
  void SetTracks(MenuMotionTracks tracks);
  void Follow(const umbra::ui::ViewModel& view_model, const Layout& layout,
              std::int64_t now_us, bool reduced);

  [[nodiscard]] MenuPose PoseAt(std::int64_t now_us) const;
  [[nodiscard]] bool Active(std::int64_t now_us) const;

 private:
  void Open(const Layout& layout, std::int64_t now_us);
  void Close(const Layout& layout, std::int64_t now_us);
  void Change(const umbra::ui::ViewModel& view_model, const MenuLayout& menu,
              std::int64_t now_us);
  void Turn(bool backwards, std::int64_t now_us);
  void Stop();
  void PoseOpening(float ms, MenuPose& pose) const;
  void PoseClosing(float ms, MenuPose& pose) const;
  void PosePage(std::int64_t now_us, MenuPageMotion& page) const;

  MenuMotionTracks tracks_;
  bool followed_ = false;
  bool open_ = false;
  bool covers_ = false;
  bool centre_moves_ = false;
  float origin_ = 0.5F;
  bool gear_ = false;
  float direction_ = 1;
  std::optional<MenuLayout> menu_;
  std::optional<MenuLayout> past_;
  std::optional<CentrePlayLayout> centre_;
  std::vector<std::uint32_t> path_;
  std::uint32_t category_ = 0;
  float dot_from_ = 0;
  bool mirrored_ = false;
  std::optional<std::int64_t> opened_us_;
  std::optional<std::int64_t> closed_us_;
  std::optional<std::int64_t> turned_us_;
  std::optional<std::int64_t> chosen_us_;
};

}

#endif
