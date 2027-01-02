#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "benchmark/benchmark.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"

namespace lux::desktop_ui {
namespace {

constexpr float kDisplayDensity = 2.0F;

const std::string& BodyOf(const umbra::theme::ThemeFeed& feed,
                          umbra::theme::ThemeSection section) {
  return feed.Bodies().at(static_cast<std::size_t>(section));
}

bool Activate(const std::string& id, int pixels_per_unit) {
  ThemeRequest request;
  request.id = id;
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(request);
  if (!opened.ok() || opened->id != id || opened->layout == nullptr) {
    return false;
  }
  umbra::theme::ThemeFeed& feed = *opened->feed;
  const umbra::theme::Contexts contexts;
  umbra::theme::Contexts reduced = contexts;
  reduced.reduced_motion = true;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  if (!feed.Select(umbra::theme::Palette::kSrgb, reduced, diagnostics)) {
    return false;
  }
  absl::StatusOr<umbra::theme::AnimationMap> reduced_animations =
      umbra::theme::DecodeAnimationsSection(
          BodyOf(feed, umbra::theme::ThemeSection::kAnimations));
  if (!feed.Select(umbra::theme::Palette::kSrgb, contexts, diagnostics)) {
    return false;
  }
  const absl::StatusOr<std::string> theme_id = umbra::theme::DecodeThemeId(
      BodyOf(feed, umbra::theme::ThemeSection::kPalette));
  absl::StatusOr<Style> style = StyleOf(feed);
  absl::StatusOr<umbra::theme::AnimationMap> animations =
      umbra::theme::DecodeAnimationsSection(
          BodyOf(feed, umbra::theme::ThemeSection::kAnimations));
  const std::string& icons_body =
      BodyOf(feed, umbra::theme::ThemeSection::kIcons);
  if (!theme_id.ok() || !style.ok() || !animations.ok() ||
      !reduced_animations.ok()) {
    return false;
  }
  umbra::theme::IconMap icons;
  if (!animations->empty() || !reduced_animations->empty()) {
    auto drawings = umbra::theme::DecodeDrawingsSection(icons_body);
    if (!drawings.ok()) {
      return false;
    }
    benchmark::DoNotOptimize(drawings->decorations);
    icons = std::move(drawings->icons);
  } else {
    auto drawings = umbra::theme::DecodeIconsSection(icons_body);
    if (!drawings.ok()) {
      return false;
    }
    icons = *std::move(drawings);
  }
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(icons, pixels_per_unit, kAnimationCells);
  if (!atlas.ok()) {
    return false;
  }
  const std::uint8_t* pixels = atlas->Pixels().data();
  benchmark::DoNotOptimize(style);
  benchmark::DoNotOptimize(pixels);
  return true;
}

void ActivateEmbeddedTheme(benchmark::State& state, const char* id) {
  const int pixels_per_unit = IconPixelsPerUnit(kDisplayDensity);
  const std::string theme(id);
  while (state.KeepRunning()) {
    if (!Activate(theme, pixels_per_unit)) {
      state.SkipWithError("the embedded theme cannot be activated");
      return;
    }
  }
}
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, daylight, "cat.lux.theme.daylight")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, comet, "cat.lux.theme.comet")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, laser, "cat.lux.theme.laser")
    ->Unit(benchmark::kMicrosecond);

}
}
