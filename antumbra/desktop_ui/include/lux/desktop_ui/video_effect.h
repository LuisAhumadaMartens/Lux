#ifndef LUX_DESKTOP_UI_VIDEO_EFFECT_H_
#define LUX_DESKTOP_UI_VIDEO_EFFECT_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lux::desktop_ui {

inline constexpr std::size_t kMaxVideoEffectParameters = 16;
inline constexpr float kMaxVideoEffectBlurPercent = 25.0F;
inline constexpr std::size_t kVideoEffectPassBudget = 1;

struct VideoEffectParameter {
  std::string name;
  float default_value = 0.0F;
};

struct VideoEffectPass {
  std::vector<std::uint8_t> spirv;
  std::vector<std::uint8_t> msl;
};

struct VideoEffect {
  std::string name;
  float blur_percent = 0.0F;
  std::vector<VideoEffectPass> passes;
  std::vector<VideoEffectParameter> parameters;
};

enum class VideoEffectCheck : std::uint8_t {
  kUsable,
  kName,
  kParameters,
  kBlur,
  kPasses,
};

[[nodiscard]] VideoEffectCheck CheckVideoEffect(const VideoEffect& effect);

}

#endif
