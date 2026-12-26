#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include "absl/status/statusor.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/ambient_fill.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "test_frames.h"

namespace penumbra::desktop {
namespace {

using testing::AvailableBackends;
using testing::CreateOffscreenPresenter;
using testing::OffscreenOptions;
using testing::OffscreenPresenter;
using testing::PresenterBackend;
using testing::TestFrame;

constexpr int kTolerance = 6;
constexpr int32_t kWidth = 320;
constexpr int32_t kHeight = 180;
constexpr int32_t kFrameWidth = 320;
constexpr int32_t kFrameHeight = 120;
constexpr int32_t kEdge = 160;
constexpr PixelRect kDock{.x = 0, .y = 120, .width = 320, .height = 60};
constexpr int32_t kPictureRow = 130;
constexpr int32_t kLetterboxRow = 170;
constexpr int32_t kAboveRow = 90;
constexpr int32_t kLeftColumn = 60;
constexpr int32_t kRightColumn = 260;
constexpr VideoColour kFill{.red = 40, .green = 80, .blue = 120, .alpha = 255};
constexpr std::array<float, 4> kFallback = {0.0F, 1.0F, 0.0F, 1.0F};
constexpr std::array<float, 4> kNoTint = {0.0F, 0.0F, 0.0F, 0.0F};
constexpr uint16_t kWhiteCode = 235;
constexpr uint16_t kBlackCode = 16;
constexpr uint16_t kNeutralChroma = 128;

struct Pixel {
  int red = 0;
  int green = 0;
  int blue = 0;
};

ColorSpace Bt709() {
  ColorSpace color;
  color.primaries = 1;
  color.transfer = 1;
  color.matrix = 1;
  return color;
}

TestFrame MakeSplitFrame(uint16_t left, uint16_t right) {
  TestFrame frame(PixelFormat::kI420, kFrameWidth, kFrameHeight, Bt709());
  for (int32_t y = 0; y < kFrameHeight; ++y) {
    for (int32_t x = 0; x < kFrameWidth; ++x) {
      frame.SetLuma(x, y, x < kEdge ? left : right);
    }
  }
  for (int32_t y = 0; y < frame.Layout().chroma_height; ++y) {
    for (int32_t x = 0; x < frame.Layout().chroma_width; ++x) {
      frame.SetChroma(x, y, kNeutralChroma, kNeutralChroma);
    }
  }
  frame.Frame().presentation_time = MediaTime::FromMilliseconds(0);
  return frame;
}

VideoFilterStack Stack(float blur_percent,
                       const std::vector<VideoFilterOperation>& operations) {
  VideoFilterStack stack;
  stack.blur_percent = blur_percent;
  for (const VideoFilterOperation& operation : operations) {
    stack.operations.at(stack.operation_count) = operation;
    ++stack.operation_count;
  }
  return stack;
}

VideoFilterStack Halved() {
  return Stack(
      0.0F,
      {{.kind = VideoFilterKind::kBrightness, .amount = 0.5F, .colour = {}}});
}

OverlayGlass Dock(const VideoFilterStack& filter) {
  return OverlayGlass{.box = kDock,
                      .filter = filter,
                      .tint = kNoTint,
                      .fallback = kFallback,
                      .opacity = 1.0F};
}

class GlassSource final : public OverlaySource {
 public:
  absl::StatusOr<OverlayFrame> BuildOverlay(
      const OverlayTargetInfo& target) override {
    static_cast<void>(target);
    return OverlayFrame{.vertices = {},
                        .batches = {},
                        .atlas_updates = {},
                        .image_updates = {},
                        .released_images = {},
                        .glass = surfaces};
  }

  std::vector<OverlayGlass> surfaces;
};

class GlassGoldenTest : public ::testing::TestWithParam<PresenterBackend> {
 protected:
  void SetUp() override {
    OffscreenOptions options;
    options.logical_size = testing::Size(kWidth, kHeight);
    options.ambient.conditions = [this] { return conditions_; };
    options.ambient.clock_ns = [this] { return now_ns_; };
    presenter_ = CreateOffscreenPresenter(GetParam(), options);
    if (presenter_ == nullptr) {
      GTEST_SKIP() << "The presenter is unavailable";
    }
    source_ = std::make_shared<GlassSource>();
    presenter_->Get().SetOverlaySource(source_);
  }

  void Present(const TestFrame* frame,
               VideoFillMode mode = VideoFillMode::kSolid) {
    PresentRequest request;
    request.frame = frame == nullptr ? nullptr : &frame->Frame();
    request.fill = {.mode = mode, .colour = kFill};
    request.source = 1;
    ASSERT_TRUE(presenter_->Get().Present(request).ok());
  }

  Pixel At(int32_t x, int32_t y) {
    const absl::StatusOr<RgbaImage> image = presenter_->ReadbackTarget();
    EXPECT_TRUE(image.ok());
    if (!image.ok()) {
      return Pixel{};
    }
    const size_t offset =
        ((static_cast<size_t>(y) * static_cast<size_t>(image->size.width)) +
         static_cast<size_t>(x)) *
        4;
    return Pixel{.red = image->pixels.at(offset),
                 .green = image->pixels.at(offset + 1),
                 .blue = image->pixels.at(offset + 2)};
  }

  void ExpectPixel(int32_t x, int32_t y, int red, int green, int blue,
                   const char* what) {
    const Pixel actual = At(x, y);
    EXPECT_LE(std::abs(actual.red - red), kTolerance) << what;
    EXPECT_LE(std::abs(actual.green - green), kTolerance) << what;
    EXPECT_LE(std::abs(actual.blue - blue), kTolerance) << what;
  }

  void ExpectFallback(const char* what) {
    ExpectPixel(kLeftColumn, kPictureRow, 0, 255, 0, what);
    ExpectPixel(kRightColumn, kLetterboxRow, 0, 255, 0, what);
  }

  void ExpectDimmedGlass(const char* what) {
    ExpectPixel(kLeftColumn, kPictureRow, 128, 128, 128, what);
    ExpectPixel(kRightColumn, kPictureRow, 0, 0, 0, what);
  }

  AmbientConditions conditions_;
  int64_t now_ns_ = 1'000'000'000;
  std::shared_ptr<GlassSource> source_;
  std::unique_ptr<OffscreenPresenter> presenter_;
};

TEST_P(GlassGoldenTest, FiltersThePictureAndTheFillBehindTheSurfaceOnly) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  source_->surfaces = {Dock(Halved())};
  Present(&frame);
  ExpectDimmedGlass("the picture under the glass");
  ExpectPixel(kEdge - 3, kPictureRow, 128, 128, 128, "left of the edge");
  ExpectPixel(kEdge + 3, kPictureRow, 0, 0, 0, "right of the edge");
  ExpectPixel(kLeftColumn, kLetterboxRow, 20, 40, 60, "the fill under it");
  ExpectPixel(kLeftColumn, kAboveRow, 255, 255, 255, "above the glass");
  ExpectPixel(kLeftColumn, kDock.y - 2, 255, 255, 255, "just above it");
}

TEST_P(GlassGoldenTest, BlursAcrossAnEdgeInThePicture) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  source_->surfaces = {Dock(Stack(10.0F, {}))};
  Present(&frame);
  const Pixel blurred = At(kEdge, kPictureRow);
  EXPECT_GT(blurred.red, 60);
  EXPECT_LT(blurred.red, 195);
  ExpectPixel(kEdge - 2, kAboveRow, 255, 255, 255, "sharp above, left");
  ExpectPixel(kEdge + 2, kAboveRow, 0, 0, 0, "sharp above, right");
}

TEST_P(GlassGoldenTest, DrawsTheTintOverTheFilteredPicture) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  OverlayGlass glass = Dock(Halved());
  glass.tint = {1.0F, 0.0F, 0.0F, 0.5F};
  source_->surfaces = {glass};
  Present(&frame);
  ExpectPixel(kLeftColumn, kPictureRow, 192, 64, 64, "tinted white");
  ExpectPixel(kRightColumn, kPictureRow, 128, 0, 0, "tinted black");
}

TEST_P(GlassGoldenTest, AnOpacityOperationLetsThePictureThrough) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  source_->surfaces = {Dock(Stack(
      0.0F,
      {{.kind = VideoFilterKind::kBrightness, .amount = 0.0F, .colour = {}},
       {.kind = VideoFilterKind::kOpacity, .amount = 0.5F, .colour = {}}}))};
  Present(&frame);
  ExpectPixel(kLeftColumn, kPictureRow, 128, 128, 128, "half of the picture");
}

TEST_P(GlassGoldenTest, FadesWithTheSurface) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  OverlayGlass glass = Dock(Stack(
      0.0F,
      {{.kind = VideoFilterKind::kBrightness, .amount = 0.0F, .colour = {}}}));
  glass.opacity = 0.25F;
  source_->surfaces = {glass};
  Present(&frame);
  ExpectPixel(kLeftColumn, kPictureRow, 191, 191, 191, "a quarter shown");
}

TEST_P(GlassGoldenTest, AccessibilityAndMemoryConditionsAreSolidAtOnce) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  source_->surfaces = {Dock(Halved())};
  Present(&frame);
  for (const AmbientConditions& active :
       {AmbientConditions{.reduced_motion = false,
                          .reduced_transparency = true,
                          .high_contrast = false,
                          .low_memory = false,
                          .power_saving = false,
                          .thermal_pressure = false},
        AmbientConditions{.reduced_motion = false,
                          .reduced_transparency = false,
                          .high_contrast = true,
                          .low_memory = false,
                          .power_saving = false,
                          .thermal_pressure = false},
        AmbientConditions{.reduced_motion = false,
                          .reduced_transparency = false,
                          .high_contrast = false,
                          .low_memory = true,
                          .power_saving = false,
                          .thermal_pressure = false}}) {
    conditions_ = active;
    Present(nullptr);
    ExpectFallback("the next presentation");
    conditions_ = AmbientConditions{};
    Present(nullptr);
    ExpectDimmedGlass("eligible again");
  }
}

TEST_P(GlassGoldenTest, ShowsTheAmbientFillThroughTheGlass) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kWhiteCode);
  source_->surfaces = {Dock(Halved())};
  Present(&frame, VideoFillMode::kAmbient);
  now_ns_ += kAmbientFadeInNs;
  Present(nullptr, VideoFillMode::kAmbient);
  ExpectPixel(kLeftColumn, kAboveRow, 255, 255, 255, "the picture");
  ExpectPixel(kLeftColumn, kLetterboxRow, 128, 128, 128,
              "the ambient fill behind the glass");
}

TEST_P(GlassGoldenTest, DrawsNothingExtraOnceTheSurfaceIsGone) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  Present(&frame);
  const int64_t without = presenter_->LiveObjects()();
  source_->surfaces = {Dock(Halved())};
  Present(nullptr);
  ExpectDimmedGlass("drawn");
  const int64_t with_backdrop = presenter_->LiveObjects()();
  source_->surfaces = {};
  Present(nullptr);
  ExpectPixel(kLeftColumn, kPictureRow, 255, 255, 255, "removed");
  const int64_t after = presenter_->LiveObjects()();
  EXPECT_LT(after, with_backdrop);
  source_->surfaces = {Dock(Halved())};
  Present(nullptr);
  source_->surfaces = {};
  Present(nullptr);
  EXPECT_EQ(presenter_->LiveObjects()(), after);
  EXPECT_GE(after, without);
}

TEST_P(GlassGoldenTest, RefusesASurfaceOutsideTheTarget) {
  const TestFrame frame = MakeSplitFrame(kWhiteCode, kBlackCode);
  OverlayGlass glass = Dock(Halved());
  glass.box = PixelRect{.x = 0, .y = 150, .width = 320, .height = 60};
  source_->surfaces = {glass};
  PresentRequest request;
  request.frame = &frame.Frame();
  EXPECT_FALSE(presenter_->Get().Present(request).ok());
}

INSTANTIATE_TEST_SUITE_P(Backends, GlassGoldenTest,
                         ::testing::ValuesIn(AvailableBackends()),
                         [](const auto& info) {
                           return testing::BackendName(info.param);
                         });

}
}
