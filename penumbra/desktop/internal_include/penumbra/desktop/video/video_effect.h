#ifndef PENUMBRA_DESKTOP_VIDEO_VIDEO_EFFECT_H_
#define PENUMBRA_DESKTOP_VIDEO_VIDEO_EFFECT_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/port_types.h"

namespace penumbra::desktop {

inline constexpr float kMaxVideoEffectBlurPercent = 25.0F;
inline constexpr size_t kVideoEffectPassBudget = 1;

struct VideoEffectParameterDescription {
  std::string name;
  float default_value = 0.0F;
};

struct VideoEffectPassDescription {
  std::vector<uint8_t> spirv;
  std::vector<uint8_t> msl;
};

struct VideoEffectDescription {
  std::string name;
  float blur_percent = 0.0F;
  std::vector<VideoEffectPassDescription> passes;
  std::vector<VideoEffectParameterDescription> parameters;
};

enum class VideoEffectCheck : uint8_t {
  kUsable,
  kName,
  kParameters,
  kBlur,
  kPasses,
  kDuplicate,
};

[[nodiscard]] VideoEffectCheck CheckVideoEffect(
    const VideoEffectDescription& description);

using VideoEffectValues = std::array<float, kMaxVideoEffectParameters>;

struct VideoEffectSelection {
  size_t index = 0;
  float blur_percent = 0.0F;
  VideoEffectValues values = {};
};

class VideoEffectRegistry {
 public:
  VideoEffectCheck Register(VideoEffectDescription description);

  [[nodiscard]] size_t size() const { return effects_.size(); }
  [[nodiscard]] const VideoEffectDescription& At(size_t index) const {
    return effects_.at(index);
  }
  [[nodiscard]] std::optional<size_t> Find(std::string_view name) const;
  [[nodiscard]] std::optional<VideoEffectSelection> Select(
      const VideoEffect& requested) const;

 private:
  std::vector<VideoEffectDescription> effects_;
};

}

#endif
