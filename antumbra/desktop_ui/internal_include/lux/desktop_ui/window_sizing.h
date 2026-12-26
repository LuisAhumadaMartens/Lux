#ifndef LUX_DESKTOP_UI_WINDOW_SIZING_H_
#define LUX_DESKTOP_UI_WINDOW_SIZING_H_

#include <SDL3/SDL_video.h>

#include <optional>

#include "umbra/ui/types.h"

namespace lux::desktop_ui {

struct WindowExtent {
  int width = 0;
  int height = 0;
  friend bool operator==(const WindowExtent&, const WindowExtent&) = default;
};

struct WindowExtentLimits {
  WindowExtent minimum;
  WindowExtent maximum;
};

[[nodiscard]] WindowExtent ExtentWithin(const WindowExtent& box, double ratio,
                                        const WindowExtentLimits& limits);

[[nodiscard]] WindowExtent ExtentKeepingArea(const WindowExtent& current,
                                             double ratio,
                                             const WindowExtentLimits& limits);

[[nodiscard]] int ExtentOnScreen(int screen_end, int content_start,
                                 int trailing_border, int current);

void ForgetNativeAspectRatio(SDL_Window* window);

struct WindowSizePreference {
  umbra::ui::SizeMode mode = umbra::ui::SizeMode::kFixed;
  umbra::ui::AspectRatio ratio;
  bool latched = false;
};

class WindowAspectKeeper {
 public:
  explicit WindowAspectKeeper(SDL_Window* window) : window_(window) {}

  void Keep(const WindowSizePreference& preference);
  void Release();

 private:
  void Resize(double ratio);

  SDL_Window* window_;
  std::optional<umbra::ui::AspectRatio> applied_;
  bool locked_ = false;
};

}

#endif
