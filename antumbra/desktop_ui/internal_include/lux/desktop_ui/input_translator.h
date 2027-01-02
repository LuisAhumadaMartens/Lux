#ifndef LUX_DESKTOP_UI_INPUT_TRANSLATOR_H_
#define LUX_DESKTOP_UI_INPUT_TRANSLATOR_H_

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/ui/input.h"

namespace lux::desktop_ui {

[[nodiscard]] std::optional<std::string> KeyName(SDL_Keycode key,
                                                 SDL_Keymod modifiers);

inline constexpr std::int64_t kScrollIdleMicros = 420'000;

struct TouchWheel {
  Point position;
  Point motion;
  Uint64 time_ns;
  bool finger;
  bool lift;
  bool momentum;
};

class InputTranslator {
 public:
  [[nodiscard]] std::vector<umbra::ui::Input> Translate(
      const SDL_Event& event, const Layout& layout, bool chrome_visible,
      bool fullscreen = false, std::span<const std::string> seek_devices = {},
      bool seek_scroll_allowed = false, bool volume_focused = false,
      std::int64_t now_us = 0, bool settings_focused = false,
      bool volume_scroll_allowed = true, double current_volume = 1,
      double current_seek_fraction = 0);
  [[nodiscard]] std::optional<umbra::ui::ControlId> TouchWheelTarget(
      const TouchWheel& wheel, const Layout& layout, bool chrome_visible) const;
  bool TranslateTouchWheel(const TouchWheel& wheel, const Layout& layout,
                           std::optional<umbra::ui::ControlId> target,
                           std::int64_t now_us, double volume,
                           std::vector<umbra::ui::Input>& out);
  void SelectTouch() { using_touch_ = true; }
  bool SelectMouseForMotion(const SDL_Event& event);
  void SelectKeyboard() { interaction_.keyboard = true; }
  void EndScroll(std::vector<umbra::ui::Input>& out,
                 std::optional<std::int64_t> now_us = std::nullopt);
  void CancelInteraction(std::vector<umbra::ui::Input>& out);

  [[nodiscard]] const Interaction& GetInteraction() const {
    return interaction_;
  }
  [[nodiscard]] bool UsingTouch() const { return using_touch_; }
  [[nodiscard]] bool TouchSeekDown() const {
    return drag_ == Drag::kSeek && press_device_ == SDL_TOUCH_MOUSEID;
  }

  [[nodiscard]] bool TouchKeepsTrackAwake() const {
    const bool finger_seek =
        drag_ == Drag::kSeek && press_device_ == SDL_TOUCH_MOUSEID;
    return (using_touch_ || finger_seek) && !touch_seek_ended_;
  }
  [[nodiscard]] std::optional<double> TouchSeekFraction(
      const Layout& layout) const;
  [[nodiscard]] bool Dragging() const { return drag_ != Drag::kNone; }
  [[nodiscard]] bool VolumeDragging() const { return drag_ == Drag::kVolume; }
  [[nodiscard]] bool VolumeOpen() const {
    return volume_hovered_ || volume_tapped_ || drag_ == Drag::kVolume;
  }
  [[nodiscard]] bool DismissingVolume() const { return dismissing_volume_; }
  [[nodiscard]] bool VolumeClosePending() const {
    return volume_close_us_.has_value() || volume_open_us_.has_value();
  }
  [[nodiscard]] bool VolumePointed() const {
    return volume_pointed_ || drag_ == Drag::kVolume;
  }
  bool ExpireVolume(std::int64_t now_us);
  void RevealVolume(std::int64_t now_us);
  void CloseVolume() {
    volume_close_us_.reset();
    volume_open_us_.reset();
    volume_opened_at_.reset();
    volume_pointed_ = false;
    volume_hovered_ = false;
    volume_tapped_ = false;
  }
  [[nodiscard]] bool Scrolling() const {
    return (scroll_.has_value() && scroll_->scrubbing) ||
           (touch_wheel_.has_value() &&
            touch_wheel_->control == umbra::ui::ControlId::kSeekBar);
  }
  [[nodiscard]] bool TouchWheelActive() const {
    return touch_wheel_.has_value();
  }

 private:
  enum class Drag { kNone, kSeek, kVolume };

  struct MenuPress {
    std::shared_ptr<const umbra::ui::MenuNode> target;
    bool header;
  };

  struct SurfaceClick {
    SDL_MouseID device;
    int step;
    bool chrome_visible;
    bool toggled_play;
    Point point;
    std::int64_t time_us;
  };

  struct Swipe {
    Point start;
    bool touch;
  };

  struct Hold {
    SDL_MouseID device;
    Point start;
    bool touch;
  };

  struct WheelSwipe {
    float x = 0;
    float y = 0;
    float size = 0;
    Uint64 time_ns = 0;
    bool done = false;
  };

  struct Scroll {
    SDL_MouseID device;
    float origin;
    float position;
    float travel_x;
    float travel_y;
    bool scrubbing;
    Uint64 time_ns;
    bool vertical;
    float last_delta;
    bool gliding;
    std::vector<std::pair<float, float>> decay;
  };

  struct WheelContact {
    umbra::ui::ControlId control;
    Point contact;
    double position;
    Uint64 time_ns;
  };

  struct VolumeScroll {
    SDL_MouseID device;
    double position;
    float last_delta;
    Uint64 time_ns;
    bool gliding;
    bool vertical;
    float range_px;
    std::vector<std::pair<float, double>> decay;
  };

  bool ContinueSeekScroll(const SDL_MouseWheelEvent& wheel,
                          const Layout& layout, bool seek_scroll_allowed,
                          std::vector<umbra::ui::Input>& out);
  bool ContinueVolumeScroll(const SDL_MouseWheelEvent& wheel,
                            const Layout& layout, bool volume_scroll_allowed,
                            std::vector<umbra::ui::Input>& out);
  bool StartSeekScroll(const SDL_MouseWheelEvent& wheel,
                       const ControlLayout& seek, bool vertical,
                       double current_seek_fraction,
                       std::vector<umbra::ui::Input>& out);
  bool RemoveMouseDevice(SDL_MouseID device,
                         std::vector<umbra::ui::Input>& out);
  void StartVolumeScroll(const SDL_MouseWheelEvent& wheel, const Layout& layout,
                         double current_volume,
                         std::vector<umbra::ui::Input>& out);
  void MoveScroll(const SDL_MouseWheelEvent& wheel, const ControlLayout& seek,
                  std::vector<umbra::ui::Input>& out);
  void ReportTrackDistance(Point point, const Layout& layout,
                           std::vector<umbra::ui::Input>& out);
  void Leave(std::vector<umbra::ui::Input>& out);
  void MoveDrag(Point point, const Layout& layout,
                std::vector<umbra::ui::Input>& out);
  void MoveVolumeDrag(Point point, const Layout& layout,
                      std::vector<umbra::ui::Input>& out);
  void OnMotion(const SDL_MouseMotionEvent& motion, const Layout& layout,
                bool chrome_visible, std::vector<umbra::ui::Input>& out);
  void UpdatePointerBand(bool in_band, std::vector<umbra::ui::Input>& out);
  void OnTouchMotion(Point point, const Layout& layout,
                     std::vector<umbra::ui::Input>& out);
  void OnMouseButton(const SDL_MouseButtonEvent& button, const Layout& layout,
                     bool chrome_visible,
                     std::span<const std::string> seek_devices,
                     std::vector<umbra::ui::Input>& out);
  void OnButtonDown(Point point, bool touch, const Layout& layout,
                    bool chrome_visible, std::vector<umbra::ui::Input>& out);
  bool PrepareTouchPress(Point point, const Layout& layout, bool chrome_visible,
                         std::vector<umbra::ui::Input>& out);
  void PressControl(const ControlLayout& control, Point point, bool touch,
                    const Layout& layout, std::vector<umbra::ui::Input>& out);
  void OnButtonUp(const SDL_MouseButtonEvent& button, Point point,
                  const Layout& layout, bool chrome_visible,
                  std::span<const std::string> seek_devices,
                  std::vector<umbra::ui::Input>& out);
  void FinishVolumeDrag(bool touch, Point point, const Layout& layout,
                        std::vector<umbra::ui::Input>& out);

  void ReleaseControl(const SDL_MouseButtonEvent& button,
                      umbra::ui::ControlId control, const Layout& layout,
                      std::vector<umbra::ui::Input>& out);
  void OnSurfaceRelease(const SDL_MouseButtonEvent& button, Point point,
                        const Layout& layout,
                        const std::optional<SurfaceClick>& previous,
                        std::span<const std::string> seek_devices,
                        std::vector<umbra::ui::Input>& out);

  void ReleaseDrag(std::vector<umbra::ui::Input>& out);
  void CancelPress(std::vector<umbra::ui::Input>& out);
  void ScrollMenuByTouch(Point point, float anchor_y, const MenuLayout& menu,
                         std::vector<umbra::ui::Input>& out);
  void OnWheel(const SDL_MouseWheelEvent& wheel, const Layout& layout,
               bool chrome_visible, bool seek_scroll_allowed,
               bool volume_scroll_allowed, double current_volume,
               double current_seek_fraction,
               std::vector<umbra::ui::Input>& out);
  void OnKeyDown(const SDL_KeyboardEvent& key, const Layout& layout,
                 bool fullscreen, bool volume_focused,
                 std::vector<umbra::ui::Input>& out);
  void PressStatistics(const SDL_MouseButtonEvent& button, Point point,
                       std::vector<umbra::ui::Input>& out);
  void EndStatisticsPress(std::vector<umbra::ui::Input>& out);
  void MoveStatisticsPress(const SDL_MouseMotionEvent& motion,
                           std::vector<umbra::ui::Input>& out);
  void EndMouseStatisticsPress(std::vector<umbra::ui::Input>& out);
  void EndStatisticsKey(const SDL_KeyboardEvent& key,
                        std::vector<umbra::ui::Input>& out);
  void OnScroll(const SDL_MouseWheelEvent& wheel, const Layout& layout,
                bool chrome_visible, bool seek_scroll_allowed,
                bool volume_scroll_allowed, double current_volume,
                double current_seek_fraction,
                std::vector<umbra::ui::Input>& out);
  bool ReleaseStatistics(Point point, const Layout& layout,
                         std::vector<umbra::ui::Input>& out);
  void SwipeByWheel(const SDL_MouseWheelEvent& wheel, bool touch,
                    std::vector<umbra::ui::Input>& out);
  bool OnStatisticsKey(const SDL_KeyboardEvent& key, const std::string& name,
                       const Layout& layout, bool settings_focused,
                       std::vector<umbra::ui::Input>& out);
  bool OnNoticeButton(Point point, const Layout& layout, bool pressed,
                      std::vector<umbra::ui::Input>& out);
  bool OnMenuButton(Point point, const Layout& layout, bool pressed,
                    std::vector<umbra::ui::Input>& out);
  void ReleaseInMenu(const MenuLayout& menu, std::optional<std::size_t> row,
                     bool over_close, std::vector<umbra::ui::Input>& out);

  void UpdateVolumeHover(bool hovered, std::int64_t delay_us,
                         bool right_group = false);
  void StartVolumePull(Point point, const Layout& layout,
                       std::vector<umbra::ui::Input>& out);
  void CloseVolumeAfter(std::int64_t delay_us);

  Interaction interaction_;
  std::optional<MenuPress> menu_press_;
  std::shared_ptr<const umbra::ui::MenuNode> menu_dismiss_;
  std::optional<float> menu_touch_y_;
  bool menu_close_press_ = false;
  std::optional<bool> notice_press_;
  std::optional<SurfaceClick> surface_click_;
  std::optional<Rect> pressed_play_;
  std::optional<SDL_MouseButtonEvent> held_touch_release_;
  std::optional<SDL_MouseID> press_device_;
  std::optional<Scroll> scroll_;
  std::optional<WheelContact> touch_wheel_;
  std::optional<Uint64> wheel_lift_ns_;
  std::optional<VolumeScroll> volume_scroll_;
  std::optional<Swipe> swipe_;
  std::optional<Hold> hold_;
  std::optional<WheelSwipe> wheel_swipe_;
  bool key_hold_ = false;
  bool settings_focused_ = false;
  std::optional<Uint64> volume_scroll_ns_;
  bool using_touch_ = false;
  std::optional<std::int64_t> volume_close_us_;
  std::optional<std::int64_t> volume_open_us_;
  std::optional<Point> volume_opened_at_;
  std::optional<Point> volume_pull_;
  std::optional<Point> volume_held_;
  bool volume_waits_ = false;
  bool volume_held_finger_ = false;
  bool volume_pointed_ = false;
  std::int64_t now_us_ = 0;
  bool volume_hovered_ = false;
  bool volume_tapped_ = false;
  bool dismissing_volume_ = false;
  bool touch_seek_ended_ = false;
  Drag drag_ = Drag::kNone;
  float held_seek_x_ = 0;
  bool pointer_in_band_ = false;
  bool track_reported_ = false;
  bool press_started_on_video_ = false;
  bool volume_leave_pending_ = false;
  std::optional<TimeSide> pressed_clock_;
  bool chrome_visible_at_press_ = false;
};

}

#endif
