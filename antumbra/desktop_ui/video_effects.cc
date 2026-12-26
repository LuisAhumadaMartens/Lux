#include "lux/desktop_ui/video_effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>

#include "lux/desktop_ui/desktop_window.h"
#include "penumbra/desktop/video/ambient_filter.h"
#include "penumbra/interface/port_types.h"

namespace lux::desktop_ui {
namespace {

constexpr std::size_t kMinNameLabels = 3;
constexpr std::size_t kMaxNameLabels = 8;

bool IsLower(char letter) { return letter >= 'a' && letter <= 'z'; }

bool IsDigit(char letter) { return letter >= '0' && letter <= '9'; }

bool IsLabel(std::string_view label, bool underscores) {
  if (label.empty() || !IsLower(label.front())) {
    return false;
  }
  return std::ranges::all_of(label, [underscores](char letter) {
    return IsLower(letter) || IsDigit(letter) || (underscores && letter == '_');
  });
}

bool IsEffectName(std::string_view name) {
  if (name.size() > kMaxVideoEffectNameLength) {
    return false;
  }
  std::size_t labels = 0;
  while (true) {
    const std::size_t dot = name.find('.');
    if (!IsLabel(name.substr(0, dot), labels > 0)) {
      return false;
    }
    ++labels;
    if (dot == std::string_view::npos) {
      break;
    }
    name.remove_prefix(dot + 1);
  }
  return labels >= kMinNameLabels && labels <= kMaxNameLabels;
}

bool HasValidParameters(const VideoEffect& effect) {
  if (effect.parameters.size() > penumbra::kMaxVideoFilterEffectParameters) {
    return false;
  }
  for (auto parameter = effect.parameters.begin();
       parameter != effect.parameters.end(); ++parameter) {
    if (parameter->name.size() > kMaxVideoEffectParameterNameLength ||
        !IsLabel(parameter->name, true) || !std::isfinite(parameter->value) ||
        std::ranges::find(effect.parameters.begin(), parameter, parameter->name,
                          &VideoEffectParameter::name) != parameter) {
      return false;
    }
  }
  return true;
}

}

VideoEffectStatus CheckVideoEffect(const VideoEffect& effect) {
  if (!IsEffectName(effect.name)) {
    return VideoEffectStatus::kInvalidName;
  }
  if (!HasValidParameters(effect)) {
    return VideoEffectStatus::kInvalidParameters;
  }
  if (effect.passes != kVideoEffectPasses) {
    return VideoEffectStatus::kUnsupportedPasses;
  }
  if (effect.spirv.empty() && effect.msl.empty()) {
    return VideoEffectStatus::kMissingShader;
  }
  return VideoEffectStatus::kRegistered;
}

VideoEffectStatus VideoEffectRegistry::Register(const VideoEffect& effect) {
  const VideoEffectStatus status = CheckVideoEffect(effect);
  if (status != VideoEffectStatus::kRegistered) {
    return status;
  }
  auto stored = std::make_shared<penumbra::desktop::AmbientEffect>();
  stored->name = effect.name;
  stored->blur = effect.blur;
  stored->spirv.assign(effect.spirv.begin(), effect.spirv.end());
  stored->msl.assign(effect.msl.begin(), effect.msl.end());
  for (const VideoEffectParameter& parameter : effect.parameters) {
    stored->parameters.push_back(
        {.name = parameter.name, .value = parameter.value});
  }
  std::erase_if(effects_, [&effect](const auto& registered) {
    return registered->name == effect.name;
  });
  effects_.push_back(std::move(stored));
  return status;
}

}
