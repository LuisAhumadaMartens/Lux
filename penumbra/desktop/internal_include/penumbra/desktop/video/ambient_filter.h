#ifndef PENUMBRA_DESKTOP_VIDEO_AMBIENT_FILTER_H_
#define PENUMBRA_DESKTOP_VIDEO_AMBIENT_FILTER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::desktop {

inline constexpr float kAmbientMaxBlurSigma = 4.0F;
inline constexpr float kAmbientMinBlurSigma = 0.25F;
inline constexpr size_t kAmbientMaxFilterPasses = 16;

enum class AmbientFilterStage : uint8_t {
  kResample = 0,
  kBlur = 1,
  kColour = 2,
};

struct AmbientFilterUniforms {
  std::array<float, 4> stage_values = {};
  std::array<float, 4> extent = {};
  std::array<float, 4> backdrop = {};
  std::array<std::array<float, 4>, kMaxVideoFilterOperations> operations = {};
  std::array<std::array<float, 4>, kMaxVideoFilterOperations> tints = {};
};

struct AmbientFilterPass {
  PixelSize size;
  AmbientFilterUniforms uniforms;
};

[[nodiscard]] bool FiltersAmbient(const VideoFilterStack& stack);

[[nodiscard]] AmbientFilterPass AmbientColourPass(const VideoFilterStack& stack,
                                                  const VideoColour& backdrop,
                                                  PixelSize size);

[[nodiscard]] std::vector<AmbientFilterPass> PlanAmbientFilter(
    const VideoFilterStack& stack, const VideoColour& backdrop,
    PixelSize working, PixelSize box);

}

#endif
