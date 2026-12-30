#include "lux/desktop_ui/input_translator.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_touch.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/ui/input.h"
#include "umbra/ui/keyboard_map.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::Input;

template <typename T>
const T& EventAs(const SDL_Event& event) {
  return *reinterpret_cast<const T*>(&event);
}

bool IsAdjustingModifier(SDL_Keymod modifiers) {
  return (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
}

constexpr float kScrollPointsPerUnit = 10.0F;
constexpr float kScrollThreshold = 3.0F;
constexpr float kVerticalScrollSlop = 0.5F;
constexpr float kMenuTouchTapSlop = 8.0F;
constexpr float kTouchSeekSide = 12.0F;
constexpr float kTouchSeekAbove = 30.0F;
constexpr float kTouchSeekBelow = 18.0F;

bool WithinScrollGesture(Uint64 now_ns, Uint64 then_ns) {
  return now_ns - then_ns <= static_cast<Uint64>(kScrollIdleMicros) * 1000U;
}

bool WithinTouchSeekArea(Point point, const Layout& layout) {
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (seek == nullptr || seek->track.Empty() ||
      (layout.error.has_value() && layout.error->panel.Contains(point))) {
    return false;
  }
  const Rect& track = seek->track;
  return point.x > track.x - kTouchSeekSide &&
         point.x < track.Right() + kTouchSeekSide &&
         point.y > track.y - kTouchSeekAbove &&
         point.y < track.Bottom() + kTouchSeekBelow;
}

}

std::optional<std::string> KeyName(SDL_Keycode key, SDL_Keymod modifiers) {
  if (IsAdjustingModifier(modifiers)) {
    return std::nullopt;
  }
  switch (key) {
    case SDLK_SPACE:
      return "Space";
    case SDLK_LEFT:
      return "ArrowLeft";
    case SDLK_RIGHT:
      return "ArrowRight";
    case SDLK_UP:
      return "ArrowUp";
    case SDLK_DOWN:
      return "ArrowDown";
    case SDLK_RETURN:
    case SDLK_RETURN2:
    case SDLK_KP_ENTER:
      return "Enter";
    case SDLK_ESCAPE:
      return "Escape";
    case SDLK_TAB:
      return (modifiers & SDL_KMOD_SHIFT) != 0 ? "Shift+Tab" : "Tab";
    case SDLK_MEDIA_PLAY_PAUSE:
      return "MediaPlayPause";
    case SDLK_MEDIA_PLAY:
      return "MediaPlay";
    case SDLK_MEDIA_PAUSE:
      return "MediaPause";
    default:
      break;
  }
  if (key >= SDLK_A && key <= SDLK_Z) {
    return std::string(1, static_cast<char>(key));
  }
  return std::nullopt;
}

void InputTranslator::ReportTrackDistance(Point point, const Layout& layout,
                                          std::vector<Input>& out) {
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (seek == nullptr) {
    return;
  }
  float distance = 0;
  if (!seek->hit.Contains(point)) {
    const Rect& track = seek->track;
    distance = std::hypot(
        std::max({track.x - point.x, point.x - (track.x + track.width), 0.0F}),
        std::max(
            {track.y - point.y, point.y - (track.y + track.height), 0.0F}));
  }
  track_reported_ = true;
  out.emplace_back(umbra::ui::Intent{umbra::ui::PointerTrackDistance{
      .distance_px = static_cast<double>(distance)}});
}

void InputTranslator::Leave(std::vector<Input>& out) {
  interaction_.pointer.reset();
  if (pointer_in_band_ || track_reported_) {
    pointer_in_band_ = false;
    track_reported_ = false;
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeft{}});
  }
}

void InputTranslator::OnMotion(const SDL_MouseMotionEvent& motion,
                               const Layout& layout, bool chrome_visible,
                               std::vector<Input>& out) {
  if (press_device_.has_value() && press_device_ != motion.which) {
    return;
  }
  const Point point{motion.x, motion.y};
  const bool touch = motion.which == SDL_TOUCH_MOUSEID;
  if (!layout.provider_reserved.Empty() &&
      layout.provider_reserved.Contains(point)) {
    interaction_.hover = std::nullopt;
    Leave(out);
    return;
  }
  if (touch) {
    if (menu_touch_y_ && layout.menu) {
      ScrollMenuByTouch(point, *menu_touch_y_, *layout.menu, out);
    } else {
      MoveDrag(point, layout, out);
    }
    return;
  }
  interaction_.pointer = point;
  out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
  interaction_.menu_row = std::nullopt;
  if (layout.menu.has_value() && layout.menu->panel.Contains(point)) {
    interaction_.menu_row = layout.menu->HitRow(point);
    interaction_.hover = std::nullopt;
    return;
  }
  interaction_.hover =
      chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  const bool in_band = chrome_visible && layout.InBand(point);
  if (in_band != pointer_in_band_) {
    pointer_in_band_ = in_band;
    if (in_band) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerEntered{}});
    } else {
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeft{}});
    }
  }
  ReportTrackDistance(point, layout, out);
  MoveDrag(point, layout, out);
}

void InputTranslator::MoveDrag(Point point, const Layout& layout,
                               std::vector<Input>& out) const {
  if (drag_ == Drag::kSeek) {
    if (const ControlLayout* seek = layout.Find(ControlId::kSeekBar)) {
      out.emplace_back(umbra::ui::Intent{
          umbra::ui::ScrubMove{.fraction = SliderFraction(*seek, point.x)}});
    }
  } else if (drag_ == Drag::kVolume) {
    if (const ControlLayout* volume = layout.Find(ControlId::kVolume)) {
      out.emplace_back(umbra::ui::Intent{
          umbra::ui::SetVolume{.volume = SliderFraction(*volume, point.x)}});
    }
  }
}

void InputTranslator::OnMouseButton(const SDL_MouseButtonEvent& button,
                                    const Layout& layout, bool chrome_visible,
                                    std::span<const std::string> seek_devices,
                                    std::vector<Input>& out) {
  if (button.button != SDL_BUTTON_LEFT) {
    return;
  }
  const bool touch = button.which == SDL_TOUCH_MOUSEID;
  const Point point{button.x, button.y};
  if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    if (!press_device_.has_value()) {
      press_device_ = button.which;
      OnButtonDown(point, touch, layout, chrome_visible, out);
    }
    return;
  }
  if (press_device_ != button.which) {
    return;
  }
  if (touch) {
    held_touch_release_ = button;
  } else {
    press_device_.reset();
    using_touch_ = false;
    OnButtonUp(button, point, layout, chrome_visible, seek_devices, out);
  }
}

void InputTranslator::OnButtonDown(Point point, bool touch,
                                   const Layout& layout, bool chrome_visible,
                                   std::vector<Input>& out) {
  if (touch) {
    touch_seek_ended_ = false;
    interaction_.hover.reset();
    interaction_.menu_row.reset();
    Leave(out);
  }
  if (!layout.provider_reserved.Empty() &&
      layout.provider_reserved.Contains(point)) {
    interaction_.pressed = std::nullopt;
    press_started_on_video_ = false;
    drag_ = Drag::kNone;
    return;
  }
  if (!touch) {
    interaction_.pointer = point;
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
  }
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
  pressed_clock_.reset();
  chrome_visible_at_press_ = chrome_visible;
  if (OnMenuButton(point, layout, true, out)) {
    if (touch && menu_press_ && *menu_press_ >= 0 &&
        layout.MenuCoversChrome()) {
      menu_touch_y_ = point.y;
    }
    return;
  }
  std::optional<ControlId> hit =
      chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  if (chrome_visible && !hit.has_value()) {
    pressed_clock_ = layout.HitClock(point);
  }
  if (!touch) {
    interaction_.hover = hit;
  } else if ((chrome_visible || layout.resting_seek_visible) &&
             !pressed_clock_ &&
             (!hit.has_value() || hit == ControlId::kSeekBar)) {
    hit = WithinTouchSeekArea(point, layout)
              ? std::optional{ControlId::kSeekBar}
              : std::nullopt;
  }
  if (!hit.has_value()) {
    press_started_on_video_ =
        !pressed_clock_ && !(chrome_visible && layout.InBand(point));
    return;
  }
  const ControlLayout* control = layout.Find(*hit);
  if (control == nullptr) {
    return;
  }
  if (*hit == ControlId::kSeekBar) {
    drag_ = Drag::kSeek;
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::ScrubBegin{.fraction = SliderFraction(*control, point.x)}});
  } else if (control->slider) {
    drag_ = Drag::kVolume;
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::SetVolume{.volume = SliderFraction(*control, point.x)}});
  } else {
    interaction_.pressed = hit;
  }
}

void InputTranslator::OnSurfaceRelease(
    const SDL_MouseButtonEvent& button, Point point, const Layout& layout,
    const std::optional<SurfaceClick>& previous,
    std::span<const std::string> seek_devices, std::vector<Input>& out) {
  const bool touch = button.which == SDL_TOUCH_MOUSEID;
  const bool enabled =
      std::ranges::find(seek_devices, "desktop") != seek_devices.end() ||
      (touch && std::ranges::find(seek_devices, "touch") != seek_devices.end());
  const SurfaceClick click{
      .device = button.which,
      .step = point.x < layout.viewport.width / 2.0F ? -1 : 1};
  if (enabled && button.clicks >= 2 && previous == click) {
    out.emplace_back(
        umbra::ui::Intent{umbra::ui::SeekSteps{.steps = click.step}});
  } else if (touch || enabled) {
    if (enabled) {
      surface_click_ = click;
    }
    if (touch || chrome_visible_at_press_) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::ToggleControls{}});
    }
  } else {
    out.emplace_back(umbra::ui::Intent{umbra::ui::TogglePlay{}});
  }
}

void InputTranslator::OnButtonUp(const SDL_MouseButtonEvent& button,
                                 Point point, const Layout& layout,
                                 bool chrome_visible,
                                 std::span<const std::string> seek_devices,
                                 std::vector<Input>& out) {
  const auto previous = std::exchange(surface_click_, std::nullopt);
  menu_touch_y_.reset();
  const auto pressed_clock = std::exchange(pressed_clock_, std::nullopt);
  if (!layout.provider_reserved.Empty() &&
      layout.provider_reserved.Contains(point)) {
    CancelPress(out);
    return;
  }
  if (drag_ == Drag::kNone && OnMenuButton(point, layout, false, out)) {
    return;
  }
  const std::optional<ControlId> hit =
      chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  if (drag_ != Drag::kNone && button.which == SDL_TOUCH_MOUSEID) {
    MoveDrag(point, layout, out);
  }
  if (drag_ == Drag::kSeek) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubEnd{}});
  } else if (interaction_.pressed.has_value() && hit == interaction_.pressed) {
    out.emplace_back(
        umbra::ui::Intent{umbra::ui::Activate{.id = *interaction_.pressed}});
  } else if (pressed_clock && chrome_visible && !hit.has_value() &&
             layout.HitClock(point) == pressed_clock) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::CycleTimeMode{}});
  } else if (press_started_on_video_ && !hit.has_value() &&
             !(chrome_visible && layout.InBand(point))) {
    OnSurfaceRelease(button, point, layout, previous, seek_devices, out);
  }
  drag_ = Drag::kNone;
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
}

void InputTranslator::CancelPress(std::vector<Input>& out) {
  if (drag_ == Drag::kSeek || Scrolling()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubCancel{}});
  }
  scroll_.reset();
  drag_ = Drag::kNone;
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
  pressed_clock_.reset();
  surface_click_.reset();
  menu_press_ = std::nullopt;
  menu_touch_y_.reset();
  menu_close_press_ = false;
  menu_dismiss_ = false;
}

void InputTranslator::EndScroll(std::vector<Input>& out) {
  if (Scrolling()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubEnd{}});
  }
  scroll_.reset();
}

void InputTranslator::MoveScroll(const SDL_MouseWheelEvent& wheel,
                                 const ControlLayout& seek,
                                 std::vector<Input>& out) {
  if (!scroll_.has_value()) {
    return;
  }
  Scroll& scroll = *scroll_;
  const float motion =
      (wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -wheel.x : wheel.x) *
      kScrollPointsPerUnit;
  scroll.time_ns = wheel.timestamp;
  scroll.travel += motion;
  scroll.position = std::clamp(scroll.position + motion, seek.track.x,
                               seek.track.x + seek.track.width);
  if (!scroll.scrubbing) {
    if (std::abs(scroll.travel) < kScrollThreshold) {
      return;
    }
    scroll.scrubbing = true;
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubBegin{
        .fraction = SliderFraction(seek, scroll.origin)}});
  }
  out.emplace_back(umbra::ui::Intent{
      umbra::ui::ScrubMove{.fraction = SliderFraction(seek, scroll.position)}});
}

void InputTranslator::OnWheel(const SDL_MouseWheelEvent& wheel,
                              const Layout& layout, bool chrome_visible,
                              bool seek_on_horizontal_scroll,
                              std::vector<Input>& out) {
  if (wheel.which == SDL_TOUCH_MOUSEID ||
      (press_device_.has_value() && press_device_ != wheel.which)) {
    return;
  }
  if (!press_device_.has_value()) {
    using_touch_ = false;
  }
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (scroll_.has_value() &&
      (!seek_on_horizontal_scroll || seek == nullptr ||
       wheel.which != scroll_->device ||
       !WithinScrollGesture(wheel.timestamp, scroll_->time_ns))) {
    EndScroll(out);
  }
  if (scroll_.has_value()) {
    MoveScroll(wheel, *seek, out);
    return;
  }
  const Point point{wheel.mouse_x, wheel.mouse_y};
  if (layout.provider_reserved.Contains(point)) {
    return;
  }
  const bool over_menu =
      layout.menu.has_value() && layout.menu->panel.Contains(point);
  const bool over_seek = !over_menu && chrome_visible && seek != nullptr &&
                         seek->hit.Contains(point);
  const bool changing_volume =
      volume_scroll_ns_.has_value() &&
      WithinScrollGesture(wheel.timestamp, *volume_scroll_ns_);
  if (seek_on_horizontal_scroll && over_seek && drag_ == Drag::kNone &&
      !changing_volume && std::abs(wheel.x) > std::abs(wheel.y)) {
    scroll_ = Scroll{.device = wheel.which,
                     .origin = point.x,
                     .position = point.x,
                     .travel = 0,
                     .scrubbing = false,
                     .time_ns = wheel.timestamp};
    MoveScroll(wheel, *seek, out);
    return;
  }
  if (wheel.y == 0 || (seek_on_horizontal_scroll && over_seek &&
                       std::abs(wheel.y) < kVerticalScrollSlop)) {
    return;
  }
  const bool up = wheel.y > 0;
  if (over_menu) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::MenuNavigate{
        .direction =
            up ? umbra::ui::Direction::kUp : umbra::ui::Direction::kDown}});
    return;
  }
  volume_scroll_ns_ = wheel.timestamp;
  out.emplace_back(
      umbra::ui::Intent{umbra::ui::VolumeSteps{.steps = up ? 1 : -1}});
}

bool InputTranslator::OnMenuButton(Point point, const Layout& layout,
                                   bool pressed, std::vector<Input>& out) {
  if (!layout.menu.has_value()) {
    interaction_.menu_row = std::nullopt;
    menu_press_ = std::nullopt;
    menu_close_press_ = false;
    menu_dismiss_ = false;
    return false;
  }
  const MenuLayout& menu = *layout.menu;
  if (menu.panel.Contains(point)) {
    const std::optional<std::size_t> row = menu.HitRow(point);
    const bool over_close = menu.close && menu.close->hit.Contains(point);
    if (pressed) {
      menu_press_ = row ? std::optional{menu.rows[*row].item} : std::nullopt;
      menu_close_press_ = over_close;
      menu_dismiss_ = false;
      return true;
    }
    const bool close = std::exchange(menu_close_press_, false) && over_close;
    const std::optional<std::int32_t> started = menu_press_;
    menu_press_ = std::nullopt;
    if (close) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::OpenMenu{}});
    } else if (row.has_value() && started == menu.rows[*row].item) {
      const MenuRowLayout& picked = menu.rows[*row];
      if (picked.header) {
        out.emplace_back(umbra::ui::Intent{umbra::ui::MenuBack{}});
      } else {
        out.emplace_back(umbra::ui::Intent{umbra::ui::MenuPick{
            .index = static_cast<std::uint32_t>(picked.item)}});
      }
    }
    return true;
  }
  menu_close_press_ = false;
  if (pressed) {
    const std::optional<ControlId> hit = layout.HitTest(point);
    menu_press_ = std::nullopt;
    menu_dismiss_ = !hit.has_value();
    return menu_dismiss_;
  }
  const bool dismiss = menu_dismiss_;
  menu_dismiss_ = false;
  menu_press_ = std::nullopt;
  if (dismiss && !layout.HitTest(point).has_value()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::OpenMenu{}});
    return true;
  }
  return dismiss;
}

void InputTranslator::ScrollMenuByTouch(Point point, float anchor_y,
                                        const MenuLayout& menu,
                                        std::vector<Input>& out) {
  if (menu.rows.empty()) {
    return;
  }
  const float delta = point.y - anchor_y;
  if (std::abs(delta) > kMenuTouchTapSlop) {
    menu_press_.reset();
  }
  if (std::abs(delta) < menu.rows.back().hit.height) {
    return;
  }
  menu_touch_y_ = point.y;
  out.emplace_back(umbra::ui::Intent{umbra::ui::MenuNavigate{
      .direction = delta > 0 ? umbra::ui::Direction::kUp
                             : umbra::ui::Direction::kDown}});
}

bool InputTranslator::SelectMouseForMotion(const SDL_Event& event) {
  if (event.type != SDL_EVENT_MOUSE_MOTION || press_device_.has_value() ||
      EventAs<SDL_MouseMotionEvent>(event).which == SDL_TOUCH_MOUSEID) {
    return false;
  }
  return std::exchange(using_touch_, false);
}

std::vector<Input> InputTranslator::Translate(
    const SDL_Event& event, const Layout& layout, bool chrome_visible,
    bool fullscreen, std::span<const std::string> seek_devices,
    bool seek_on_horizontal_scroll) {
  std::vector<Input> out;
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
      SelectMouseForMotion(event);
      OnMotion(EventAs<SDL_MouseMotionEvent>(event), layout, chrome_visible,
               out);
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      EndScroll(out);
      OnMouseButton(EventAs<SDL_MouseButtonEvent>(event), layout,
                    chrome_visible, seek_devices, out);
      break;
    case SDL_EVENT_FINGER_UP:
      if (const auto release =
              std::exchange(held_touch_release_, std::nullopt)) {
        press_device_.reset();
        using_touch_ = true;
        touch_seek_ended_ = drag_ == Drag::kSeek;
        const auto& finger = EventAs<SDL_TouchFingerEvent>(event);
        const Point point{finger.x * layout.viewport.width,
                          finger.y * layout.viewport.height};
        OnButtonUp(*release, point, layout, chrome_visible, seek_devices, out);
      }
      break;
    case SDL_EVENT_FINGER_CANCELED:
      if (std::exchange(held_touch_release_, std::nullopt).has_value()) {
        press_device_.reset();
        touch_seek_ended_ = drag_ == Drag::kSeek;
        CancelPress(out);
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      OnWheel(EventAs<SDL_MouseWheelEvent>(event), layout, chrome_visible,
              seek_on_horizontal_scroll, out);
      break;
    case SDL_EVENT_MOUSE_REMOVED:
      if (scroll_.has_value() &&
          scroll_->device == EventAs<SDL_MouseDeviceEvent>(event).which) {
        EndScroll(out);
      }
      if (press_device_ != EventAs<SDL_MouseDeviceEvent>(event).which) {
        break;
      }
      [[fallthrough]];
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      interaction_.hover.reset();
      interaction_.menu_row.reset();
      held_touch_release_.reset();
      press_device_.reset();
      CancelPress(out);
      Leave(out);
      break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      interaction_.hover = std::nullopt;
      surface_click_.reset();
      Leave(out);
      break;
    case SDL_EVENT_KEY_DOWN: {
      EndScroll(out);
      const auto& key = EventAs<SDL_KeyboardEvent>(event);
      const std::optional<std::string> name = KeyName(key.key, key.mod);
      if (name.has_value()) {
        if (*name == "Escape" && fullscreen && !layout.menu) {
          out.emplace_back(umbra::ui::Intent{umbra::ui::ToggleFullscreen{}});
          break;
        }
        if (const std::optional<umbra::ui::Intent> intent =
                umbra::ui::KeyToIntent(*name)) {
          out.emplace_back(umbra::ui::KeyboardInput{.intent = *intent});
        }
      }
      break;
    }
    default:
      break;
  }
  return out;
}

}
