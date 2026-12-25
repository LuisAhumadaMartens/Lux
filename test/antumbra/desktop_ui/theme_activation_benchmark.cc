#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "benchmark/benchmark.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/style.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"

namespace lux::desktop_ui {
namespace {

constexpr float kDisplayDensity = 2.0F;

bool Activate(const std::string& id, int pixels_per_unit) {
  absl::StatusOr<DesktopTheme> opened =
      OpenDesktopTheme(ThemeRequest{.id = id, .options = {}, .layout = {}});
  if (!opened.ok() || opened->id != id || !opened->problems.empty() ||
      opened->layout == nullptr) {
    return false;
  }
  std::vector<umbra::theme::Diagnostic> diagnostics;
  if (!opened->feed->Select(umbra::theme::Palette::kSrgb, {}, diagnostics)) {
    return false;
  }
  const umbra::theme::SectionBodies& bodies = opened->feed->Bodies();
  const absl::StatusOr<std::string> theme_id =
      umbra::theme::DecodeThemeId(bodies.at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kPalette)));
  absl::StatusOr<Style> style = StyleOf(*opened->feed);
  const absl::StatusOr<umbra::theme::IconMap> icons =
      umbra::theme::DecodeIconsSection(bodies.at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kIcons)));
  if (!theme_id.ok() || !style.ok() || !icons.ok()) {
    return false;
  }
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(*icons, pixels_per_unit);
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
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, classic, "cat.lux.theme.classic")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, inline, "cat.lux.theme.inline")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ActivateEmbeddedTheme, edge, "cat.lux.theme.edge")
    ->Unit(benchmark::kMicrosecond);

}
}
