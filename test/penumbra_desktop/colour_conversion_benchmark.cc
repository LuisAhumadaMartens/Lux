#include <benchmark/benchmark.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "penumbra/desktop/video/color_conversion.h"
#include "penumbra/desktop/video/plane_layout.h"
#include "penumbra/desktop/video/tone_mapping.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

constexpr std::array<PixelFormat, 4> kFormats = {
    PixelFormat::kI420, PixelFormat::kNv12, PixelFormat::kI010,
    PixelFormat::kP010};
constexpr std::array<uint8_t, 3> kMatrices = {5, 1, 9};

void ConversionParamsPerFrame(benchmark::State& state) {
  const PixelFormat format = kFormats.at(static_cast<size_t>(state.range(0)));
  const auto width = static_cast<int32_t>(state.range(1));
  const auto height = static_cast<int32_t>(state.range(2));
  ColorSpace color;
  size_t index = 0;
  for (auto _ : state) {
    static_cast<void>(_);
    color.matrix = kMatrices.at(index);
    color.full_range = (index & 1U) != 0;
    index = (index + 1) % kMatrices.size();
    std::optional<ConversionParams> params =
        ComputeConversionParams(format, color, width, height);
    if (!params.has_value()) {
      state.SkipWithError("conversion parameters unavailable");
      return;
    }
    benchmark::DoNotOptimize(params);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(ConversionParamsPerFrame)
    ->Args({0, 1920, 1080})
    ->Args({1, 1920, 1080})
    ->Args({2, 3840, 2160})
    ->Args({3, 3840, 2160});

void DescribePlanesPerFrame(benchmark::State& state) {
  const PixelFormat format = kFormats.at(static_cast<size_t>(state.range(0)));
  for (auto _ : state) {
    static_cast<void>(_);
    std::optional<PlaneLayout> layout = DescribePlanes(format, 3840, 2160);
    if (!layout.has_value()) {
      state.SkipWithError("plane layout unavailable");
      return;
    }
    benchmark::DoNotOptimize(layout);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(DescribePlanesPerFrame)->DenseRange(0, 3);

LinearRgb Signal(size_t step) {
  const auto base = static_cast<double>(step % 64) / 64.0;
  return {base, 1.0 - base, (base * 0.5) + 0.25};
}

void ToneMapPixels(benchmark::State& state) {
  const HdrTransfer transfer =
      state.range(0) == 0 ? HdrTransfer::kPq : HdrTransfer::kHlg;
  const ToneMappingAlgorithm algorithm = state.range(1) == 0
                                             ? ToneMappingAlgorithm::kBt2390
                                             : ToneMappingAlgorithm::kClip;
  const LuminanceRange source = SourceRange(transfer, {});
  size_t step = 0;
  for (auto _ : state) {
    static_cast<void>(_);
    LinearRgb mapped =
        ToneMapToSdr(Signal(step++), transfer, source, algorithm, 203.0);
    benchmark::DoNotOptimize(mapped);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(ToneMapPixels)
    ->Args({0, 0})
    ->Args({0, 1})
    ->Args({1, 0})
    ->Args({1, 1});

void ToneMapParamsPerFrame(benchmark::State& state) {
  const LuminanceRange source = SourceRange(HdrTransfer::kPq, {});
  for (auto _ : state) {
    static_cast<void>(_);
    ToneMapParams params = ComputeToneMapParams(
        HdrTransfer::kPq, source, ToneMappingAlgorithm::kBt2390, 203.0);
    benchmark::DoNotOptimize(params);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(ToneMapParamsPerFrame);

}
}
