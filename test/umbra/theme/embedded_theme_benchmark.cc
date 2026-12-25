#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "benchmark/benchmark.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/raster.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr int kIconPixels = 96;

bool Activate(const std::string& id) {
  ThemeLibrary library;
  std::vector<Diagnostic> diagnostics;
  if (!library.AddEmbedded(EmbeddedThemes(), diagnostics)) {
    return false;
  }
  const std::unique_ptr<ThemeFeed> feed =
      library.Open(id, {}, Palette::kSrgb, diagnostics);
  if (feed == nullptr ||
      feed->SelectLayout("desktop", {}, diagnostics) == nullptr) {
    return false;
  }
  const auto body = [&feed](ThemeSection section) -> const std::string& {
    return feed->Bodies().at(static_cast<std::size_t>(section));
  };
  Contexts reduced;
  reduced.reduced_motion = true;
  if (!feed->Select(Palette::kSrgb, reduced, diagnostics)) {
    return false;
  }
  absl::StatusOr<AnimationMap> reduced_animations =
      DecodeAnimationsSection(body(ThemeSection::kAnimations));
  if (!feed->Select(Palette::kSrgb, {}, diagnostics)) {
    return false;
  }
  absl::StatusOr<AnimationMap> animations =
      DecodeAnimationsSection(body(ThemeSection::kAnimations));
  if (!animations.ok() || !reduced_animations.ok()) {
    return false;
  }
  if (!animations->empty() || !reduced_animations->empty()) {
    absl::StatusOr<IconMap> drawings =
        DecodeIconsSection(body(ThemeSection::kIcons));
    absl::StatusOr<IconMap> decorations =
        DecodeDecorationsSection(body(ThemeSection::kIcons));
    if (!drawings.ok() || !decorations.ok()) {
      return false;
    }
    benchmark::DoNotOptimize(drawings);
    benchmark::DoNotOptimize(decorations);
  }
  const absl::StatusOr<std::string> theme_id =
      DecodeThemeId(body(ThemeSection::kPalette));
  absl::StatusOr<TokenMap> tokens =
      DecodeTokensSection(body(ThemeSection::kTokens));
  const absl::StatusOr<IconMap> icons =
      DecodeIconsSection(body(ThemeSection::kIcons));
  if (!theme_id.ok() || !tokens.ok() || !icons.ok() || icons->empty()) {
    return false;
  }
  benchmark::DoNotOptimize(tokens);
  for (const auto& [name, icon] : *icons) {
    const absl::StatusOr<CoverageBitmap> bitmap =
        RasteriseIcon(icon, kIconPixels, kIconPixels);
    if (!bitmap.ok()) {
      return false;
    }
    const std::uint8_t* pixels = bitmap->pixels.data();
    benchmark::DoNotOptimize(pixels);
  }
  return true;
}

void ResolveAndDrawEmbeddedTheme(benchmark::State& state, const char* id) {
  const std::string theme(id);
  while (state.KeepRunning()) {
    if (!Activate(theme)) {
      state.SkipWithError("the embedded theme cannot be activated");
      return;
    }
  }
}
BENCHMARK_CAPTURE(ResolveAndDrawEmbeddedTheme, classic, "cat.lux.theme.classic")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ResolveAndDrawEmbeddedTheme, inline, "cat.lux.theme.inline")
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(ResolveAndDrawEmbeddedTheme, edge, "cat.lux.theme.edge")
    ->Unit(benchmark::kMicrosecond);

}
}
