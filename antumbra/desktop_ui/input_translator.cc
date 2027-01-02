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
#include <string_view>
#include <utility>
#include <vector>

#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/volume_slider.h"
#include "umbra/ui/input.h"
#include "umbra/ui/keyboard_map.h"
#include "umbra/ui/statistics.h"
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

constexpr float kScrollThreshold = 3.0F;
constexpr float kWheelTargetPx = 14.0F;
constexpr float kVolumeRangePx = 96.0F;
constexpr float kScrollPointsPerUnit = 10.0F;
constexpr float kSwipeScrollPointsPerUnit = 10.0F;
constexpr Uint64 kWheelDecayGapNs = 120'000'000;
constexpr float kMenuTouchTapSlop = 8.0F;
constexpr std::int64_t kTouchDoubleTapUs = 320'000;
constexpr float kDoubleTapDistance = 48.0F;
constexpr float kTouchSeekSide = 12.0F;
constexpr float kTouchSeekAbove = 30.0F;
constexpr float kTouchSeekBelow = 18.0F;

bool WithinScrollGesture(Uint64 now_ns, Uint64 then_ns) {
  return now_ns - then_ns <= static_cast<Uint64>(kScrollIdleMicros) * 1000U;
}

bool OverVolume(Point point, const Layout& layout) {
  if (!layout.volume_available) {
    return false;
  }
  if (layout.volume_hover.has_value()) {
    return layout.volume_hover->Contains(point);
  }
  const ControlLayout* mute = layout.Find(ControlId::kMute);
  return mute != nullptr && mute->hit.Contains(point);
}

bool LeavesVolumeBand(bool leave_pending, bool pointer_in_band, Point point,
                      const Layout& layout) {
  return !leave_pending && pointer_in_band && !layout.InBand(point) &&
         !OverVolume(point, layout);
}

const ControlLayout* WheelVolume(const Layout& layout) {
  if (const ControlLayout* volume = layout.Find(ControlId::kVolume)) {
    return volume;
  }
  return layout.closed_volume.has_value() ? &*layout.closed_volume : nullptr;
}

float VolumeScrollRange(const Layout& layout, bool vertical) {
  const ControlLayout* volume = WheelVolume(layout);
  if (volume == nullptr || volume->track.Empty()) {
    return kVolumeRangePx;
  }
  if (volume->vertical != vertical) {
    return kVolumeRangePx;
  }
  const float range = vertical ? volume->track.height : volume->track.width;
  if (range <= 0) {
    return kVolumeRangePx;
  }
  return range;
}

bool NearSeekLine(Point point, const ControlLayout& seek) {
  const Rect& track = seek.track;
  return !track.Empty() && point.x >= track.x - kWheelTargetPx &&
         point.x <= track.Right() + kWheelTargetPx &&
         point.y >= track.Centre().y - kWheelTargetPx &&
         point.y <= track.Centre().y + kWheelTargetPx;
}

float WheelAxisDelta(const SDL_MouseWheelEvent& wheel, bool vertical) {
  const float delta = vertical ? wheel.y : wheel.x;
  return wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -delta : delta;
}

int WheelAxisTicks(const SDL_MouseWheelEvent& wheel, bool vertical) {
  const int ticks = vertical ? wheel.integer_y : wheel.integer_x;
  return wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ticks : ticks;
}

bool IsWheelNotch(const SDL_MouseWheelEvent& wheel, bool vertical) {
  return WheelAxisTicks(wheel, vertical) != 0 &&
         std::abs(WheelAxisDelta(wheel, vertical)) >= 1.0F;
}

float ScrollAxisDelta(const SDL_MouseWheelEvent& wheel, bool vertical) {
  return WheelAxisDelta(wheel, vertical) * kScrollPointsPerUnit;
}

template <typename ScrollState>
void ResetWheelGlide(ScrollState& scroll) {
  scroll.decay.clear();
  scroll.gliding = false;
  scroll.last_delta = 0;
}

template <typename ScrollState>
void RecordWheelDecay(ScrollState& scroll, float ratio) {
  scroll.decay.emplace_back(ratio, scroll.position);
  if (scroll.decay.size() > 12) {
    scroll.decay.erase(scroll.decay.begin());
  }
  if (scroll.decay.size() < 7) {
    return;
  }
  float average = 0;
  for (const auto& [sample, position] : scroll.decay) {
    static_cast<void>(position);
    average += sample;
  }
  average /= static_cast<float>(scroll.decay.size());
  const bool steady =
      std::ranges::all_of(scroll.decay, [average](const auto& sample) {
        return std::abs(sample.first - average) < 0.07F;
      });
  if (steady) {
    scroll.gliding = true;
    scroll.position = scroll.decay.front().second;
  }
}

template <typename ScrollState>
void TrackWheelGlide(ScrollState& scroll, float motion, Uint64 time_ns) {
  const Uint64 gap = time_ns - scroll.time_ns;
  scroll.time_ns = time_ns;
  if (motion == 0) {
    return;
  }
  if (gap >= kWheelDecayGapNs || motion * scroll.last_delta < 0) {
    ResetWheelGlide(scroll);
  }
  if (scroll.last_delta != 0) {
    const float speed = std::abs(motion);
    const float ratio = speed / std::abs(scroll.last_delta);
    if (ratio > 1.12F && speed > 1.5F) {
      ResetWheelGlide(scroll);
    } else if (!scroll.gliding) {
      if (speed >= 0.5F && ratio > 0.72F && ratio < 0.995F) {
        RecordWheelDecay(scroll, ratio);
      } else {
        scroll.decay.clear();
      }
    }
  }
  scroll.last_delta = motion;
}

std::optional<umbra::ui::Intent> VolumeKey(std::string_view key,
                                           const ControlLayout& volume) {
  if (key == "Home" || key == "End") {
    return umbra::ui::Intent{
        umbra::ui::SetVolume{.volume = key == "Home" ? 0.0 : 1.0}};
  }
  if (key == "ArrowUp" || key == "ArrowDown") {
    return umbra::ui::Intent{
        umbra::ui::VolumeSteps{.steps = key == "ArrowUp" ? 1 : -1}};
  }
  if (!volume.vertical && (key == "ArrowLeft" || key == "ArrowRight")) {
    return umbra::ui::Intent{umbra::ui::VolumeSteps{
        .steps = (key == "ArrowRight") != volume.rtl ? 1 : -1}};
  }
  return std::nullopt;
}

bool WithinTouchSeekArea(Point point, const Layout& layout) {
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (seek == nullptr || seek->track.Empty() ||
      (layout.error.has_value() && layout.error->panel.Contains(point))) {
    return false;
  }
  const Rect& track = seek->track;
  if (seek->growth == TrackGrowth::kFromEdge) {
    const Rect area{track.x - kTouchSeekSide, track.y - kEdgeSeekReach,
                    track.width + (2 * kTouchSeekSide),
                    track.height + kEdgeSeekReach};
    return area.Contains(point) && !layout.TouchClockAt(point).has_value();
  }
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
    case SDLK_HOME:
      return "Home";
    case SDLK_END:
      return "End";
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

bool InputTranslator::ExpireVolume(std::int64_t now_us) {
  if (volume_open_us_.has_value() && now_us >= *volume_open_us_) {
    volume_open_us_.reset();
    volume_hovered_ = true;
    volume_opened_at_ = interaction_.pointer;
    return true;
  }
  if (!volume_close_us_.has_value() || now_us < *volume_close_us_ ||
      drag_ == Drag::kVolume ||
      (touch_wheel_.has_value() &&
       touch_wheel_->control == ControlId::kVolume) ||
      (press_device_ == SDL_TOUCH_MOUSEID &&
       interaction_.pressed == ControlId::kMute)) {
    return false;
  }
  CloseVolume();
  return true;
}

void InputTranslator::RevealVolume(std::int64_t now_us) {
  volume_hovered_ = true;
  volume_close_us_ = now_us + kVolumeKeyUs;
}

void InputTranslator::CloseVolumeAfter(std::int64_t delay_us) {
  volume_close_us_ = now_us_ + delay_us;
}

void InputTranslator::UpdateVolumeHover(bool hovered, std::int64_t delay_us,
                                        bool right_group) {
  if (!hovered) {
    volume_open_us_.reset();
    if (volume_hovered_ && !volume_close_us_.has_value()) {
      CloseVolumeAfter(delay_us);
    }
    return;
  }
  volume_close_us_.reset();
  if (!volume_hovered_ && !volume_open_us_.has_value()) {
    volume_open_us_ =
        now_us_ + (right_group ? kVolumeOpenRightGroupUs : kVolumeOpenUs);
  }
}

void InputTranslator::StartVolumePull(Point point, const Layout& layout,
                                      std::vector<Input>& out) {
  const ControlLayout* volume = WheelVolume(layout);
  if (!volume_pull_.has_value() || volume == nullptr) {
    return;
  }
  const float across = std::abs(point.x - volume_pull_->x);
  const float up = std::abs(point.y - volume_pull_->y);
  const bool pulled = volume->vertical ? up > kVolumePullPx && up > across
                                       : across > kVolumePullPx && across > up;
  if (!pulled) {
    return;
  }
  volume_pull_.reset();
  volume_open_us_.reset();
  volume_close_us_.reset();
  volume_hovered_ = true;
  volume_waits_ = true;
  drag_ = Drag::kVolume;
  interaction_.pressed = std::nullopt;
  out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
}

void InputTranslator::OnMotion(const SDL_MouseMotionEvent& motion,
                               const Layout& layout, bool chrome_visible,
                               std::vector<Input>& out) {
  if (press_device_.has_value() && press_device_ != motion.which) {
    return;
  }
  const Point point{motion.x, motion.y};
  const bool touch = motion.which == SDL_TOUCH_MOUSEID;
  if (drag_ != Drag::kNone && !touch && press_device_ == motion.which &&
      (motion.state & SDL_BUTTON_LMASK) == 0) {
    ReleaseDrag(out);
    return;
  }
  if (volume_leave_pending_ && drag_ == Drag::kVolume && !touch) {
    MoveDrag(point, layout, out);
    return;
  }
  if (!layout.provider_reserved.Empty() &&
      layout.provider_reserved.Contains(point)) {
    interaction_.hover = std::nullopt;
    UpdateVolumeHover(false, kVolumeHoverLeaveUs);
    Leave(out);
    return;
  }
  if (touch) {
    OnTouchMotion(point, layout, out);
    return;
  }
  interaction_.pointer = point;
  out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
  interaction_.menu_row = std::nullopt;
  const bool over_volume =
      chrome_visible && !layout.menu.has_value() && OverVolume(point, layout);
  UpdateVolumeHover(over_volume, kVolumeHoverLeaveUs,
                    layout.volume_right_group);
  const ControlLayout* slider = layout.Find(ControlId::kVolume);
  volume_pointed_ =
      over_volume && slider != nullptr && slider->hit.Contains(point);
  if (layout.menu.has_value() && layout.menu->panel.Contains(point)) {
    interaction_.menu_row = layout.menu->HitRow(point);
    interaction_.hover = std::nullopt;
    return;
  }
  if (layout.OnUpNext(point)) {
    interaction_.hover = layout.HitUpNext(point);
  } else {
    interaction_.hover =
        chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  }
  const bool volume_interaction = over_volume || drag_ == Drag::kVolume;
  if (volume_interaction && track_reported_) {
    Leave(out);
  }
  const bool in_band =
      chrome_visible && (layout.InBand(point) || volume_interaction);
  UpdatePointerBand(in_band, out);
  if (!volume_interaction) {
    ReportTrackDistance(point, layout, out);
  }
  MoveDrag(point, layout, out);
}

void InputTranslator::UpdatePointerBand(bool in_band, std::vector<Input>& out) {
  if (in_band != pointer_in_band_) {
    pointer_in_band_ = in_band;
    if (in_band) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerEntered{}});
    } else {
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeft{}});
    }
  }
}

void InputTranslator::OnTouchMotion(Point point, const Layout& layout,
                                    std::vector<Input>& out) {
  if (dismissing_volume_) {
    return;
  }
  if (menu_touch_y_ && layout.menu) {
    ScrollMenuByTouch(point, *menu_touch_y_, *layout.menu, out);
    return;
  }
  if (drag_ == Drag::kVolume) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
  }
  MoveDrag(point, layout, out);
}

void InputTranslator::MoveDrag(Point point, const Layout& layout,
                               std::vector<Input>& out) {
  if (drag_ == Drag::kNone && interaction_.pressed == ControlId::kMute) {
    StartVolumePull(point, layout, out);
  }
  if (drag_ == Drag::kSeek) {
    held_seek_x_ = point.x;
    if (const ControlLayout* seek = layout.Find(ControlId::kSeekBar)) {
      out.emplace_back(umbra::ui::Intent{
          umbra::ui::ScrubMove{.fraction = SliderFraction(*seek, point.x)}});
    }
  } else if (drag_ == Drag::kVolume) {
    MoveVolumeDrag(point, layout, out);
  }
}

void InputTranslator::MoveVolumeDrag(Point point, const Layout& layout,
                                     std::vector<Input>& out) {
  if (volume_held_.has_value()) {
    const float stay =
        volume_held_finger_ ? kVolumeStayFingerPx : kVolumeStayMousePx;
    if (std::hypot(point.x - volume_held_->x, point.y - volume_held_->y) <
        stay) {
      return;
    }
    volume_held_.reset();
  }
  const ControlLayout* volume = WheelVolume(layout);
  if (volume == nullptr) {
    return;
  }
  if (volume_waits_) {
    const Rect& track = volume->track;
    const bool reached = volume->vertical
                             ? point.y >= track.y && point.y <= track.Bottom()
                             : point.x >= track.x && point.x <= track.Right();
    if (!reached) {
      return;
    }
    volume_waits_ = false;
  }
  out.emplace_back(umbra::ui::Intent{
      umbra::ui::SetVolume{.volume = SliderFraction(*volume, point)}});
}

void InputTranslator::OnMouseButton(const SDL_MouseButtonEvent& button,
                                    const Layout& layout, bool chrome_visible,
                                    std::span<const std::string> seek_devices,
                                    std::vector<Input>& out) {
  if (button.button == SDL_BUTTON_RIGHT &&
      button.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      button.which != SDL_TOUCH_MOUSEID) {
    if (press_device_ == button.which && drag_ != Drag::kNone) {
      ReleaseDrag(out);
    } else if (!press_device_.has_value() && !TouchWheelActive() &&
               chrome_visible && !layout.statistics_code.has_value() &&
               layout.HitTest({button.x, button.y}) == ControlId::kSettings) {
      out.emplace_back(
          umbra::ui::Intent{umbra::ui::ShowStatisticsCode{.touch = true}});
    }
    return;
  }
  if (button.button != SDL_BUTTON_LEFT) {
    return;
  }
  const bool touch = button.which == SDL_TOUCH_MOUSEID;
  const Point point{button.x, button.y};
  if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    if (!press_device_.has_value()) {
      press_device_ = button.which;
      if (layout.statistics_code.has_value()) {
        interaction_.pressed = std::nullopt;
        swipe_ = Swipe{.start = point, .touch = touch};
        return;
      }
      OnButtonDown(point, touch, layout, chrome_visible, out);
      if (interaction_.pressed == ControlId::kSettings) {
        PressStatistics(button, point, out);
      }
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
    if (ReleaseStatistics(point, layout, out)) {
      return;
    }
    OnButtonUp(button, point, layout, chrome_visible, seek_devices, out);
    EndStatisticsPress(out);
  }
}

bool InputTranslator::PrepareTouchPress(Point point, const Layout& layout,
                                        bool chrome_visible,
                                        std::vector<Input>& out) {
  touch_seek_ended_ = false;
  interaction_.hover.reset();
  interaction_.menu_row.reset();
  const auto on = [&layout, point](ControlId id) {
    const ControlLayout* control = layout.Find(id);
    return control != nullptr && control->hit.Contains(point);
  };
  dismissing_volume_ = chrome_visible && layout.volume_hover.has_value() &&
                       !on(ControlId::kMute) && !on(ControlId::kVolume);
  volume_hovered_ = false;
  if (dismissing_volume_ || !OverVolume(point, layout)) {
    CloseVolume();
  }
  Leave(out);
  if (dismissing_volume_) {
    surface_click_.reset();
  }
  return dismissing_volume_;
}

void InputTranslator::OnButtonDown(Point point, bool touch,
                                   const Layout& layout, bool chrome_visible,
                                   std::vector<Input>& out) {
  dismissing_volume_ = false;
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
  pressed_clock_.reset();
  pressed_play_.reset();
  chrome_visible_at_press_ = chrome_visible;
  if (touch && PrepareTouchPress(point, layout, chrome_visible, out)) {
    return;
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
  if (OnNoticeButton(point, layout, true, out)) {
    return;
  }
  if (OnMenuButton(point, layout, true, out)) {
    if (touch && menu_press_ && !menu_press_->header &&
        layout.MenuCoversChrome()) {
      menu_touch_y_ = point.y;
    }
    return;
  }
  if (layout.OnUpNext(point)) {
    interaction_.pressed = layout.HitUpNext(point);
    return;
  }
  std::optional<ControlId> hit =
      chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  if (chrome_visible && !hit.has_value()) {
    if (layout.centre_play && layout.centre_play->pressable &&
        layout.centre_play->box.Contains(point)) {
      pressed_play_ = layout.centre_play->box;
      return;
    }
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
  if (control->id == ControlId::kPlayPause) {
    pressed_play_ = control->hit;
  }
  PressControl(*control, point, touch, layout, out);
}

void InputTranslator::PressControl(const ControlLayout& control, Point point,
                                   bool touch, const Layout& layout,
                                   std::vector<Input>& out) {
  volume_pull_.reset();
  volume_held_.reset();
  volume_waits_ = false;
  if (control.id == ControlId::kSeekBar) {
    if (touch && control.growth == TrackGrowth::kFromEdge) {
      using_touch_ = true;
    }
    drag_ = Drag::kSeek;
    held_seek_x_ = point.x;
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::ScrubBegin{.fraction = SliderFraction(control, point.x)}});
  } else if (control.slider) {
    drag_ = Drag::kVolume;
    volume_close_us_.reset();
    if (touch) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
    } else if (!pointer_in_band_) {
      pointer_in_band_ = true;
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerEntered{}});
    }
    const float stay = touch ? kVolumeStayFingerPx : kVolumeStayMousePx;
    if (layout.volume_right_group && volume_opened_at_.has_value() &&
        std::hypot(point.x - volume_opened_at_->x,
                   point.y - volume_opened_at_->y) < stay) {
      volume_held_ = point;
      volume_held_finger_ = touch;
      return;
    }
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::SetVolume{.volume = SliderFraction(control, point)}});
  } else {
    interaction_.pressed = control.id;
    if (control.id == ControlId::kMute && layout.volume_available &&
        (!touch || layout.viewport.width >= kSmallPlayerWidth)) {
      volume_pull_ = point;
    }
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
  const float width = layout.viewport.width;
  int step = point.x < width / 2.0F ? -1 : 1;
  if (touch) {
    step = point.x < width * 0.35F ? -1 : point.x > width * 0.65F ? 1 : 0;
  }
  const bool matches =
      previous && previous->step == step && previous->device == button.which;
  const bool double_tap =
      matches &&
      (touch ? now_us_ - previous->time_us < kTouchDoubleTapUs &&
                   std::hypot(point.x - previous->point.x,
                              point.y - previous->point.y) <= kDoubleTapDistance
             : button.clicks >= 2);
  if (enabled && step != 0 && double_tap) {
    if (previous->toggled_play) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::TogglePlay{}});
    }
    out.emplace_back(umbra::ui::Intent{umbra::ui::SeekSteps{
        .steps = step,
        .chrome_visible =
            touch ? std::optional{previous->chrome_visible} : std::nullopt}});
  } else {
    const bool toggle_play = !touch || layout.touch_picture_play_pause;
    if (enabled && step != 0) {
      surface_click_ = SurfaceClick{.device = button.which,
                                    .step = step,
                                    .chrome_visible = chrome_visible_at_press_,
                                    .toggled_play = toggle_play,
                                    .point = point,
                                    .time_us = now_us_};
    }
    if (toggle_play) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::TogglePlay{}});
    } else {
      out.emplace_back(umbra::ui::Intent{umbra::ui::ToggleControls{}});
    }
  }
}

void InputTranslator::ReleaseControl(const SDL_MouseButtonEvent& button,
                                     ControlId control, const Layout& layout,
                                     std::vector<Input>& out) {
  const bool tapped_volume =
      button.which == SDL_TOUCH_MOUSEID && control == ControlId::kMute &&
      layout.volume_available && layout.viewport.width >= kSmallPlayerWidth;
  if (tapped_volume) {
    CloseVolumeAfter(kVolumeTapUs);
  }
  if (tapped_volume && !volume_tapped_) {
    volume_tapped_ = true;
    volume_opened_at_ = Point{button.x, button.y};
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
    return;
  }
  out.emplace_back(umbra::ui::Intent{umbra::ui::Activate{.id = control}});
}

void InputTranslator::FinishVolumeDrag(bool touch, Point point,
                                       const Layout& layout,
                                       std::vector<Input>& out) {
  if (touch) {
    volume_tapped_ = true;
    CloseVolumeAfter(kVolumeTouchDragLeaveUs);
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
    return;
  }
  volume_hovered_ = true;
  UpdateVolumeHover(OverVolume(point, layout), kVolumeMouseLeaveUs);
  if (LeavesVolumeBand(volume_leave_pending_, pointer_in_band_, point,
                       layout)) {
    pointer_in_band_ = false;
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeft{}});
  }
}

void InputTranslator::OnButtonUp(const SDL_MouseButtonEvent& button,
                                 Point point, const Layout& layout,
                                 bool chrome_visible,
                                 std::span<const std::string> seek_devices,
                                 std::vector<Input>& out) {
  if (std::exchange(dismissing_volume_, false)) {
    return;
  }
  const auto previous = std::exchange(surface_click_, std::nullopt);
  menu_touch_y_.reset();
  const auto pressed_clock = std::exchange(pressed_clock_, std::nullopt);
  const auto pressed_play = std::exchange(pressed_play_, std::nullopt);
  if (!layout.provider_reserved.Empty() &&
      layout.provider_reserved.Contains(point)) {
    CancelPress(out);
    return;
  }
  if (drag_ == Drag::kNone && (OnNoticeButton(point, layout, false, out) ||
                               OnMenuButton(point, layout, false, out))) {
    return;
  }
  std::optional<ControlId> hit =
      chrome_visible ? layout.HitTest(point) : std::optional<ControlId>();
  if (layout.OnUpNext(point)) {
    hit = layout.HitUpNext(point);
  }
  volume_pull_.reset();
  if (drag_ == Drag::kSeek) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubEnd{}});
  } else if (drag_ == Drag::kVolume && volume_held_.has_value()) {
    volume_held_.reset();
    out.emplace_back(
        umbra::ui::Intent{umbra::ui::Activate{.id = ControlId::kMute}});
  } else if (drag_ == Drag::kVolume && layout.volume_available) {
    FinishVolumeDrag(button.which == SDL_TOUCH_MOUSEID, point, layout, out);
  } else if (hit.has_value() && hit == interaction_.pressed) {
    ReleaseControl(button, *hit, layout, out);
  } else if (pressed_play && pressed_play->Contains(point) && chrome_visible) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::TogglePlay{}});
  } else if (pressed_clock && chrome_visible && !hit.has_value() &&
             layout.HitClock(point) == pressed_clock) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::CycleTimeMode{}});
  } else if (press_started_on_video_ && !hit.has_value() &&
             !layout.OnUpNext(point) &&
             !(chrome_visible && layout.InBand(point))) {
    OnSurfaceRelease(button, point, layout, previous, seek_devices, out);
  }
  drag_ = Drag::kNone;
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
}

void InputTranslator::ReleaseDrag(std::vector<Input>& out) {
  EndScroll(out);
  if (drag_ == Drag::kNone) {
    return;
  }
  if (drag_ == Drag::kSeek) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubEnd{}});
  } else {
    CloseVolumeAfter(kVolumeMouseLeaveUs);
  }
  drag_ = Drag::kNone;
  interaction_.pressed = std::nullopt;
  press_device_.reset();
  held_touch_release_.reset();
  press_started_on_video_ = false;
}

void InputTranslator::CancelPress(std::vector<Input>& out) {
  dismissing_volume_ = false;
  volume_pull_.reset();
  volume_held_.reset();
  volume_waits_ = false;
  if (drag_ == Drag::kVolume) {
    CloseVolume();
  }
  if (drag_ == Drag::kSeek || Scrolling()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubCancel{}});
  }
  scroll_.reset();
  touch_wheel_.reset();
  wheel_lift_ns_.reset();
  drag_ = Drag::kNone;
  interaction_.pressed = std::nullopt;
  press_started_on_video_ = false;
  pressed_clock_.reset();
  surface_click_.reset();
  menu_press_.reset();
  menu_touch_y_.reset();
  menu_close_press_ = false;
  notice_press_.reset();
  menu_dismiss_.reset();
  swipe_.reset();
  wheel_swipe_.reset();
  if (hold_.has_value() || key_hold_) {
    hold_.reset();
    key_hold_ = false;
    out.emplace_back(umbra::ui::Intent{umbra::ui::CancelStatisticsHold{}});
  }
}

std::optional<double> InputTranslator::TouchSeekFraction(
    const Layout& layout) const {
  const ControlLayout* line = layout.Find(ControlId::kSeekBar);
  if (line == nullptr || line->track.Empty()) {
    return std::nullopt;
  }
  if (touch_wheel_ && touch_wheel_->control == ControlId::kSeekBar) {
    return SliderFraction(*line, static_cast<float>(touch_wheel_->position));
  }
  if (drag_ == Drag::kSeek && press_device_ == SDL_TOUCH_MOUSEID) {
    return SliderFraction(*line, held_seek_x_);
  }
  return std::nullopt;
}

std::optional<ControlId> InputTranslator::TouchWheelTarget(
    const TouchWheel& wheel, const Layout& layout, bool chrome_visible) const {
  if (!wheel.finger || wheel.lift || wheel.momentum ||
      press_device_.has_value() || layout.menu || layout.error ||
      layout.statistics_code || layout.statistics_panel ||
      layout.provider_reserved.Contains(wheel.position)) {
    return std::nullopt;
  }
  if (OverVolume(wheel.position, layout)) {
    if (chrome_visible && WheelVolume(layout) != nullptr &&
        (layout.viewport.width >= kSmallPlayerWidth || VolumeOpen())) {
      return ControlId::kVolume;
    }
    return std::nullopt;
  }
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (seek == nullptr || seek->track.Empty() || layout.seek_hidden ||
      layout.ad_track || layout.ad_bar) {
    return std::nullopt;
  }
  const Rect& track = seek->track;
  const Point point = wheel.position;
  if (point.x > track.x - kTouchSeekSide &&
      point.x < track.Right() + kTouchSeekSide &&
      point.y > track.y - kTouchSeekAbove &&
      point.y < track.Bottom() + kTouchSeekBelow) {
    return ControlId::kSeekBar;
  }
  return std::nullopt;
}

bool InputTranslator::TranslateTouchWheel(const TouchWheel& wheel,
                                          const Layout& layout,
                                          std::optional<ControlId> target,
                                          std::int64_t now_us, double volume,
                                          std::vector<Input>& out) {
  now_us_ = now_us;
  if (touch_wheel_ &&
      !WithinScrollGesture(wheel.time_ns, touch_wheel_->time_ns)) {
    EndScroll(out);
  }
  if (wheel.lift || wheel.momentum) {
    const auto recent = [&wheel](Uint64 time_ns) {
      return wheel.time_ns >= time_ns && wheel.time_ns - time_ns < 400'000'000;
    };
    const bool seek_scroll = scroll_ && recent(scroll_->time_ns);
    const bool volume_scroll =
        volume_scroll_ && recent(volume_scroll_->time_ns);
    const bool draining = wheel_lift_ns_ && recent(*wheel_lift_ns_);
    if (!touch_wheel_ && !seek_scroll && !volume_scroll && !draining)
      return false;
    wheel_lift_ns_ = wheel.time_ns;
    if (volume_scroll) {
      volume_scroll_.reset();
      CloseVolumeAfter(900'000);
    }
    EndScroll(out);
    return true;
  }
  const bool starting = !touch_wheel_.has_value();
  if (starting && !target) return false;
  const ControlId id = starting ? *target : touch_wheel_->control;
  const ControlLayout* line =
      id == ControlId::kSeekBar ? layout.Find(id) : WheelVolume(layout);
  if (line == nullptr || line->track.Empty()) {
    EndScroll(out);
    return false;
  }
  if (starting) {
    EndScroll(out);
    using_touch_ = true;
    touch_seek_ended_ = false;
    interaction_.hover.reset();
    interaction_.keyboard = false;
    const bool seek = id == ControlId::kSeekBar;
    const bool on_slider =
        !seek && VolumeOpen() && line->hit.Contains(wheel.position);
    touch_wheel_ = WheelContact{
        .control = id,
        .contact = wheel.position,
        .position = seek        ? wheel.position.x
                    : on_slider ? SliderFraction(*line, wheel.position)
                                : volume,
        .time_ns = wheel.time_ns};
    if (seek) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubBegin{
          .fraction = SliderFraction(*line, wheel.position)}});
    } else {
      volume_open_us_.reset();
      volume_close_us_.reset();
      volume_hovered_ = true;
    }
  }
  WheelContact& contact = *touch_wheel_;
  contact.time_ns = wheel.time_ns;
  if (id == ControlId::kSeekBar) {
    if (std::abs(wheel.position.x - contact.contact.x) > 1) {
      contact.contact = wheel.position;
      contact.position = wheel.position.x;
    } else {
      contact.position += wheel.motion.x;
    }
    if (!starting) {
      contact.position =
          std::clamp(contact.position, static_cast<double>(line->track.x),
                     static_cast<double>(line->track.Right()));
    }
    if (!starting || contact.position != wheel.position.x) {
      out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubMove{
          .fraction =
              SliderFraction(*line, static_cast<float>(contact.position))}});
    }
  } else {
    const double movement =
        line->vertical ? -wheel.motion.y
                       : (line->rtl ? -wheel.motion.x : wheel.motion.x);
    const double length = line->vertical ? kVolumeRangePx : line->track.width;
    contact.position =
        std::clamp(contact.position + movement / length, 0.0, 1.0);
    out.emplace_back(
        umbra::ui::Intent{umbra::ui::SetVolume{.volume = contact.position}});
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerActivity{}});
  }
  return true;
}

void InputTranslator::EndScroll(std::vector<Input>& out,
                                std::optional<std::int64_t> now_us) {
  if (now_us.has_value()) now_us_ = *now_us;
  if (Scrolling()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubEnd{}});
  }
  if (scroll_ && (!wheel_lift_ns_ || scroll_->time_ns > *wheel_lift_ns_)) {
    wheel_lift_ns_ = scroll_->time_ns;
  }
  if (touch_wheel_) {
    if (!wheel_lift_ns_ || touch_wheel_->time_ns > *wheel_lift_ns_) {
      wheel_lift_ns_ = touch_wheel_->time_ns;
    }
    if (touch_wheel_->control == ControlId::kSeekBar) {
      touch_seek_ended_ = true;
    } else {
      CloseVolumeAfter(kVolumeTouchDragLeaveUs);
    }
  }
  touch_wheel_.reset();
  scroll_.reset();
}

void InputTranslator::MoveScroll(const SDL_MouseWheelEvent& wheel,
                                 const ControlLayout& seek,
                                 std::vector<Input>& out) {
  if (!scroll_.has_value()) {
    return;
  }
  Scroll& scroll = *scroll_;
  const float vertical_motion = ScrollAxisDelta(wheel, true);
  const float horizontal_motion = ScrollAxisDelta(wheel, false);
  const float axis_travel = scroll.vertical
                                ? scroll.travel_y + vertical_motion
                                : scroll.travel_x + horizontal_motion;
  const float other_travel = scroll.vertical
                                 ? scroll.travel_x + horizontal_motion
                                 : scroll.travel_y + vertical_motion;
  if (!scroll.scrubbing && std::abs(other_travel) > std::abs(axis_travel)) {
    scroll.vertical = !scroll.vertical;
    scroll.position = scroll.origin;
    scroll.travel_x = 0;
    scroll.travel_y = 0;
    ResetWheelGlide(scroll);
  }
  const float motion = ScrollAxisDelta(wheel, scroll.vertical);
  TrackWheelGlide(scroll, motion, wheel.timestamp);
  if (!scroll.gliding) {
    scroll.travel_x += horizontal_motion;
    scroll.travel_y += vertical_motion;
    scroll.position += motion;
  }
  const float minimum = seek.vertical ? seek.track.y : seek.track.x;
  const float maximum = seek.vertical ? seek.track.y + seek.track.height
                                      : seek.track.x + seek.track.width;
  scroll.position = std::clamp(scroll.position, minimum, maximum);
  if (!scroll.scrubbing) {
    const float travel = scroll.vertical ? scroll.travel_y : scroll.travel_x;
    if (std::abs(travel) < kScrollThreshold) {
      return;
    }
    scroll.scrubbing = true;
    out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubBegin{
        .fraction = SliderFraction(
            seek, seek.vertical
                      ? Point{seek.track.Centre().x, scroll.origin}
                      : Point{scroll.origin, seek.track.Centre().y})}});
  }
  out.emplace_back(umbra::ui::Intent{umbra::ui::ScrubMove{
      .fraction = SliderFraction(
          seek, seek.vertical
                    ? Point{seek.track.Centre().x, scroll.position}
                    : Point{scroll.position, seek.track.Centre().y})}});
}

bool InputTranslator::ContinueSeekScroll(const SDL_MouseWheelEvent& wheel,
                                         const Layout& layout,
                                         bool seek_scroll_allowed,
                                         std::vector<Input>& out) {
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  if (scroll_.has_value() &&
      (!seek_scroll_allowed || seek == nullptr ||
       wheel.which != scroll_->device ||
       !WithinScrollGesture(wheel.timestamp, scroll_->time_ns))) {
    EndScroll(out);
  }
  if (!scroll_.has_value()) {
    return false;
  }
  MoveScroll(wheel, *seek, out);
  return true;
}

bool InputTranslator::ContinueVolumeScroll(const SDL_MouseWheelEvent& wheel,
                                           const Layout& layout,
                                           bool volume_scroll_allowed,
                                           std::vector<Input>& out) {
  if (volume_scroll_.has_value() &&
      (!volume_scroll_allowed || wheel.which != volume_scroll_->device ||
       !WithinScrollGesture(wheel.timestamp, volume_scroll_->time_ns))) {
    volume_scroll_.reset();
  }
  if (!volume_scroll_.has_value()) {
    return false;
  }
  VolumeScroll& volume = *volume_scroll_;
  const bool vertical = wheel.x == 0 && wheel.y == 0
                            ? volume.vertical
                            : std::abs(wheel.y) >= std::abs(wheel.x);
  if (volume.vertical != vertical) {
    volume.vertical = vertical;
    volume.range_px = VolumeScrollRange(layout, vertical);
    ResetWheelGlide(volume);
  }
  const float motion = ScrollAxisDelta(wheel, vertical);
  TrackWheelGlide(volume, motion, wheel.timestamp);
  if (!volume.gliding) {
    volume.position += static_cast<double>(motion) / volume.range_px;
  }
  volume.position = std::clamp(volume.position, 0.0, 1.0);
  UpdateVolumeHover(true, kVolumeHoverLeaveUs);
  volume_scroll_ns_ = wheel.timestamp;
  out.emplace_back(
      umbra::ui::Intent{umbra::ui::SetVolume{.volume = volume.position}});
  return true;
}

bool InputTranslator::StartSeekScroll(const SDL_MouseWheelEvent& wheel,
                                      const ControlLayout& seek, bool vertical,
                                      double current_seek_fraction,
                                      std::vector<Input>& out) {
  const int ticks =
      IsWheelNotch(wheel, vertical) ? WheelAxisTicks(wheel, vertical) : 0;
  if (ticks != 0) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::SeekSteps{.steps = ticks}});
    return true;
  }
  if (ScrollAxisDelta(wheel, vertical) == 0) {
    return true;
  }
  const double fraction = std::clamp(current_seek_fraction, 0.0, 1.0);
  float position = 0;
  if (seek.vertical) {
    position = seek.track.Bottom() -
               (static_cast<float>(fraction) * seek.track.height);
  } else if (seek.rtl) {
    position =
        seek.track.Right() - (static_cast<float>(fraction) * seek.track.width);
  } else {
    position = seek.track.x + (static_cast<float>(fraction) * seek.track.width);
  }
  scroll_ = Scroll{.device = wheel.which,
                   .origin = position,
                   .position = position,
                   .travel_x = 0,
                   .travel_y = 0,
                   .scrubbing = false,
                   .time_ns = wheel.timestamp,
                   .vertical = vertical,
                   .last_delta = 0,
                   .gliding = false,
                   .decay = {}};
  MoveScroll(wheel, seek, out);
  return true;
}

void InputTranslator::StartVolumeScroll(const SDL_MouseWheelEvent& wheel,
                                        const Layout& layout,
                                        double current_volume,
                                        std::vector<Input>& out) {
  const bool volume_vertical = std::abs(wheel.y) >= std::abs(wheel.x);
  const int ticks = IsWheelNotch(wheel, volume_vertical)
                        ? WheelAxisTicks(wheel, volume_vertical)
                        : 0;
  UpdateVolumeHover(true, kVolumeHoverLeaveUs);
  volume_scroll_ns_ = wheel.timestamp;
  if (ticks != 0) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::VolumeSteps{.steps = ticks}});
    return;
  }
  const float motion = ScrollAxisDelta(wheel, volume_vertical);
  if (motion == 0) {
    return;
  }
  volume_scroll_ =
      VolumeScroll{.device = wheel.which,
                   .position = current_volume,
                   .last_delta = motion,
                   .time_ns = wheel.timestamp,
                   .gliding = false,
                   .vertical = volume_vertical,
                   .range_px = VolumeScrollRange(layout, volume_vertical),
                   .decay = {}};
  volume_scroll_->position =
      std::clamp(volume_scroll_->position +
                     (static_cast<double>(motion) / volume_scroll_->range_px),
                 0.0, 1.0);
  out.emplace_back(umbra::ui::Intent{
      umbra::ui::SetVolume{.volume = volume_scroll_->position}});
}

void InputTranslator::OnWheel(const SDL_MouseWheelEvent& wheel,
                              const Layout& layout, bool chrome_visible,
                              bool seek_scroll_allowed,
                              bool volume_scroll_allowed, double current_volume,
                              double current_seek_fraction,
                              std::vector<Input>& out) {
  if (wheel.which == SDL_TOUCH_MOUSEID ||
      (press_device_.has_value() && press_device_ != wheel.which)) {
    return;
  }
  if (!press_device_.has_value()) {
    using_touch_ = false;
  }
  if (ContinueSeekScroll(wheel, layout, seek_scroll_allowed, out)) {
    return;
  }
  if (ContinueVolumeScroll(wheel, layout, volume_scroll_allowed, out)) {
    return;
  }
  const Point point{wheel.mouse_x, wheel.mouse_y};
  if (layout.provider_reserved.Contains(point)) {
    return;
  }
  const bool over_menu =
      layout.menu.has_value() && layout.menu->panel.Contains(point);
  const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
  const bool over_volume_area =
      !over_menu && chrome_visible && OverVolume(point, layout);
  const bool over_volume = volume_scroll_allowed && over_volume_area;
  const bool over_seek = !over_menu && !over_volume_area && chrome_visible &&
                         seek != nullptr && NearSeekLine(point, *seek);
  const bool changing_volume =
      volume_scroll_ns_.has_value() &&
      WithinScrollGesture(wheel.timestamp, *volume_scroll_ns_);
  const bool vertical = std::abs(wheel.y) >= std::abs(wheel.x);
  if (seek_scroll_allowed && over_seek && drag_ == Drag::kNone &&
      !changing_volume) {
    static_cast<void>(
        StartSeekScroll(wheel, *seek, vertical, current_seek_fraction, out));
    return;
  }
  if (over_menu) {
    const float delta = WheelAxisDelta(wheel, true);
    if (delta == 0) {
      return;
    }
    out.emplace_back(umbra::ui::Intent{umbra::ui::MenuNavigate{
        .direction = delta > 0 ? umbra::ui::Direction::kUp
                               : umbra::ui::Direction::kDown}});
    return;
  }
  volume_hovered_ = volume_hovered_ || over_volume;
  if (!over_volume || over_seek) {
    return;
  }
  StartVolumeScroll(wheel, layout, current_volume, out);
}

void InputTranslator::ReleaseInMenu(const MenuLayout& menu,
                                    std::optional<std::size_t> row,
                                    bool over_close, std::vector<Input>& out) {
  const bool close = std::exchange(menu_close_press_, false) && over_close;
  const auto started = std::exchange(menu_press_, std::nullopt);
  if (close) {
    out.emplace_back(
        umbra::ui::Intent{umbra::ui::OpenMenu{.presented_page = menu.page}});
    return;
  }
  if (!started || !row) {
    return;
  }
  const MenuRowLayout& picked = menu.rows[*row];
  if (picked.target != started->target || picked.header != started->header) {
    return;
  }
  if (picked.header) {
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::MenuBack{.presented_page = picked.target}});
  } else {
    umbra::ui::MenuPick pick{.index = static_cast<std::uint32_t>(picked.item),
                             .presented_item = picked.target,
                             .section = std::nullopt};
    if (picked.section >= 0) {
      pick.section = static_cast<std::uint32_t>(picked.section);
    }
    out.emplace_back(umbra::ui::Intent{std::move(pick)});
  }
}

void InputTranslator::PressStatistics(const SDL_MouseButtonEvent& button,
                                      Point point, std::vector<Input>& out) {
  const bool touch = button.which == SDL_TOUCH_MOUSEID;
  hold_ = Hold{.device = button.which, .start = point, .touch = touch};
  out.emplace_back(umbra::ui::Intent{
      umbra::ui::BeginStatisticsHold{.touch = touch, .key = false}});
}

void InputTranslator::MoveStatisticsPress(const SDL_MouseMotionEvent& motion,
                                          std::vector<Input>& out) {
  if (!hold_.has_value() || hold_->device != motion.which) {
    return;
  }
  out.emplace_back(umbra::ui::Intent{umbra::ui::MoveStatisticsHold{
      .distance_px =
          std::hypot(motion.x - hold_->start.x, motion.y - hold_->start.y)}});
}

void InputTranslator::EndMouseStatisticsPress(std::vector<Input>& out) {
  if (hold_.has_value() && !hold_->touch) {
    EndStatisticsPress(out);
  }
}

void InputTranslator::EndStatisticsKey(const SDL_KeyboardEvent& key,
                                       std::vector<Input>& out) {
  if (key_hold_ && KeyName(key.key, SDL_KMOD_NONE) == "Enter") {
    key_hold_ = false;
    out.emplace_back(umbra::ui::Intent{umbra::ui::EndStatisticsHold{}});
  }
}

void InputTranslator::OnScroll(
    const SDL_MouseWheelEvent& wheel, const Layout& layout, bool chrome_visible,
    bool seek_scroll_allowed, bool volume_scroll_allowed, double current_volume,
    double current_seek_fraction, std::vector<Input>& out) {
  if (layout.statistics_code.has_value()) {
    SwipeByWheel(wheel, using_touch_, out);
    return;
  }
  wheel_swipe_.reset();
  OnWheel(wheel, layout, chrome_visible, seek_scroll_allowed,
          volume_scroll_allowed, current_volume, current_seek_fraction, out);
}

void InputTranslator::EndStatisticsPress(std::vector<Input>& out) {
  if (hold_.has_value()) {
    hold_.reset();
    out.emplace_back(umbra::ui::Intent{umbra::ui::EndStatisticsHold{}});
  }
}

bool InputTranslator::ReleaseStatistics(Point point, const Layout& layout,
                                        std::vector<Input>& out) {
  const std::optional<Swipe> swipe = std::exchange(swipe_, std::nullopt);
  if (!layout.statistics_code.has_value()) {
    return false;
  }
  interaction_.pressed = std::nullopt;
  drag_ = Drag::kNone;
  press_started_on_video_ = false;
  EndStatisticsPress(out);
  if (!swipe.has_value()) {
    return true;
  }
  const std::optional<umbra::ui::Direction> direction =
      umbra::ui::StatisticsSwipe(point.x - swipe->start.x,
                                 point.y - swipe->start.y);
  if (direction.has_value()) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::EnterStatisticsCode{
        .direction = *direction, .touch = swipe->touch}});
  } else if (layout.statistics_code->result ==
             umbra::ui::StatisticsCodeResult::kPending) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::CloseStatistics{}});
  }
  return true;
}

void InputTranslator::SwipeByWheel(const SDL_MouseWheelEvent& wheel, bool touch,
                                   std::vector<Input>& out) {
  constexpr float kStep = 34;
  constexpr Uint64 kPauseNs = 140'000'000;
  constexpr float kSurge = 1.6F;
  constexpr float kSurgeFloor = 4;
  const float dx = wheel.x * kSwipeScrollPointsPerUnit;
  const float dy = -wheel.y * kSwipeScrollPointsPerUnit;
  const float size = std::max(std::abs(dx), std::abs(dy));
  if (!wheel_swipe_.has_value() ||
      wheel.timestamp - wheel_swipe_->time_ns > kPauseNs ||
      (wheel_swipe_->done && size > wheel_swipe_->size * kSurge &&
       size > kSurgeFloor)) {
    wheel_swipe_ = WheelSwipe{};
  }
  WheelSwipe& gesture = *wheel_swipe_;
  gesture.time_ns = wheel.timestamp;
  gesture.size = size;
  gesture.x -= dx;
  gesture.y -= dy;
  const std::optional<umbra::ui::Direction> direction =
      umbra::ui::StatisticsSwipe(gesture.x, gesture.y);
  if (gesture.done || !direction.has_value() ||
      std::max(std::abs(gesture.x), std::abs(gesture.y)) <= kStep) {
    return;
  }
  gesture.done = true;
  out.emplace_back(umbra::ui::Intent{
      umbra::ui::EnterStatisticsCode{.direction = *direction, .touch = touch}});
}

bool InputTranslator::OnStatisticsKey(const SDL_KeyboardEvent& key,
                                      const std::string& name,
                                      const Layout& layout,
                                      bool settings_focused,
                                      std::vector<Input>& out) {
  std::optional<umbra::ui::Direction> arrow;
  if (key.key == SDLK_UP) {
    arrow = umbra::ui::Direction::kUp;
  } else if (key.key == SDLK_RIGHT) {
    arrow = umbra::ui::Direction::kRight;
  } else if (key.key == SDLK_DOWN) {
    arrow = umbra::ui::Direction::kDown;
  } else if (key.key == SDLK_LEFT) {
    arrow = umbra::ui::Direction::kLeft;
  }
  if ((key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0) {
    return false;
  }
  if ((key.mod & SDL_KMOD_ALT) != 0) {
    if (!arrow.has_value()) {
      return false;
    }
    if (!key.repeat) {
      out.emplace_back(umbra::ui::Intent{
          umbra::ui::EnterStatisticsCode{.direction = *arrow, .touch = false}});
    }
    return true;
  }
  if (layout.statistics_code.has_value()) {
    if (auto intent = umbra::ui::KeyToIntent(name); intent && !key.repeat) {
      out.emplace_back(umbra::ui::KeyboardInput{.intent = *std::move(intent)});
    }
    return true;
  }
  if (name == "Enter" && key_hold_) {
    return true;
  }
  if (name == "Enter" && settings_focused && !layout.menu) {
    if (!key.repeat) {
      key_hold_ = true;
      out.emplace_back(umbra::ui::Intent{
          umbra::ui::BeginStatisticsHold{.touch = false, .key = true}});
    }
    return true;
  }
  if (name == "Escape" && layout.statistics_panel.has_value() && !layout.menu) {
    out.emplace_back(umbra::ui::KeyboardInput{.intent = umbra::ui::Back{}});
    return true;
  }
  return false;
}

bool InputTranslator::OnNoticeButton(Point point, const Layout& layout,
                                     bool pressed, std::vector<Input>& out) {
  const bool over_close =
      layout.notice.has_value() && layout.notice->close_hit.Contains(point);
  if (pressed) {
    notice_press_.reset();
    if (over_close ||
        (layout.notice.has_value() && layout.notice->card.Contains(point))) {
      notice_press_ = over_close;
    }
    return notice_press_.has_value();
  }
  const std::optional<bool> started =
      std::exchange(notice_press_, std::nullopt);
  if (!started.has_value()) {
    return false;
  }
  if (*started && over_close) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::DismissNotice{}});
  }
  return true;
}

bool InputTranslator::OnMenuButton(Point point, const Layout& layout,
                                   bool pressed, std::vector<Input>& out) {
  if (!layout.menu.has_value()) {
    interaction_.menu_row = std::nullopt;
    menu_press_.reset();
    menu_close_press_ = false;
    menu_dismiss_.reset();
    return false;
  }
  const MenuLayout& menu = *layout.menu;
  if (menu.panel.Contains(point)) {
    const std::optional<std::size_t> row = menu.HitRow(point);
    const bool over_close = menu.close && menu.close->hit.Contains(point);
    if (pressed) {
      menu_press_.reset();
      if (row) {
        const auto& picked = menu.rows[*row];
        menu_press_ =
            MenuPress{.target = picked.target, .header = picked.header};
      }
      menu_close_press_ = over_close;
      menu_dismiss_.reset();
      return true;
    }
    ReleaseInMenu(menu, row, over_close, out);
    return true;
  }
  menu_close_press_ = false;
  if (pressed) {
    const std::optional<ControlId> hit = layout.HitTest(point);
    menu_press_.reset();
    menu_dismiss_ = hit.has_value() ? nullptr : menu.page;
    return menu_dismiss_ != nullptr;
  }
  auto dismiss = std::exchange(menu_dismiss_, nullptr);
  menu_press_.reset();
  if (dismiss && !layout.HitTest(point).has_value()) {
    out.emplace_back(umbra::ui::Intent{
        umbra::ui::OpenMenu{.presented_page = std::move(dismiss)}});
    return true;
  }
  return dismiss != nullptr;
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
  float step = 0;
  for (const MenuRowLayout& row : menu.rows) {
    step = std::max(step, row.hit.height);
  }
  if (std::abs(delta) < step) {
    return;
  }
  menu_touch_y_ = point.y;
  out.emplace_back(umbra::ui::Intent{umbra::ui::MenuNavigate{
      .direction = delta > 0 ? umbra::ui::Direction::kUp
                             : umbra::ui::Direction::kDown}});
}

bool InputTranslator::SelectMouseForMotion(const SDL_Event& event) {
  if (event.type != SDL_EVENT_MOUSE_MOTION || press_device_.has_value() ||
      TouchWheelActive() ||
      EventAs<SDL_MouseMotionEvent>(event).which == SDL_TOUCH_MOUSEID) {
    return false;
  }
  if (using_touch_) {
    CloseVolume();
  }
  return std::exchange(using_touch_, false);
}

void InputTranslator::OnKeyDown(const SDL_KeyboardEvent& key,
                                const Layout& layout, bool fullscreen,
                                bool volume_focused, std::vector<Input>& out) {
  EndScroll(out);
  const std::optional<std::string> name = KeyName(key.key, key.mod);
  if (OnStatisticsKey(key, name.value_or(""), layout, settings_focused_, out) ||
      !name.has_value()) {
    return;
  }
  const ControlLayout* volume =
      volume_focused ? layout.Find(ControlId::kVolume) : nullptr;
  if (volume != nullptr) {
    if (auto intent = VolumeKey(*name, *volume)) {
      out.emplace_back(umbra::ui::KeyboardInput{.intent = *std::move(intent)});
      return;
    }
  }
  if (*name == "Escape" && fullscreen && !layout.menu) {
    out.emplace_back(umbra::ui::Intent{umbra::ui::ToggleFullscreen{}});
    return;
  }
  if (auto intent = umbra::ui::KeyToIntent(*name)) {
    out.emplace_back(umbra::ui::KeyboardInput{.intent = *std::move(intent)});
  }
}

bool InputTranslator::RemoveMouseDevice(SDL_MouseID device,
                                        std::vector<Input>& out) {
  if (scroll_.has_value() && scroll_->device == device) {
    EndScroll(out);
  }
  if (volume_scroll_.has_value() && volume_scroll_->device == device) {
    volume_scroll_.reset();
    volume_scroll_ns_.reset();
  }
  return press_device_ == device;
}

std::vector<Input> InputTranslator::Translate(
    const SDL_Event& event, const Layout& layout, bool chrome_visible,
    bool fullscreen, std::span<const std::string> seek_devices,
    bool seek_scroll_allowed, bool volume_focused, std::int64_t now_us,
    bool settings_focused, bool volume_scroll_allowed, double current_volume,
    double current_seek_fraction) {
  now_us_ = now_us;
  std::vector<Input> out;
  if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_KEY_DOWN) {
    if (event.type != SDL_EVENT_KEY_DOWN) {
      interaction_.keyboard = false;
      interaction_.pointer_focus_hidden = true;
    }
    volume_scroll_.reset();
    volume_scroll_ns_.reset();
  }
  if (event.type == SDL_EVENT_KEY_DOWN) {
    interaction_.menu_row.reset();
    const auto name = KeyName(event.key.key, event.key.mod);
    if (name == "Tab" || name == "Shift+Tab" ||
        (layout.menu && name && name->starts_with("Arrow"))) {
      interaction_.keyboard = true;
      interaction_.pointer_focus_hidden = false;
    }
  }
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
      if (TouchWheelActive()) break;
      MoveStatisticsPress(EventAs<SDL_MouseMotionEvent>(event), out);
      SelectMouseForMotion(event);
      if (layout.statistics_code.has_value()) {
        break;
      }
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
        if (!ReleaseStatistics(point, layout, out)) {
          OnButtonUp(*release, point, layout, chrome_visible, seek_devices,
                     out);
          EndStatisticsPress(out);
        }
      }
      break;
    case SDL_EVENT_FINGER_CANCELED:
      if (press_device_ == SDL_TOUCH_MOUSEID) {
        held_touch_release_.reset();
        press_device_.reset();
        touch_seek_ended_ = drag_ == Drag::kSeek;
        CancelPress(out);
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      OnScroll(EventAs<SDL_MouseWheelEvent>(event), layout, chrome_visible,
               seek_scroll_allowed, volume_scroll_allowed, current_volume,
               current_seek_fraction, out);
      break;
    case SDL_EVENT_MOUSE_REMOVED:
      if (!RemoveMouseDevice(EventAs<SDL_MouseDeviceEvent>(event).which, out)) {
        break;
      }
      [[fallthrough]];
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_MINIMIZED:
      ReleaseDrag(out);
      CancelInteraction(out);
      break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      if (volume_hovered_) {
        CloseVolumeAfter(kVolumeMouseLeaveUs);
      }
      interaction_.hover = std::nullopt;
      surface_click_.reset();
      EndMouseStatisticsPress(out);
      if (drag_ == Drag::kVolume) {
        volume_leave_pending_ = true;
        interaction_.pointer.reset();
      } else {
        Leave(out);
        out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeftPlayer{}});
      }
      break;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
      volume_leave_pending_ = false;
      out.emplace_back(umbra::ui::Intent{umbra::ui::PointerEnteredPlayer{}});
      break;
    case SDL_EVENT_KEY_UP:
      EndStatisticsKey(EventAs<SDL_KeyboardEvent>(event), out);
      break;
    case SDL_EVENT_KEY_DOWN:
      settings_focused_ = settings_focused;
      OnKeyDown(EventAs<SDL_KeyboardEvent>(event), layout, fullscreen,
                volume_focused, out);
      break;
    default:
      break;
  }
  if (volume_leave_pending_ && drag_ != Drag::kVolume) {
    volume_leave_pending_ = false;
    Leave(out);
    out.emplace_back(umbra::ui::Intent{umbra::ui::PointerLeftPlayer{}});
  }
  return out;
}

void InputTranslator::CancelInteraction(std::vector<Input>& out) {
  CloseVolume();
  volume_scroll_.reset();
  volume_scroll_ns_.reset();
  interaction_.hover.reset();
  interaction_.menu_row.reset();
  held_touch_release_.reset();
  press_device_.reset();
  CancelPress(out);
  Leave(out);
}

}
