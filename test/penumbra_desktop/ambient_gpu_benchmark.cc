#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "core_video_buffers.h"
#include "overlay_quads.h"
#include "penumbra/desktop/video/ambient_fill.h"
#include "penumbra/desktop/video/color_conversion.h"
#include "penumbra/desktop/video/metal_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "test_frames.h"

namespace penumbra::desktop {
namespace {

constexpr int64_t kFramesPerSecond = 60;
constexpr std::chrono::nanoseconds kRefresh{1'000'000'000 / kFramesPerSecond};
constexpr int kFramesPerBlock = 120;
constexpr int kSettlingFrames = 30;
constexpr size_t kPoolSize = 6;
constexpr int64_t kRounds = 5;
constexpr double kTail = 0.95;
constexpr VideoColour kFill{.red = 255, .green = 0, .blue = 255, .alpha = 255};

double Percentile(std::vector<int64_t> samples, double share) {
  std::ranges::sort(samples);
  const auto index = static_cast<size_t>(
      std::llround(share * static_cast<double>(samples.size() - 1)));
  return static_cast<double>(samples.at(index));
}

VideoFilterStack HeaviestStack() {
  VideoFilterStack stack;
  stack.blur_percent = 25.0F;
  stack.operation_count = kMaxVideoFilterOperations;
  constexpr std::array<VideoFilterKind, kMaxVideoFilterOperations> kKinds = {
      VideoFilterKind::kBrightness, VideoFilterKind::kContrast,
      VideoFilterKind::kSaturate,   VideoFilterKind::kTint,
      VideoFilterKind::kOpacity,    VideoFilterKind::kVignette,
      VideoFilterKind::kNoise,      VideoFilterKind::kSaturate};
  for (size_t index = 0; index < kKinds.size(); ++index) {
    stack.operations.at(index) = {
        .kind = kKinds.at(index),
        .amount = 0.9F,
        .colour = {.red = 16, .green = 32, .blue = 64, .alpha = 64}};
  }
  return stack;
}

bool HasFillColourAt(const RgbaImage& image, int32_t x, int32_t y) {
  const size_t offset =
      (static_cast<size_t>(y) * static_cast<size_t>(image.size.width) +
       static_cast<size_t>(x)) *
      4;
  return image.pixels.at(offset) == kFill.red &&
         image.pixels.at(offset + 1) == kFill.green &&
         image.pixels.at(offset + 2) == kFill.blue;
}

class Playback {
 public:
  Playback(MetalPresenter& presenter, std::vector<DecodedVideoFrame> pool)
      : presenter_(&presenter), pool_(std::move(pool)) {}

  bool Play(VideoFillMode mode, const VideoFilterStack& filter,
            std::vector<int64_t>& samples) {
    auto next = std::chrono::steady_clock::now();
    for (int index = 0; index < kFramesPerBlock; ++index) {
      DecodedVideoFrame& frame =
          pool_.at(static_cast<size_t>(shown_) % kPoolSize);
      frame.presentation_time =
          MediaTime::FromMicroseconds(shown_ * 1'000'000 / kFramesPerSecond);
      ++shown_;
      PresentRequest request;
      request.frame = &frame;
      request.fill = {.mode = mode, .colour = kFill, .filter = filter};
      const int64_t before = presenter_->CompletedGpuTimeNs();
      if (!presenter_->Present(request).ok()) {
        return false;
      }
      presenter_->WaitIdle();
      if (index >= kSettlingFrames) {
        samples.push_back(presenter_->CompletedGpuTimeNs() - before);
      }
      next += kRefresh;
      std::this_thread::sleep_until(next);
    }
    return true;
  }

 private:
  MetalPresenter* presenter_;
  std::vector<DecodedVideoFrame> pool_;
  int64_t shown_ = 0;
};

void MeasureAmbient(benchmark::State& state, const VideoFilterStack& filter,
                    bool with_glass = false) {
  const auto height = static_cast<int32_t>(state.range(0));
  const int32_t width = height * 16 / 9;
  const int32_t picture_height = width * 5 / 12;

  MetalPresenterOptions options;
  options.offscreen_logical_size = testing::Size(width, height);
  options.ambient.conditions = [] { return AmbientConditions{}; };
  absl::StatusOr<std::unique_ptr<MetalPresenter>> created =
      MetalPresenter::Create(options);
  if (!created.ok()) {
    state.SkipWithError(std::string(created.status().message()));
    return;
  }
  const std::unique_ptr<MetalPresenter> presenter = *std::move(created);
  presenter->SetContentFrameRate(
      Rational::Create(kFramesPerSecond, 1).value_or(Rational()));
  std::shared_ptr<testing::GlassOverlay> overlay;
  if (with_glass) {
    overlay = std::make_shared<testing::GlassOverlay>();
    overlay->surfaces.push_back({.box = {.x = width / 8,
                                         .y = height * 3 / 4,
                                         .width = width * 3 / 4,
                                         .height = height / 6},
                                 .filter = filter,
                                 .tint = {0.0F, 0.0F, 0.0F, 0.2F},
                                 .fallback = {1.0F, 0.0F, 1.0F, 1.0F},
                                 .opacity = 1.0F,
                                 .turned_degrees = 0.0F});
  }

  ColorSpace color;
  color.matrix = 1;
  const testing::TestFrame bars = testing::MakeColourBarFrame(
      PixelFormat::kNv12, width, picture_height, color, MatrixStandard::kBt709);
  std::vector<DecodedVideoFrame> pool;
  for (size_t index = 0; index < kPoolSize; ++index) {
    DecodedVideoFrame frame = testing::MakeCoreVideoFrame(bars, false);
    if (frame.storage == nullptr) {
      state.SkipWithError("The pixel buffer could not be created");
      return;
    }
    pool.push_back(std::move(frame));
  }

  Playback playback(*presenter, std::move(pool));
  std::vector<int64_t> solid;
  std::vector<int64_t> ambient;
  for (auto _ : state) {
    static_cast<void>(_);
    if (with_glass) {
      presenter->SetOverlaySource(nullptr);
    }
    if (!playback.Play(VideoFillMode::kSolid, {}, solid)) {
      state.SkipWithError("Present failed");
      return;
    }
    if (with_glass) {
      presenter->SetOverlaySource(overlay);
    }
    const uint64_t prior_samples = presenter->Stats().picture_samples;
    if (!playback.Play(VideoFillMode::kAmbient, filter, ambient)) {
      state.SkipWithError("Present failed");
      return;
    }
    const absl::StatusOr<RgbaImage> shown = presenter->ReadbackTarget();
    if (!shown.ok() || HasFillColourAt(*shown, 0, 0)) {
      state.SkipWithError("The ambient fill was not drawn");
      return;
    }
    if (with_glass) {
      const PixelRect& dock = overlay->surfaces.front().box;
      if (presenter->Stats().picture_samples - prior_samples <
              kFramesPerBlock ||
          HasFillColourAt(*shown, dock.x + (dock.width / 2),
                          dock.y + (dock.height / 2))) {
        state.SkipWithError("The glass backdrop did not sample the picture");
        return;
      }
    }
  }

  const double solid_median = Percentile(solid, 0.5);
  const double ambient_tail = Percentile(ambient, kTail);
  state.counters["solid_median_gpu_ns"] = solid_median;
  state.counters["ambient_median_gpu_ns"] = Percentile(ambient, 0.5);
  state.counters["ambient_p95_gpu_ns"] = ambient_tail;
  state.counters["added_gpu_ns"] = std::max(0.0, ambient_tail - solid_median);
}

void AmbientFillGpuTime(benchmark::State& state) {
  MeasureAmbient(state, VideoFilterStack{});
}

void AmbientFilterGpuTime(benchmark::State& state) {
  MeasureAmbient(state, HeaviestStack());
}

void AmbientAndGlassGpuTime(benchmark::State& state) {
  MeasureAmbient(state, HeaviestStack(), true);
}

BENCHMARK(AmbientFillGpuTime)
    ->ArgName("height")
    ->Arg(1080)
    ->Arg(2160)
    ->Iterations(kRounds)
    ->Unit(benchmark::kMillisecond);

BENCHMARK(AmbientFilterGpuTime)
    ->ArgName("height")
    ->Arg(1080)
    ->Arg(2160)
    ->Iterations(kRounds)
    ->Unit(benchmark::kMillisecond);

BENCHMARK(AmbientAndGlassGpuTime)
    ->ArgName("height")
    ->Arg(1080)
    ->Arg(2160)
    ->Iterations(kRounds)
    ->Unit(benchmark::kMillisecond);

}
}
