#include "lux/desktop_ui/fullscreen_slide_mac.h"

#import <AppKit/AppKit.h>
#include <SDL3/SDL_properties.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>

#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/input_translator.h"

namespace lux::desktop_ui {
namespace {

constexpr std::int64_t kChromeFadeUs = 120'000;
constexpr CubicBezier kChromeFadeEase{.x1 = 0.25, .y1 = 0.1, .x2 = 0.25, .y2 = 1};

class Slide final : public FullscreenSlideMac {
 public:
  Slide(NSWindow* window, Eligible eligible, HandleWheel handle_wheel, HandleButton handle_button,
        bool monitor)
      : window_(window),
        eligible_(std::move(eligible)),
        handle_wheel_(std::move(handle_wheel)),
        handle_button_(std::move(handle_button)),
        monitor_cursor_(monitor) {
    if (window_ != nil && monitor) {
      Slide* const self = this;
      monitor_ = [NSEvent
          addLocalMonitorForEventsMatchingMask:NSEventMaskMouseMoved | NSEventMaskScrollWheel |
                                               NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp |
                                               NSEventMaskRightMouseDown
                                       handler:^NSEvent*(NSEvent* event) {
                                         return self->Handle(event) ? nil : event;
                                       }];
    }
  }

  ~Slide() override {
    if (monitor_ != nil) {
      [NSEvent removeMonitor:monitor_];
    }
  }

  Slide(const Slide&) = delete;
  Slide& operator=(const Slide&) = delete;

  void Cancel() override {
    tracking_ = false;
    rejected_ = false;
    armed_ = false;
    sliding_ = false;
    draining_ = false;
    unmarked_glide_ = false;
    completed_.reset();
    horizontal_ = 0;
    distance_ = 0;
    last_delta_ = 0;
    decay_count_ = 0;
    offset_ = 0;
    velocity_ = 0;
    magnet_ = 0;
  }

  void SetMotionEnabled(bool enabled) override {
    motion_enabled_ = enabled;
    if (!enabled) {
      offset_ = 0;
      velocity_ = 0;
      magnet_ = 0;
      chrome_fade_.Snap(true);
      chrome_opacity_ = 1;
    }
  }

  [[nodiscard]] float PictureOffset() const override {
    return static_cast<float>(fullscreen_ ? offset_ : -offset_);
  }

  [[nodiscard]] float ChromeOpacity() const override { return chrome_opacity_; }

  [[nodiscard]] bool IsAnimating() const override {
    return motion_enabled_ && (PictureMoving() || chrome_opacity_ < 1);
  }

  [[nodiscard]] bool IsTracking() const override { return tracking_; }

  std::optional<FullscreenSlideCompletion> TakeCompletion() override {
    return std::exchange(completed_, std::nullopt);
  }

  void Tick() override { TickAt(NSProcessInfo.processInfo.systemUptime); }

  void TickAt(double time) {
    ExpireContact(time);
    UpdateMotion(time);
    UpdateChrome(time);
  }

  bool Handle(NSEvent* event) {
    if (event.window != window_ || window_ == nil) {
      if (event.type == NSEventTypeScrollWheel && tracking_) {
        Cancel();
      }
      return false;
    }
    NSView* const view = window_.contentView;
    if (view == nil) {
      return false;
    }
    NSPoint location = [view convertPoint:event.locationInWindow fromView:nil];
    if (!view.isFlipped) {
      location.y = NSHeight(view.bounds) - location.y;
    }
    const Point point{static_cast<float>(location.x), static_cast<float>(location.y)};
    if (event.type == NSEventTypeMouseMoved) {
      if (monitor_cursor_ && event.deltaX == 0 && event.deltaY == 0) return false;
      history_.at(next_) = {.point = point, .time = event.timestamp};
      next_ = (next_ + 1) % history_.size();
      count_ = std::min(count_ + 1, history_.size());
      return false;
    }
    if (event.type != NSEventTypeScrollWheel) {
      return HandlePress(event, point);
    }
    ExpireContact(event.timestamp);
    if ((event.modifierFlags & NSEventModifierFlagControl) != 0) {
      return true;
    }
    const bool finger = Elsewhere(point, event.timestamp);
    if (event.phase == NSEventPhaseBegan) draining_ = false;
    if (!tracking_ && !draining_ && !unmarked_glide_ && handle_wheel_ &&
        event.hasPreciseScrollingDeltas && handle_wheel_(MakeTouchWheel(event, point, finger))) {
      return true;
    }
    const bool consumed = HandleScroll(event, point, finger);
    UpdateChrome(event.timestamp);
    return consumed;
  }

 private:
  struct Cursor {
    Point point;
    double time = 0;
  };

  struct Decay {
    double ratio = 0;
    double distance = 0;
    bool armed = false;
  };

  static Uint64 TimeNs(NSEvent* event) {
    return static_cast<Uint64>(std::llround(event.timestamp * 1'000'000'000));
  }

  bool HandlePress(NSEvent* event, Point point) {
    if (!handle_button_ || (event.modifierFlags & NSEventModifierFlagControl) != 0) return false;
    if (event.type == NSEventTypeLeftMouseDown) {
      touch_pressed_ = Elsewhere(point, event.timestamp);
      if (!touch_pressed_) return false;
      handle_button_(point, TimeNs(event), TouchButton::kDown);
      return true;
    }
    if (event.type == NSEventTypeLeftMouseUp && std::exchange(touch_pressed_, false)) {
      handle_button_(point, TimeNs(event), TouchButton::kUp);
      return true;
    }
    if (event.type == NSEventTypeRightMouseDown && Elsewhere(point, event.timestamp)) {
      handle_button_(point, TimeNs(event), TouchButton::kContextMenu);
      return true;
    }
    return false;
  }

  static TouchWheel MakeTouchWheel(NSEvent* event, Point point, bool finger) {
    const double direction = event.directionInvertedFromDevice ? 1.0 : -1.0;
    return {
        .position = point,
        .motion = {static_cast<float>(event.scrollingDeltaX * direction),
                   static_cast<float>(event.scrollingDeltaY * direction)},
        .time_ns = TimeNs(event),
        .finger = finger,
        .lift = event.phase == NSEventPhaseEnded || event.phase == NSEventPhaseCancelled,
        .momentum = event.momentumPhase != NSEventPhaseNone,
    };
  }

  bool HandleScroll(NSEvent* event, Point point, bool finger) {
    if (draining_ && event.momentumPhase != NSEventPhaseNone) {
      if (event.momentumPhase == NSEventPhaseEnded ||
          event.momentumPhase == NSEventPhaseCancelled) {
        draining_ = false;
      }
      return true;
    }
    if (unmarked_glide_) {
      if (event.phase != NSEventPhaseBegan && event.timestamp < last_time_ + 0.180) {
        last_time_ = event.timestamp;
        return true;
      }
      unmarked_glide_ = false;
    }
    if (completed_.has_value()) {
      return false;
    }
    if (tracking_ && !eligible_(origin_, fullscreen_)) {
      Cancel();
      return false;
    }
    if (event.phase == NSEventPhaseCancelled) {
      const bool consumed = tracking_;
      Cancel();
      return consumed;
    }
    if (tracking_ && event.phase == NSEventPhaseEnded) {
      Finish();
      draining_ = true;
      return true;
    }
    if (event.momentumPhase != NSEventPhaseNone) {
      if (!tracking_) {
        return false;
      }
      Finish();
      draining_ = event.momentumPhase != NSEventPhaseEnded;
      return true;
    }
    if (!tracking_ && !BeginTracking(event, point, finger)) {
      return false;
    }
    return ApplyDelta(event);
  }

  bool BeginTracking(NSEvent* event, Point point, bool finger) {
    if (rejected_ && event.timestamp < last_time_ + 0.420 && event.phase != NSEventPhaseBegan) {
      last_time_ = event.timestamp;
      return false;
    }
    rejected_ = false;
    draining_ = false;
    if (!event.hasPreciseScrollingDeltas ||
        (event.modifierFlags & NSEventModifierFlagControl) != 0 ||
        (event.scrollingDeltaX == 0 && event.scrollingDeltaY == 0) || !finger) {
      return false;
    }
    const bool inline_ok = eligible_(point, false);
    const bool fullscreen_ok = eligible_(point, true);
    if (!inline_ok && !fullscreen_ok) {
      return false;
    }
    fullscreen_ = fullscreen_ok;
    origin_ = point;
    horizontal_ = 0;
    distance_ = 0;
    last_delta_ = 0;
    decay_count_ = 0;
    tracking_ = true;
    return true;
  }

  bool ApplyDelta(NSEvent* event) {
    last_time_ = event.timestamp;
    horizontal_ += std::abs(event.scrollingDeltaX);
    double dy = event.scrollingDeltaY;
    if (event.directionInvertedFromDevice) {
      dy = -dy;
    }
    if (sliding_ && event.phase == NSEventPhaseNone && dy != 0 && Gliding(dy)) {
      distance_ = decay_.front().distance;
      armed_ = decay_.front().armed;
      unmarked_glide_ = true;
      Finish();
      return true;
    }
    if (event.phase != NSEventPhaseNone) {
      last_delta_ = 0;
      decay_count_ = 0;
    }
    distance_ += fullscreen_ ? -dy : dy;
    if (!sliding_ && (distance_ < 0 || horizontal_ > std::max(4.0, distance_))) {
      tracking_ = false;
      rejected_ = true;
      return false;
    }
    if (!sliding_ && std::hypot(horizontal_, distance_) >= 14) {
      if (distance_ < 2 * horizontal_) {
        tracking_ = false;
        rejected_ = true;
        return false;
      }
      if (!PictureMoving()) {
        motion_time_ = event.timestamp;
      }
      sliding_ = true;
    }
    armed_ = armed_ ? distance_ > 52 : distance_ >= 72;
    return true;
  }

  bool Gliding(double delta) {
    const double speed = std::abs(delta);
    const double last_speed = std::abs(last_delta_);
    if (last_delta_ * delta < 0) {
      decay_count_ = 0;
      last_delta_ = delta;
      return false;
    }
    last_delta_ = delta;
    if (last_speed == 0 || speed < 0.5) {
      decay_count_ = 0;
      return false;
    }
    const double ratio = speed / last_speed;
    if (ratio > 1.12 && speed > 1.5) {
      decay_count_ = 0;
      return false;
    }
    if (ratio <= 0.72 || ratio >= 0.995) {
      decay_count_ = 0;
      return false;
    }
    decay_.at(decay_count_++) = {.ratio = ratio, .distance = distance_, .armed = armed_};
    if (decay_count_ >= 7) {
      double sum = 0;
      for (const Decay& sample : std::span(decay_).first(decay_count_)) {
        sum += sample.ratio;
      }
      const double average = sum / static_cast<double>(decay_count_);
      bool consistent = true;
      for (const Decay& sample : std::span(decay_).first(decay_count_)) {
        consistent = consistent && std::abs(sample.ratio - average) < 0.07;
      }
      if (consistent) {
        return true;
      }
    }
    if (decay_count_ == decay_.size()) {
      std::ranges::rotate(decay_, std::next(decay_.begin()));
      --decay_count_;
    }
    return false;
  }

  [[nodiscard]] bool Elsewhere(Point point, double time) const {
    const auto detached = [point](Point cursor) {
      return std::hypot(point.x - cursor.x, point.y - cursor.y) > 4;
    };
    if (count_ > 0 && !detached(history_[(next_ + history_.size() - 1) % history_.size()].point)) {
      return false;
    }
    for (std::size_t i = 0; i < count_; ++i) {
      const Cursor& cursor = history_.at((next_ + history_.size() - 1 - i) % history_.size());
      if (time - cursor.time > 0.008) {
        return detached(cursor.point);
      }
    }
    if (count_ == 0 && monitor_cursor_) {
      NSView* const view = window_.contentView;
      NSPoint cursor = [view convertPoint:window_.mouseLocationOutsideOfEventStream fromView:nil];
      if (!view.isFlipped) cursor.y = NSHeight(view.bounds) - cursor.y;
      return detached({static_cast<float>(cursor.x), static_cast<float>(cursor.y)});
    }
    return false;
  }

  void Finish() {
    if (sliding_ && armed_) {
      completed_ = FullscreenSlideCompletion{.origin = origin_, .fullscreen = fullscreen_};
    }
    tracking_ = false;
    sliding_ = false;
    armed_ = false;
    horizontal_ = 0;
    distance_ = 0;
  }

  void ExpireContact(double time) {
    if (tracking_ && time >= last_time_ + 0.420) {
      Finish();
    }
  }

  void UpdateMotion(double time) {
    if (motion_time_ == 0) {
      motion_time_ = time;
    }
    const double elapsed = std::clamp(time - motion_time_, 0.001, 0.034);
    motion_time_ = time;
    if (!motion_enabled_) {
      offset_ = 0;
      velocity_ = 0;
      magnet_ = 0;
      return;
    }
    if (sliding_) {
      const NSView* const view = window_.contentView;
      const double height = view == nil ? 0 : static_cast<double>(NSHeight(view.bounds));
      const double resistance = std::clamp(height * 0.22, 60.0, 150.0);
      const double distance = std::max(0.0, distance_ - 14.0);
      const double magnet_target = armed_ ? 1.0 : 0.0;
      magnet_ += (magnet_target - magnet_) * (1.0 - std::exp(-elapsed * 18.0));
      offset_ = (resistance * (1.0 - std::exp(-(distance * 0.55) / resistance))) + (14.0 * magnet_);
      velocity_ = 0;
      return;
    }
    constexpr double kSpringFrequency = 20.0;
    velocity_ +=
        (-kSpringFrequency * kSpringFrequency * offset_ - 2.0 * kSpringFrequency * velocity_) *
        elapsed;
    offset_ += velocity_ * elapsed;
    magnet_ = 0;
    if (offset_ < 0.3) {
      offset_ = 0;
      velocity_ = 0;
    }
  }

  [[nodiscard]] bool PictureMoving() const { return sliding_ || offset_ > 0; }

  void UpdateChrome(double time) {
    if (motion_enabled_) {
      chrome_opacity_ = chrome_fade_.Advance(!PictureMoving(), std::llround(time * 1'000'000),
                                             kChromeFadeUs, kChromeFadeEase);
    }
  }

  __weak NSWindow* window_ = nil;
  id __strong monitor_ = nil;
  Eligible eligible_;
  HandleWheel handle_wheel_;
  HandleButton handle_button_;
  bool monitor_cursor_;
  bool touch_pressed_ = false;
  std::array<Cursor, 12> history_{};
  std::array<Decay, 13> decay_{};
  std::size_t next_ = 0;
  std::size_t count_ = 0;
  std::size_t decay_count_ = 0;
  Point origin_;
  double last_time_ = 0;
  double horizontal_ = 0;
  double distance_ = 0;
  double last_delta_ = 0;
  double motion_time_ = 0;
  double offset_ = 0;
  double velocity_ = 0;
  double magnet_ = 0;
  ChromeFade chrome_fade_;
  float chrome_opacity_ = 1;
  bool fullscreen_ = false;
  bool tracking_ = false;
  bool rejected_ = false;
  bool draining_ = false;
  bool unmarked_glide_ = false;
  bool sliding_ = false;
  bool armed_ = false;
  bool motion_enabled_ = false;
  std::optional<FullscreenSlideCompletion> completed_;
};

}

std::unique_ptr<FullscreenSlideMac> CreateFullscreenSlideMac(
    SDL_Window* window, FullscreenSlideMac::Eligible eligible,
    FullscreenSlideMac::HandleWheel handle_wheel, FullscreenSlideMac::HandleButton handle_button) {
  if (window == nullptr) {
    return nullptr;
  }
  auto* const native = (__bridge NSWindow*)SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
  if (native == nil) {
    return nullptr;
  }
  return std::make_unique<Slide>(native, std::move(eligible), std::move(handle_wheel),
                                 std::move(handle_button), true);
}

std::unique_ptr<FullscreenSlideMac> CreateFullscreenSlideMacForTesting(
    NSWindow* window, FullscreenSlideMac::Eligible eligible,
    FullscreenSlideMac::HandleWheel handle_wheel, FullscreenSlideMac::HandleButton handle_button) {
  return std::make_unique<Slide>(window, std::move(eligible), std::move(handle_wheel),
                                 std::move(handle_button), false);
}

bool HandleFullscreenSlideMacForTesting(FullscreenSlideMac& slide, NSEvent* event) {
  return dynamic_cast<Slide&>(slide).Handle(event);
}

void TickFullscreenSlideMacForTesting(FullscreenSlideMac& slide, double time) {
  dynamic_cast<Slide&>(slide).TickAt(time);
}

}
