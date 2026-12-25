#include "lux/desktop_ui/video_effect.h"

#include <memory>
#include <span>

#include "lux/desktop_ui/video_effect_registry.h"
#include "penumbra/desktop/video/video_effect.h"
#include "penumbra/interface/port_types.h"
#include "umbra/observability/log.h"

namespace lux::desktop_ui {
namespace {

static_assert(kMaxVideoEffectParameters == penumbra::kMaxVideoEffectParameters);
static_assert(kMaxVideoEffectBlurPercent ==
              penumbra::desktop::kMaxVideoEffectBlurPercent);
static_assert(kVideoEffectPassBudget ==
              penumbra::desktop::kVideoEffectPassBudget);

penumbra::desktop::VideoEffectDescription Describe(const VideoEffect& effect) {
  penumbra::desktop::VideoEffectDescription description;
  description.name = effect.name;
  description.blur_percent = effect.blur_percent;
  for (const VideoEffectPass& pass : effect.passes) {
    description.passes.push_back({.spirv = pass.spirv, .msl = pass.msl});
  }
  for (const VideoEffectParameter& parameter : effect.parameters) {
    description.parameters.push_back(
        {.name = parameter.name, .default_value = parameter.default_value});
  }
  return description;
}

VideoEffectCheck Public(penumbra::desktop::VideoEffectCheck check) {
  switch (check) {
    case penumbra::desktop::VideoEffectCheck::kUsable:
      return VideoEffectCheck::kUsable;
    case penumbra::desktop::VideoEffectCheck::kName:
    case penumbra::desktop::VideoEffectCheck::kDuplicate:
      return VideoEffectCheck::kName;
    case penumbra::desktop::VideoEffectCheck::kParameters:
      return VideoEffectCheck::kParameters;
    case penumbra::desktop::VideoEffectCheck::kBlur:
      return VideoEffectCheck::kBlur;
    case penumbra::desktop::VideoEffectCheck::kPasses:
      return VideoEffectCheck::kPasses;
  }
  return VideoEffectCheck::kName;
}

}

VideoEffectCheck CheckVideoEffect(const VideoEffect& effect) {
  return Public(penumbra::desktop::CheckVideoEffect(Describe(effect)));
}

namespace internal {

std::shared_ptr<const penumbra::desktop::VideoEffectRegistry>
RegisterVideoEffects(std::span<const VideoEffect> effects) {
  if (effects.empty()) {
    return nullptr;
  }
  auto registry = std::make_shared<penumbra::desktop::VideoEffectRegistry>();
  for (const VideoEffect& effect : effects) {
    const penumbra::desktop::VideoEffectCheck check =
        registry->Register(Describe(effect));
    if (check != penumbra::desktop::VideoEffectCheck::kUsable) {
      LUX_LOG(kRender, kWarning)
          << "Desktop window ignores a video effect that failed check "
          << static_cast<int>(check);
    }
  }
  return registry;
}

}
}
