#include <benchmark/benchmark.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "core_video_buffers.h"
#include "penumbra/desktop/video/color_conversion.h"
#include "penumbra/desktop/video/metal_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "test_frames.h"

namespace penumbra::desktop {
namespace {

constexpr int64_t kFramesPerSecond = 60;
constexpr std::chrono::nanoseconds kRefresh{1'000'000'000 / kFramesPerSecond};
constexpr int64_t kSettlingFrames = 30;
constexpr size_t kPoolSize = 6;
constexpr int64_t kSeconds = 10;
constexpr size_t kBytesPerPixel = 4;
constexpr double kNanosecondsPerSecond = 1e9;
constexpr double kPermille = 1000.0;

bool HasPicture(const RgbaImage& image) {
  for (size_t offset = kBytesPerPixel; offset < image.pixels.size(); ++offset) {
    if (image.pixels[offset] != image.pixels[offset % kBytesPerPixel]) {
      return true;
    }
  }
  return false;
}

void PlaybackGpuUse(benchmark::State& state) {
  const auto height = static_cast<int32_t>(state.range(0));
  const int32_t width = height * 16 / 9;

  MetalPresenterOptions options;
  options.offscreen_logical_size = testing::Size(width, height);
  absl::StatusOr<std::unique_ptr<MetalPresenter>> created =
      MetalPresenter::Create(options);
  if (!created.ok()) {
    state.SkipWithError(std::string(created.status().message()));
    return;
  }
  const std::unique_ptr<MetalPresenter> presenter = *std::move(created);
  presenter->SetContentFrameRate(
      Rational::Create(kFramesPerSecond, 1).value_or(Rational()));

  ColorSpace color;
  color.matrix = 1;
  const testing::TestFrame bars = testing::MakeColourBarFrame(
      PixelFormat::kNv12, width, height, color, MatrixStandard::kBt709);
  std::vector<DecodedVideoFrame> pool;
  for (size_t index = 0; index < kPoolSize; ++index) {
    DecodedVideoFrame frame = testing::MakeCoreVideoFrame(bars, false);
    if (frame.storage == nullptr) {
      state.SkipWithError("The pixel buffer could not be created");
      return;
    }
    pool.push_back(std::move(frame));
  }

  int64_t shown = 0;
  int64_t measured = 0;
  int64_t busy_ns = 0;
  auto next = std::chrono::steady_clock::now();
  for (auto _ : state) {
    static_cast<void>(_);
    for (int64_t index = 0; index < kFramesPerSecond; ++index) {
      DecodedVideoFrame& frame =
          pool.at(static_cast<size_t>(shown) % kPoolSize);
      frame.presentation_time =
          MediaTime::FromMicroseconds(shown * 1'000'000 / kFramesPerSecond);
      PresentRequest request;
      request.frame = &frame;
      const int64_t before = presenter->CompletedGpuTimeNs();
      if (!presenter->Present(request).ok()) {
        state.SkipWithError("Present failed");
        return;
      }
      presenter->WaitIdle();
      if (presenter->FailedCommandBuffers() != 0) {
        state.SkipWithError("The GPU failed to execute a frame");
        return;
      }
      if (++shown > kSettlingFrames) {
        busy_ns += presenter->CompletedGpuTimeNs() - before;
        ++measured;
      }
      next += kRefresh;
      std::this_thread::sleep_until(next);
    }
  }

  const absl::StatusOr<RgbaImage> drawn = presenter->ReadbackTarget();
  if (!drawn.ok() || !HasPicture(*drawn)) {
    state.SkipWithError("The picture was not drawn");
    return;
  }
  if (busy_ns <= 0) {
    state.SkipWithError("Metal reported no GPU time");
    return;
  }
  const double frame_seconds = static_cast<double>(busy_ns) /
                               static_cast<double>(measured) /
                               kNanosecondsPerSecond;
  state.counters["gpu_busy_permille"] =
      frame_seconds * static_cast<double>(kFramesPerSecond) * kPermille;
}

BENCHMARK(PlaybackGpuUse)
    ->ArgName("height")
    ->Arg(1080)
    ->Iterations(kSeconds)
    ->Unit(benchmark::kMillisecond);

}
}
