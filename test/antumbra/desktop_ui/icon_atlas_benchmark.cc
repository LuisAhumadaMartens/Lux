#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "benchmark/benchmark.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/icons.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace lux::desktop_ui {
namespace {

constexpr int kMorphCurves = 24;

struct Point {
  double x;
  double y;
};

Point Polar(double radius, double angle) {
  return {.x = 12 + (radius * std::cos(angle)),
          .y = 12 + (radius * std::sin(angle))};
}

std::string MorphingPart() {
  const double step = 2 * std::numbers::pi / kMorphCurves;
  const Point start = Polar(10, 0);
  std::string path = absl::StrCat("M ", start.x, " ", start.y);
  for (int i = 0; i < kMorphCurves; ++i) {
    const double from = i * step;
    const double bulge = i % 2 == 0 ? 11.5 : 6.5;
    const Point first = Polar(bulge, from + (step / 3));
    const Point second = Polar(bulge, from + (2 * step / 3));
    const Point end = Polar(10, from + step);
    absl::StrAppend(&path, " C ", first.x, " ", first.y, " ", second.x, " ",
                    second.y, " ", end.x, " ", end.y);
  }
  return absl::StrCat(
      "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='",
      path,
      " Z' fill='currentColor' stroke='currentColor' stroke-width='1' "
      "stroke-linejoin='round'/></svg>");
}

void BuildDefaultIconAtlas(benchmark::State& state) {
  const absl::StatusOr<std::shared_ptr<const IconSet>> icons = DefaultIconSet();
  if (!icons.ok()) {
    state.SkipWithError("the default icons cannot be read");
    return;
  }
  const int pixels_per_unit = static_cast<int>(state.range(0));
  while (state.KeepRunning()) {
    absl::StatusOr<IconCoverageAtlas> atlas =
        IconCoverageAtlas::Create(**icons, pixels_per_unit);
    if (!atlas.ok()) {
      state.SkipWithError("the atlas cannot be built");
      return;
    }
    benchmark::DoNotOptimize(atlas->Pixels().data());
  }
}
BENCHMARK(BuildDefaultIconAtlas)
    ->Arg(2)
    ->Arg(4)
    ->Arg(8)
    ->Unit(benchmark::kMicrosecond);

void ActivateDefaultTheme(benchmark::State& state) {
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::optional<umbra::theme::ThemeFiles> files =
      umbra::theme::ReadFolder(
          std::filesystem::path(LUX_OFFICIAL_THEMES) / "daylight", diagnostics);
  if (!files.has_value()) {
    state.SkipWithError("the default theme cannot be read");
    return;
  }
  const int pixels_per_unit = static_cast<int>(state.range(0));
  while (state.KeepRunning()) {
    diagnostics.clear();
    const std::unique_ptr<umbra::theme::ThemeResolver> resolver =
        umbra::theme::ThemeResolver::Create(
            *files, umbra::theme::EmbeddedContract(), diagnostics);
    if (resolver == nullptr || !resolver->Select({}, diagnostics) ||
        resolver->Current()->icons == nullptr) {
      state.SkipWithError("the default theme does not resolve");
      return;
    }
    absl::StatusOr<IconCoverageAtlas> atlas =
        IconCoverageAtlas::Create(*resolver->Current()->icons, pixels_per_unit);
    if (!atlas.ok()) {
      state.SkipWithError("the atlas cannot be built");
      return;
    }
    benchmark::DoNotOptimize(atlas->Pixels().data());
  }
}
BENCHMARK(ActivateDefaultTheme)->Arg(4)->Unit(benchmark::kMicrosecond);

void RedrawMorphingPart(benchmark::State& state) {
  const absl::StatusOr<std::shared_ptr<const IconSet>> icons = DefaultIconSet();
  const absl::StatusOr<umbra::theme::SvgIcon> part =
      umbra::theme::ReadSvgIcon(MorphingPart());
  if (!icons.ok() || !part.ok()) {
    state.SkipWithError("the icons cannot be read");
    return;
  }
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(**icons, static_cast<int>(state.range(0)));
  if (!atlas.ok()) {
    state.SkipWithError("the atlas cannot be built");
    return;
  }
  while (state.KeepRunning()) {
    if (!atlas->Redraw(IconId::kPlay, *part).ok()) {
      state.SkipWithError("the part cannot be drawn");
      return;
    }
    benchmark::DoNotOptimize(atlas->Pixels().data());
  }
}
BENCHMARK(RedrawMorphingPart)
    ->Arg(2)
    ->Arg(4)
    ->Arg(8)
    ->Unit(benchmark::kMicrosecond);

}
}
