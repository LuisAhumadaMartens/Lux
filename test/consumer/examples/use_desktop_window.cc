#include "lux/desktop_ui/desktop_window.h"
#include "lux/desktop_ui/video_effect.h"

int main() {
  lux::desktop_ui::DesktopWindowOptions options;
  lux::desktop_ui::VideoEffect effect;
  effect.name = "com.example.effect.ripple";
  effect.passes.push_back({.spirv = {0x03, 0x02, 0x23, 0x07}, .msl = {}});
  effect.parameters.push_back({.name = "strength", .default_value = 0.5F});
  const bool usable = lux::desktop_ui::CheckVideoEffect(effect) ==
                      lux::desktop_ui::VideoEffectCheck::kUsable;
  options.video_effects.push_back(effect);
  return usable && options.width > 0 && options.height > 0 ? 0 : 1;
}
