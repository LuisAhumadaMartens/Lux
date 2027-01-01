#ifndef LUX_DESKTOP_UI_CURSOR_VISIBILITY_H_
#define LUX_DESKTOP_UI_CURSOR_VISIBILITY_H_

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>

namespace lux::desktop_ui {

class CursorVisibility {
 public:
  using SetVisible = bool (*)(void*, bool) noexcept;
  explicit CursorVisibility(SetVisible set_visible, void* context = nullptr)
      : set_visible_(set_visible), context_(context) {}

  ~CursorVisibility() { Show(); }
  CursorVisibility(const CursorVisibility&) = delete;
  CursorVisibility& operator=(const CursorVisibility&) = delete;

  void HandleEvent(const SDL_Event& event, bool pointer_inside = false) {
    switch (event.type) {
      case SDL_EVENT_WINDOW_MOUSE_ENTER:
        inside_ = true;
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (event.motion.which != SDL_TOUCH_MOUSEID) {
          inside_ = inside_ || pointer_inside;
          Activity();
        }
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.which != SDL_TOUCH_MOUSEID) {
          inside_ = inside_ || pointer_inside;
          Activity();
        }
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.which != SDL_TOUCH_MOUSEID) {
          Activity();
        }
        break;
      case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        inside_ = false;
        Show();
        break;
      case SDL_EVENT_WINDOW_FOCUS_LOST:
      case SDL_EVENT_WINDOW_HIDDEN:
      case SDL_EVENT_WINDOW_MINIMIZED:
        focused_ = false;
        Show();
        break;
      case SDL_EVENT_WINDOW_FOCUS_GAINED:
        focused_ = true;
        break;
      default:
        break;
    }
  }

  void Frame(bool chrome_visible, bool message_open) {
    chrome_visible_ = chrome_visible;
    if (message_open) {
      Show();
      can_hide_ = false;
    } else if (chrome_visible) {
      can_hide_ = true;
    } else if (inside_ && focused_ && can_hide_ && !hidden_) {
      hidden_ = set_visible_(context_, false);
      can_hide_ = hidden_;
    }
  }

 private:
  void Activity() {
    Show();
    if (!chrome_visible_) {
      can_hide_ = false;
    }
  }

  void Show() {
    if (hidden_ && set_visible_(context_, true)) {
      hidden_ = false;
    }
  }

  SetVisible set_visible_;
  void* context_;
  bool inside_ = false;
  bool focused_ = true;
  bool chrome_visible_ = true;
  bool can_hide_ = true;
  bool hidden_ = false;
};

}

#endif
