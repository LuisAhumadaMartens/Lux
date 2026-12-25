#include "penumbra/desktop/video/video_effect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "penumbra/interface/port_types.h"
#include "penumbra/interface/video_effect.h"

namespace penumbra::desktop {
namespace {

bool HasUsableParameters(const VideoEffectDescription& description) {
  const auto& parameters = description.parameters;
  if (parameters.size() > kMaxVideoEffectParameters) {
    return false;
  }
  for (size_t index = 0; index < parameters.size(); ++index) {
    const VideoEffectParameterDescription& parameter = parameters[index];
    if (!IsVideoEffectParameterName(parameter.name) ||
        !std::isfinite(parameter.default_value)) {
      return false;
    }
    const auto repeated = [&parameter](const auto& other) {
      return other.name == parameter.name;
    };
    if (std::any_of(parameters.begin(),
                    parameters.begin() + static_cast<std::ptrdiff_t>(index),
                    repeated)) {
      return false;
    }
  }
  return true;
}

std::optional<size_t> SlotOf(const VideoEffectDescription& description,
                             std::string_view name) {
  for (size_t index = 0; index < description.parameters.size(); ++index) {
    if (description.parameters[index].name == name) {
      return index;
    }
  }
  return std::nullopt;
}

}

VideoEffectCheck CheckVideoEffect(const VideoEffectDescription& description) {
  if (!IsVideoEffectName(description.name)) {
    return VideoEffectCheck::kName;
  }
  if (!HasUsableParameters(description)) {
    return VideoEffectCheck::kParameters;
  }
  const bool blur_in_range =
      description.blur_percent >= 0.0F &&
      description.blur_percent <= kMaxVideoEffectBlurPercent;
  if (!blur_in_range) {
    return VideoEffectCheck::kBlur;
  }
  if (description.passes.size() != kVideoEffectPassBudget) {
    return VideoEffectCheck::kPasses;
  }
  const VideoEffectPassDescription& pass = description.passes.front();
  if (pass.spirv.empty() && pass.msl.empty()) {
    return VideoEffectCheck::kPasses;
  }
  return VideoEffectCheck::kUsable;
}

VideoEffectCheck VideoEffectRegistry::Register(
    VideoEffectDescription description) {
  const VideoEffectCheck check = CheckVideoEffect(description);
  if (check != VideoEffectCheck::kUsable) {
    return check;
  }
  if (Find(description.name).has_value()) {
    return VideoEffectCheck::kDuplicate;
  }
  effects_.push_back(std::move(description));
  return VideoEffectCheck::kUsable;
}

std::optional<size_t> VideoEffectRegistry::Find(std::string_view name) const {
  for (size_t index = 0; index < effects_.size(); ++index) {
    if (effects_[index].name == name) {
      return index;
    }
  }
  return std::nullopt;
}

std::optional<VideoEffectSelection> VideoEffectRegistry::Select(
    const VideoEffect& requested) const {
  if (requested.name.empty()) {
    return std::nullopt;
  }
  const std::optional<size_t> index = Find(requested.name);
  if (!index.has_value()) {
    return std::nullopt;
  }
  const VideoEffectDescription& description = effects_[*index];
  VideoEffectSelection selection{
      .index = *index, .blur_percent = description.blur_percent, .values = {}};
  for (size_t slot = 0; slot < description.parameters.size(); ++slot) {
    selection.values.at(slot) = description.parameters[slot].default_value;
  }
  for (const VideoEffectParameter& parameter : requested.parameters) {
    const std::optional<size_t> slot = SlotOf(description, parameter.name);
    if (!slot.has_value() || !std::isfinite(parameter.value)) {
      return std::nullopt;
    }
    selection.values.at(*slot) = parameter.value;
  }
  return selection;
}

}
