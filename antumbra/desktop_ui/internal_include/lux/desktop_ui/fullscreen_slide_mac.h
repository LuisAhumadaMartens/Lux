#ifndef LUX_DESKTOP_UI_FULLSCREEN_SLIDE_MAC_H_
#define LUX_DESKTOP_UI_FULLSCREEN_SLIDE_MAC_H_

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

struct TouchWheel;

enum class TouchButton : std::uint8_t { kDown, kUp, kContextMenu };

struct FullscreenSlideCompletion {
  Point origin;
  bool fullscreen = false;
};

class FullscreenSlideMac {
 public:
  using Eligible = std::function<bool(Point, bool)>;
  using HandleWheel = std::function<bool(const TouchWheel&)>;
  using HandleButton = std::function<void(Point, Uint64, TouchButton)>;
  virtual ~FullscreenSlideMac() = default;
  virtual void Cancel() = 0;
  virtual void SetMotionEnabled(bool enabled) = 0;
  [[nodiscard]] virtual float PictureOffset() const = 0;
  [[nodiscard]] virtual float ChromeOpacity() const = 0;
  [[nodiscard]] virtual bool IsAnimating() const = 0;
  [[nodiscard]] virtual bool IsTracking() const = 0;
  virtual std::optional<FullscreenSlideCompletion> TakeCompletion() = 0;
  virtual void Tick() = 0;
};

[[nodiscard]] std::unique_ptr<FullscreenSlideMac> CreateFullscreenSlideMac(
    SDL_Window* window, FullscreenSlideMac::Eligible eligible,
    FullscreenSlideMac::HandleWheel handle_wheel, FullscreenSlideMac::HandleButton handle_button);

}

#ifdef __OBJC__
@class NSWindow;
@class NSEvent;
namespace lux::desktop_ui {
[[nodiscard]] std::unique_ptr<FullscreenSlideMac> CreateFullscreenSlideMacForTesting(
    NSWindow* window, FullscreenSlideMac::Eligible eligible,
    FullscreenSlideMac::HandleWheel handle_wheel = {},
    FullscreenSlideMac::HandleButton handle_button = {});
[[nodiscard]] bool HandleFullscreenSlideMacForTesting(FullscreenSlideMac& slide, NSEvent* event);
void TickFullscreenSlideMacForTesting(FullscreenSlideMac& slide, double time);
}
#endif

#endif
