#ifndef TEST_PENUMBRA_DESKTOP_OVERLAY_QUADS_H_
#define TEST_PENUMBRA_DESKTOP_OVERLAY_QUADS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"

namespace penumbra::desktop::testing {

class OverlayQuads final : public OverlaySource {
 public:
  static constexpr uint8_t kPartialCoverage = 128;

  explicit OverlayQuads(float alpha = 1.0F, bool glyph = false,
                        const std::array<double, 3>& first = {1.0, 1.0, 1.0}) {
    AddQuad(0.0F, first, alpha, false);
    AddQuad(64.0F, {0.5, 0.5, 0.5}, alpha, glyph);
    batches_.push_back(OverlayBatch{
        .scissor = PixelRect{.x = 0, .y = 0, .width = 128, .height = 32},
        .first_vertex = 0,
        .vertex_count = static_cast<uint32_t>(vertices_.size()),
        .image = kNoOverlayImage});
    coverage_.assign(static_cast<size_t>(kAtlasSide) * kAtlasSide,
                     kPartialCoverage);
    for (const OverlayAtlas atlas :
         {OverlayAtlas::kGlyphs, OverlayAtlas::kIcons}) {
      updates_.push_back(OverlayAtlasUpdate{
          .atlas = atlas,
          .atlas_size = PixelSize{.width = kAtlasSide, .height = kAtlasSide},
          .region =
              PixelRect{
                  .x = 0, .y = 0, .width = kAtlasSide, .height = kAtlasSide},
          .coverage = coverage_});
    }
  }

  OverlayTargetInfo last_target;

  absl::StatusOr<OverlayFrame> BuildOverlay(
      const OverlayTargetInfo& target) override {
    last_target = target;
    return OverlayFrame{.vertices = vertices_,
                        .batches = batches_,
                        .atlas_updates = updates_,
                        .image_updates = {},
                        .released_images = {},
                        .glass = {}};
  }

 private:
  static constexpr int32_t kAtlasSide = 4;
  static constexpr float kBoxWidth = 64.0F;
  static constexpr float kBoxHeight = 32.0F;

  void AddQuad(float left, const std::array<double, 3>& colour, float alpha,
               bool glyph) {
    const std::array<std::array<float, 2>, 6> corners = {{{0.0F, 0.0F},
                                                          {1.0F, 0.0F},
                                                          {0.0F, 1.0F},
                                                          {1.0F, 0.0F},
                                                          {1.0F, 1.0F},
                                                          {0.0F, 1.0F}}};
    for (const std::array<float, 2>& corner : corners) {
      OverlayVertex vertex;
      vertex.x = left + (corner.at(0) * kBoxWidth);
      vertex.y = corner.at(1) * kBoxHeight;
      vertex.red = static_cast<float>(colour.at(0));
      vertex.green = static_cast<float>(colour.at(1));
      vertex.blue = static_cast<float>(colour.at(2));
      vertex.alpha = alpha;
      vertex.kind = glyph ? 1.0F : 0.0F;
      vertex.half_width = kBoxWidth / 2.0F;
      vertex.half_height = kBoxHeight / 2.0F;
      vertex.local_x = (corner.at(0) - 0.5F) * kBoxWidth;
      vertex.local_y = (corner.at(1) - 0.5F) * kBoxHeight;
      vertices_.push_back(vertex);
    }
  }

  std::vector<OverlayVertex> vertices_;
  std::vector<OverlayBatch> batches_;
  std::vector<uint8_t> coverage_;
  std::vector<OverlayAtlasUpdate> updates_;
};

}

#endif
