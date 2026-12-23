#import <AppKit/AppKit.h>

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include "lux/desktop_ui/window_sizing.h"

namespace lux::desktop_ui {

void ForgetNativeAspectRatio(SDL_Window* window) {
  NSWindow* const native = (__bridge NSWindow*)SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
  native.resizeIncrements = NSMakeSize(1, 1);
}

}
