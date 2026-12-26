#ifndef LUX_DESKTOP_UI_VIDEO_EFFECTS_H_
#define LUX_DESKTOP_UI_VIDEO_EFFECTS_H_

#include <cstddef>
#include <cstdint>

#include "lux/desktop_ui/desktop_window.h"
#include "penumbra/desktop/video/ambient_filter.h"

namespace lux::desktop_ui {

inline constexpr std::size_t kMaxVideoEffectNameLength = 128;
inline constexpr std::size_t kMaxVideoEffectParameterNameLength = 32;
inline constexpr std::uint32_t kVideoEffectPasses = 1;

[[nodiscard]] VideoEffectStatus CheckVideoEffect(const VideoEffect& effect);

class VideoEffectRegistry {
 public:
  [[nodiscard]] VideoEffectStatus Register(const VideoEffect& effect);

  [[nodiscard]] const penumbra::desktop::AmbientEffects& Effects() const {
    return effects_;
  }

 private:
  penumbra::desktop::AmbientEffects effects_;
};

}

#endif
