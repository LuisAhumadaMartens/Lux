#ifndef LUX_DESKTOP_UI_VIDEO_EFFECT_REGISTRY_H_
#define LUX_DESKTOP_UI_VIDEO_EFFECT_REGISTRY_H_

#include <memory>
#include <span>

#include "lux/desktop_ui/video_effect.h"
#include "penumbra/desktop/video/video_effect.h"

namespace lux::desktop_ui::internal {

[[nodiscard]] std::shared_ptr<const penumbra::desktop::VideoEffectRegistry>
RegisterVideoEffects(std::span<const VideoEffect> effects);

}

#endif
