#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/status/statusor.h"
#include "benchmark/benchmark.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/theme_animator.h"
#include "lux/desktop_ui/vector_pose.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr int kIcons = 12;
constexpr int kRetinaPixelsPerUnit = 4;
constexpr std::int64_t kFrameMicros = 8'333;

struct Scene {
  ThemeAnimator animator;
  std::optional<IconCoverageAtlas> atlas;
  std::int64_t duration_us = 0;
};

std::unique_ptr<Scene> EdgeScene(umbra::ui::AnimationSlot slot) {
  const absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.edge", .options = {}, .layout = {}});
  if (!theme.ok()) {
    return nullptr;
  }
  const umbra::theme::SectionBodies& bodies = theme->feed->Bodies();
  const std::string& icons =
      bodies.at(static_cast<std::size_t>(umbra::theme::ThemeSection::kIcons));
  const auto drawings = umbra::theme::DecodeIconsSection(icons);
  const auto decorations = umbra::theme::DecodeDecorationsSection(icons);
  const auto animations = umbra::theme::DecodeAnimationsSection(bodies.at(
      static_cast<std::size_t>(umbra::theme::ThemeSection::kAnimations)));
  if (!drawings.ok() || !decorations.ok() || !animations.ok()) {
    return nullptr;
  }
  auto sources = std::make_shared<ThemeSources>();
  sources->icons = *drawings;
  sources->decorations = *decorations;
  sources->animations = *animations;
  const std::string name(umbra::ui::AnimationSlotName(slot));
  const auto animation = sources->animations.find(name);
  if (animation == sources->animations.end()) {
    return nullptr;
  }
  sources->slots.insert(name);
  auto scene = std::make_unique<Scene>();
  scene->duration_us = animation->second.duration_ms * 1000;
  absl::StatusOr<IconCoverageAtlas> atlas = IconCoverageAtlas::Create(
      *drawings, kRetinaPixelsPerUnit, kAnimationCells);
  if (!atlas.ok()) {
    return nullptr;
  }
  scene->atlas.emplace(*std::move(atlas));
  scene->animator.SetTheme(sources);
  umbra::ui::ViewModel view_model;
  umbra::ui::AnimationStart start;
  start.sequence = 1;
  start.slot = slot;
  view_model.animations.starts.push_back(start);
  scene->animator.Update(view_model, 0);
  return scene;
}

void Frames(benchmark::State& state, umbra::ui::AnimationSlot slot,
            umbra::ui::ControlId control, IconId icon) {
  const std::unique_ptr<Scene> scene = EdgeScene(slot);
  if (scene == nullptr) {
    state.SkipWithError("the edge theme cannot be animated");
    return;
  }
  const Rect box{0, 0, 44, 44};
  std::int64_t now_us = 0;
  while (state.KeepRunning()) {
    now_us = (now_us + kFrameMicros) % scene->duration_us;
    std::size_t spare = 0;
    for (int i = 0; i < kIcons; ++i) {
      const std::optional<IconMotion> motion =
          scene->animator.Control(control, icon, now_us);
      if (!motion.has_value()) {
        state.SkipWithError("nothing is animating");
        return;
      }
      Affine transform = motion->pose.Over(box);
      benchmark::DoNotOptimize(transform);
      for (const IconLayer& layer : motion->layers) {
        if (!scene->atlas->RedrawSpare(spare++, *layer.shape).ok()) {
          state.SkipWithError("the icon cannot be redrawn");
          return;
        }
      }
    }
    benchmark::DoNotOptimize(scene->atlas->Pixels().data());
  }
}

void MoveTwelveIcons(benchmark::State& state) {
  Frames(state, umbra::ui::AnimationSlot::kVolume, umbra::ui::ControlId::kMute,
         IconId::kVolumeOn);
}
BENCHMARK(MoveTwelveIcons)->Unit(benchmark::kMicrosecond);

void MorphTwelveIcons(benchmark::State& state) {
  Frames(state, umbra::ui::AnimationSlot::kFullscreenToggle,
         umbra::ui::ControlId::kFullscreen, IconId::kFullscreenExit);
}
BENCHMARK(MorphTwelveIcons)->Unit(benchmark::kMicrosecond);

}
}
