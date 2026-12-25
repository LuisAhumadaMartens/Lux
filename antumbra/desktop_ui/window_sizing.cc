#include "lux/desktop_ui/window_sizing.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cmath>
#include <optional>

#include "umbra/observability/log.h"
#include "umbra/ui/sizing.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

double ShrinkFactor(double length, int maximum) {
  return maximum > 0 && length > maximum ? maximum / length : 1.0;
}

double GrowFactor(double length, int minimum) {
  return length < minimum ? minimum / length : 1.0;
}

int Bounded(double length, int minimum, int maximum) {
  if (maximum > 0) {
    length = std::min(length, static_cast<double>(maximum));
  }
  length = std::max(length, static_cast<double>(std::max(minimum, 1)));
  return static_cast<int>(std::lround(length));
}

WindowExtent Limited(double width, double height,
                     const WindowExtentLimits& limits) {
  const double shrink = std::min(ShrinkFactor(width, limits.maximum.width),
                                 ShrinkFactor(height, limits.maximum.height));
  width *= shrink;
  height *= shrink;
  const double grow = std::max(GrowFactor(width, limits.minimum.width),
                               GrowFactor(height, limits.minimum.height));
  width *= grow;
  height *= grow;
  return {
      .width = Bounded(width, limits.minimum.width, limits.maximum.width),
      .height = Bounded(height, limits.minimum.height, limits.maximum.height)};
}

bool Usable(const WindowExtent& extent, double ratio) {
  return extent.width > 0 && extent.height > 0 && std::isfinite(ratio) &&
         ratio > 0;
}

WindowExtentLimits LimitsOf(SDL_Window* window, const WindowExtent& current) {
  WindowExtentLimits limits;
  if (!SDL_GetWindowMinimumSize(window, &limits.minimum.width,
                                &limits.minimum.height)) {
    limits.minimum = {};
  }
  SDL_Rect screen{};
  const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  if (display == 0 || !SDL_GetDisplayUsableBounds(display, &screen)) {
    return limits;
  }
  int top = 0;
  int left = 0;
  int bottom = 0;
  int right = 0;
  if (!SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right)) {
    top = left = bottom = right = 0;
  }
  int x = screen.x + left;
  int y = screen.y + top;
  if (!SDL_GetWindowPosition(window, &x, &y)) {
    x = screen.x + left;
    y = screen.y + top;
  }
  limits.maximum = {
      .width =
          std::min(ExtentOnScreen(screen.x + screen.w, x, right, current.width),
                   screen.w - left - right),
      .height = std::min(
          ExtentOnScreen(screen.y + screen.h, y, bottom, current.height),
          screen.h - top - bottom)};
  return limits;
}

}

WindowExtent ExtentWithin(const WindowExtent& box, double ratio,
                          const WindowExtentLimits& limits) {
  if (!Usable(box, ratio)) {
    return box;
  }
  const double width = std::min<double>(box.width, box.height * ratio);
  return Limited(width, width / ratio, limits);
}

WindowExtent ExtentKeepingArea(const WindowExtent& current, double ratio,
                               const WindowExtentLimits& limits) {
  if (!Usable(current, ratio)) {
    return current;
  }
  const double area = static_cast<double>(current.width) * current.height;
  const double width = std::sqrt(area * ratio);
  return Limited(width, width / ratio, limits);
}

int ExtentOnScreen(int screen_end, int content_start, int trailing_border,
                   int current) {
  return std::max(screen_end - trailing_border - content_start, current);
}

void WindowAspectKeeper::Keep(const WindowSizePreference& preference) {
  constexpr SDL_WindowFlags kOwnBox =
      SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN;
  if ((SDL_GetWindowFlags(window_) & kOwnBox) != 0) {
    return;
  }
  const bool placeholder =
      preference.mode == umbra::ui::SizeMode::kDynamic && !preference.latched;
  const umbra::ui::AspectRatio wanted =
      placeholder && applied_ ? *applied_ : preference.ratio;
  if (wanted.width <= 0 || wanted.height <= 0) {
    return;
  }
  const double ratio = umbra::ui::RatioValue(wanted);
  if (applied_ != wanted) {
    Release();
    Resize(ratio);
    applied_ = wanted;
  }
  if (!locked_) {
    const auto aspect = static_cast<float>(ratio);
    if (!SDL_SetWindowAspectRatio(window_, aspect, aspect)) {
      LUX_LOG(kRender, kWarning)
          << "Cannot keep the window aspect ratio: " << SDL_GetError();
    }
    locked_ = true;
  }
}

void WindowAspectKeeper::Release() {
  if (locked_) {
    static_cast<void>(SDL_SetWindowAspectRatio(window_, 0.0F, 0.0F));
#ifdef __APPLE__
    ForgetNativeAspectRatio(window_);
#endif
    locked_ = false;
  }
}

void WindowAspectKeeper::Resize(double ratio) {
  WindowExtent current;
  if (!SDL_GetWindowSize(window_, &current.width, &current.height)) {
    return;
  }
  const WindowExtentLimits limits = LimitsOf(window_, current);
  const WindowExtent next = applied_ ? ExtentKeepingArea(current, ratio, limits)
                                     : ExtentWithin(current, ratio, limits);
  if (next != current && !SDL_SetWindowSize(window_, next.width, next.height)) {
    LUX_LOG(kRender, kWarning)
        << "Cannot resize the window: " << SDL_GetError();
  }
}

}
