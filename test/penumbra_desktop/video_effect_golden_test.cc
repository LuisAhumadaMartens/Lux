#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/ambient_fill.h"
#include "penumbra/desktop/video/ambient_filter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/shader_blobs.h"
#include "penumbra/desktop/video/video_effect.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "test_frames.h"
#include "video_effect_probe.h"

namespace penumbra::desktop {
namespace {

using testing::AvailableBackends;
using testing::CreateOffscreenPresenter;
using testing::OffscreenOptions;
using testing::OffscreenPresenter;
using testing::PresenterBackend;
using testing::TestFrame;

constexpr VideoColour kFill{.red = 40, .green = 80, .blue = 120, .alpha = 255};
constexpr int32_t kBoxWidth = 320;
constexpr int32_t kBoxHeight = 180;
constexpr int32_t kFrameHeight = 120;
constexpr int32_t kColumn = 70;
constexpr int32_t kLetterboxRow = 10;
constexpr int kTolerance = 6;
constexpr const char* kProbe = "cat.lux.test.probe";

size_t Offset(PixelSize size, int32_t x, int32_t y) {
  return ((static_cast<size_t>(y) * static_cast<size_t>(size.width)) +
          static_cast<size_t>(x)) *
         4;
}

RgbaImage Uniform(PixelSize size, const std::vector<uint8_t>& pixel) {
  RgbaImage image;
  image.size = size;
  const size_t count =
      static_cast<size_t>(size.width) * static_cast<size_t>(size.height);
  for (size_t index = 0; index < count; ++index) {
    image.pixels.insert(image.pixels.end(), pixel.begin(), pixel.end());
  }
  return image;
}

TestFrame WhiteFrame() {
  ColorSpace color;
  color.primaries = 1;
  color.transfer = 1;
  color.matrix = 1;
  TestFrame frame(PixelFormat::kI420, kBoxWidth, kFrameHeight, color);
  for (int32_t y = 0; y < kFrameHeight; ++y) {
    for (int32_t x = 0; x < kBoxWidth; ++x) {
      frame.SetLuma(x, y, 235);
    }
  }
  for (int32_t y = 0; y < frame.Layout().chroma_height; ++y) {
    for (int32_t x = 0; x < frame.Layout().chroma_width; ++x) {
      frame.SetChroma(x, y, 128, 128);
    }
  }
  frame.Frame().presentation_time = MediaTime::FromMilliseconds(0);
  return frame;
}

VideoEffectDescription Probe() {
  const ShaderBinaries& binaries = VideoEffectProbeFragmentShader();
  VideoEffectDescription description;
  description.name = kProbe;
  description.passes.push_back(
      {.spirv = {binaries.spirv.begin(), binaries.spirv.end()},
       .msl = {binaries.msl.begin(), binaries.msl.end()}});
  description.parameters = {{.name = "gain", .default_value = 1.0F},
                            {.name = "lift", .default_value = 0.0F},
                            {.name = "rows", .default_value = 0.0F},
                            {.name = "spare", .default_value = 0.0F},
                            {.name = "scale", .default_value = 0.0F}};
  return description;
}

std::shared_ptr<const VideoEffectRegistry> Registry(
    const VideoEffectDescription& description) {
  auto registry = std::make_shared<VideoEffectRegistry>();
  static_cast<void>(registry->Register(description));
  return registry;
}

VideoFilterStack ProbeStack(std::vector<VideoEffectParameter> parameters) {
  VideoFilterStack stack;
  stack.operation_count = 1;
  stack.operations.at(0) = {.kind = VideoFilterKind::kBrightness,
                            .amount = 0.25F};
  stack.effect = {.name = kProbe, .parameters = std::move(parameters)};
  return stack;
}

VideoFilterStack HalfGain() {
  return ProbeStack(
      {{.name = "gain", .value = 0.5F}, {.name = "lift", .value = 0.1F}});
}

class VideoEffectGoldenTest
    : public ::testing::TestWithParam<PresenterBackend> {
 protected:
  void SetUp() override {
    OffscreenOptions options;
    options.logical_size = testing::Size(kBoxWidth, kBoxHeight);
    options.ambient.conditions = [] { return AmbientConditions{}; };
    options.ambient.clock_ns = [this] { return now_ns_; };
    presenter_ = CreateOffscreenPresenter(GetParam(), options);
    if (presenter_ == nullptr) {
      GTEST_SKIP() << "The presenter is unavailable";
    }
  }

  void Register(const VideoEffectDescription& description) {
    presenter_->Window().SetVideoEffects(Registry(description));
  }

  RgbaImage Filter(const RgbaImage& input,
                   const std::vector<AmbientFilterPass>& passes) {
    absl::StatusOr<RgbaImage> output = presenter_->FilterImage(input, passes);
    EXPECT_TRUE(output.ok()) << output.status();
    return output.ok() ? *output : Uniform(input.size, {0, 0, 0, 0});
  }

  std::vector<AmbientFilterPass> ProbePasses(
      const VideoEffectDescription& description,
      std::vector<VideoEffectParameter> parameters, PixelSize working,
      PixelSize box) {
    const std::shared_ptr<const VideoEffectRegistry> registry =
        Registry(description);
    presenter_->Window().SetVideoEffects(registry);
    const std::optional<VideoEffectSelection> selection = registry->Select(
        VideoEffect{.name = kProbe, .parameters = std::move(parameters)});
    EXPECT_TRUE(selection.has_value());
    return selection.has_value() ? PlanAmbientEffect(*selection, working, box)
                                 : std::vector<AmbientFilterPass>{};
  }

  void Present(const TestFrame* frame, const VideoFilterStack& stack) {
    PresentRequest request;
    request.frame = frame == nullptr ? nullptr : &frame->Frame();
    request.fill = {
        .mode = VideoFillMode::kAmbient, .colour = kFill, .filter = stack};
    request.source = 1;
    ASSERT_TRUE(presenter_->Get().Present(request).ok());
  }

  void Settle(const VideoFilterStack& stack) {
    now_ns_ += 2 * kAmbientFadeInNs;
    Present(nullptr, stack);
    now_ns_ += 2 * kAmbientFadeInNs;
    Present(nullptr, stack);
  }

  void ExpectLetterbox(int grey, const char* what) {
    const absl::StatusOr<RgbaImage> image = presenter_->ReadbackTarget();
    ASSERT_TRUE(image.ok()) << image.status();
    const size_t offset = Offset(image->size, kColumn, kLetterboxRow);
    for (size_t channel = 0; channel < 3; ++channel) {
      EXPECT_LE(std::abs(image->pixels.at(offset + channel) - grey), kTolerance)
          << what << ", channel " << channel;
    }
  }

  void ShowWhite(const VideoFilterStack& stack) {
    const TestFrame frame = WhiteFrame();
    Present(&frame, stack);
    Settle(stack);
  }

  int64_t now_ns_ = 1'000'000'000;
  std::unique_ptr<OffscreenPresenter> presenter_;
};

TEST_P(VideoEffectGoldenTest, ARegisteredEffectDrawsTheFill) {
  Register(Probe());
  ShowWhite(HalfGain());
  ExpectLetterbox(153, "half gain and a tenth of lift over white");
}

TEST_P(VideoEffectGoldenTest, AnUnregisteredEffectDrawsTheFallback) {
  ShowWhite(HalfGain());
  ExpectLetterbox(64, "no registry");

  VideoEffectDescription other = Probe();
  other.name = "cat.lux.test.other";
  Register(other);
  Settle(HalfGain());
  ExpectLetterbox(64, "another effect is registered");
}

TEST_P(VideoEffectGoldenTest, AnEffectAskingForAnExtraPassDrawsTheFallback) {
  VideoEffectDescription two = Probe();
  two.passes.push_back(two.passes.front());
  ASSERT_EQ(CheckVideoEffect(two), VideoEffectCheck::kPasses);
  Register(two);
  ShowWhite(HalfGain());
  ExpectLetterbox(64, "two passes are over the budget");
}

TEST_P(VideoEffectGoldenTest, AnUndeclaredParameterDrawsTheFallback) {
  Register(Probe());
  ShowWhite(ProbeStack(
      {{.name = "gain", .value = 0.5F}, {.name = "newer", .value = 1.0F}}));
  ExpectLetterbox(64, "the theme passes a parameter the effect lacks");
}

TEST_P(VideoEffectGoldenTest, AnEffectThatDoesNotCompileDrawsTheFallback) {
  VideoEffectDescription broken = Probe();
  broken.passes.front() = {.spirv = {'L', 'U', 'X', '\n'},
                           .msl = {'L', 'U', 'X', '\n'}};
  ASSERT_EQ(CheckVideoEffect(broken), VideoEffectCheck::kUsable);
  Register(broken);
  ShowWhite(HalfGain());
  ExpectLetterbox(64, "the pass did not compile");
  Settle(ProbeStack({}));
  ExpectLetterbox(64, "the failure is remembered");
}

TEST_P(VideoEffectGoldenTest, ALateRegistrationRedrawsThePausedPicture) {
  ShowWhite(HalfGain());
  ExpectLetterbox(64, "before the registration");
  Register(Probe());
  Settle(HalfGain());
  ExpectLetterbox(153, "after the registration");
  presenter_->Window().SetVideoEffects(nullptr);
  Settle(HalfGain());
  ExpectLetterbox(64, "after the registry is removed");
}

TEST_P(VideoEffectGoldenTest, ThePassReadsTheImageAndItsParametersInOrder) {
  const PixelSize size = testing::Size(8, 8);
  const RgbaImage output = Filter(
      Uniform(size, {200, 100, 50, 255}),
      ProbePasses(Probe(), {{.name = "gain", .value = 0.5F}}, size, size));
  ASSERT_EQ(output.size, size);
  const size_t offset = Offset(size, 3, 4);
  EXPECT_NEAR(output.pixels.at(offset), 25, 2);
  EXPECT_NEAR(output.pixels.at(offset + 1), 50, 2);
  EXPECT_NEAR(output.pixels.at(offset + 2), 100, 2);
}

TEST_P(VideoEffectGoldenTest, TheResultIsOpaqueWhateverThePassWrites) {
  const PixelSize size = testing::Size(8, 8);
  const RgbaImage output = Filter(Uniform(size, {200, 100, 50, 40}),
                                  ProbePasses(Probe(), {}, size, size));
  for (size_t pixel = 0; pixel < 64; ++pixel) {
    ASSERT_EQ(output.pixels.at((pixel * 4) + 3), 255) << pixel;
  }
}

TEST_P(VideoEffectGoldenTest, TheFirstRowIsTheTopOfThePicture) {
  const PixelSize size = testing::Size(8, 64);
  const RgbaImage output = Filter(
      Uniform(size, {0, 0, 0, 255}),
      ProbePasses(Probe(), {{.name = "rows", .value = 1.0F}}, size, size));
  EXPECT_NEAR(output.pixels.at(Offset(size, 4, 0) + 1), 2, 2);
  EXPECT_NEAR(output.pixels.at(Offset(size, 4, 32) + 1), 129, 2);
  EXPECT_NEAR(output.pixels.at(Offset(size, 4, 63) + 1), 253, 2);
}

TEST_P(VideoEffectGoldenTest, TheExtentHoldsTheWorkingSizeAndTheBox) {
  const PixelSize working = testing::Size(16, 8);
  const RgbaImage output =
      Filter(Uniform(working, {0, 0, 0, 255}),
             ProbePasses(Probe(), {{.name = "scale", .value = 1.0F}}, working,
                         testing::Size(64, 32)));
  EXPECT_NEAR(output.pixels.at(Offset(working, 5, 5) + 2), 64, 2);
}

TEST_P(VideoEffectGoldenTest, TheLeadingBlurRunsBeforeThePass) {
  const PixelSize size = testing::Size(128, 64);
  RgbaImage input = Uniform(size, {0, 0, 0, 255});
  for (int32_t y = 0; y < size.height; ++y) {
    for (int32_t x = size.width / 2; x < size.width; ++x) {
      input.pixels.at(Offset(size, x, y)) = 200;
    }
  }
  VideoEffectDescription blurred = Probe();
  blurred.blur_percent = 5.0F;
  const RgbaImage soft = Filter(input, ProbePasses(blurred, {}, size, size));
  const RgbaImage sharp = Filter(input, ProbePasses(Probe(), {}, size, size));
  const auto blue = [&size](const RgbaImage& image, int32_t x) {
    return static_cast<int>(image.pixels.at(Offset(size, x, 32) + 2));
  };
  EXPECT_NEAR(blue(sharp, 61), 0, 1);
  EXPECT_NEAR(blue(sharp, 66), 200, 1);
  EXPECT_GT(blue(soft, 61), 20);
  EXPECT_LT(blue(soft, 66), 180);
  EXPECT_NEAR(blue(soft, 4), 0, 1);
  EXPECT_NEAR(blue(soft, 123), 200, 1);
}

INSTANTIATE_TEST_SUITE_P(Backends, VideoEffectGoldenTest,
                         ::testing::ValuesIn(AvailableBackends()),
                         ::testing::PrintToStringParamName());

}
}
