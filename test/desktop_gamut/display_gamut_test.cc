#include "penumbra/desktop/video/display_gamut.h"

#include <gtest/gtest.h>

#include <limits>

#include "penumbra/desktop/video/overlay_frame.h"

#ifdef _WIN32
#include <dxgi1_6.h>
#include <winuser.h>

#include "penumbra/desktop/video/display_gamut_windows.h"
#endif

namespace penumbra::desktop {
namespace {

constexpr DisplayPrimaries kSrgb = {.red = {.x = 0.640, .y = 0.330},
                                    .green = {.x = 0.300, .y = 0.600},
                                    .blue = {.x = 0.150, .y = 0.060}};
constexpr DisplayPrimaries kDisplayP3 = {.red = {.x = 0.680, .y = 0.320},
                                         .green = {.x = 0.265, .y = 0.690},
                                         .blue = {.x = 0.150, .y = 0.060}};
constexpr DisplayPrimaries kRec2020 = {.red = {.x = 0.708, .y = 0.292},
                                       .green = {.x = 0.170, .y = 0.797},
                                       .blue = {.x = 0.131, .y = 0.046}};

TEST(DisplayGamutTest, ClassifiesThePrimariesOfEachGamut) {
  EXPECT_EQ(ClassifyDisplayPrimaries(kSrgb), OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries(kDisplayP3), OverlayGamut::kDisplayP3);
  EXPECT_EQ(ClassifyDisplayPrimaries(kRec2020), OverlayGamut::kRec2020);
}

TEST(DisplayGamutTest, GivesADisplayBetweenTwoGamutsTheNarrowerOne) {
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = 0.660, .y = 0.325},
                                      .green = {.x = 0.2825, .y = 0.645},
                                      .blue = {.x = 0.150, .y = 0.060}}),
            OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = 0.694, .y = 0.306},
                                      .green = {.x = 0.2175, .y = 0.7435},
                                      .blue = {.x = 0.1405, .y = 0.053}}),
            OverlayGamut::kDisplayP3);
}

TEST(DisplayGamutTest, CountsOnlyTheCoverageInsideTheTargetGamut) {
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = 0.640, .y = 0.330},
                                      .green = {.x = 0.210, .y = 0.710},
                                      .blue = {.x = 0.150, .y = 0.060}}),
            OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = 0.674, .y = 0.316},
                                      .green = {.x = 0.270, .y = 0.670},
                                      .blue = {.x = 0.150, .y = 0.070}}),
            OverlayGamut::kDisplayP3);
}

TEST(DisplayGamutTest, IgnoresTheOrderOfThePrimaries) {
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = kDisplayP3.blue,
                                      .green = kDisplayP3.green,
                                      .blue = kDisplayP3.red}),
            OverlayGamut::kDisplayP3);
}

TEST(DisplayGamutTest, AcceptsFloatRoundedPrimariesOnTheChromaticityBoundary) {
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = static_cast<double>(0.683F),
                                              .y = static_cast<double>(0.317F)},
                                      .green = kDisplayP3.green,
                                      .blue = kDisplayP3.blue}),
            OverlayGamut::kDisplayP3);
}

TEST(DisplayGamutTest, TreatsUnusablePrimariesAsSrgb) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  EXPECT_EQ(ClassifyDisplayPrimaries({}), OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = kNan, .y = 0.292},
                                      .green = kRec2020.green,
                                      .blue = kRec2020.blue}),
            OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = kRec2020.red,
                                      .green = {.x = 0.170, .y = kInfinity},
                                      .blue = kRec2020.blue}),
            OverlayGamut::kSrgb);
  EXPECT_EQ(ClassifyDisplayPrimaries({.red = {.x = 2.0, .y = 0.0},
                                      .green = {.x = 0.0, .y = 2.0},
                                      .blue = {.x = -1.0, .y = -1.0}}),
            OverlayGamut::kSrgb);
}

#ifdef _WIN32
TEST(DisplayGamutTest, ReadsThePrimariesOfAnOutputDescription) {
  DXGI_OUTPUT_DESC1 output{};
  output.RedPrimary[0] = 0.683F;
  output.RedPrimary[1] = 0.317F;
  output.GreenPrimary[0] = 0.265F;
  output.GreenPrimary[1] = 0.690F;
  output.BluePrimary[0] = 0.150F;
  output.BluePrimary[1] = 0.060F;

  const DisplayPrimaries primaries = PrimariesOfOutput(output);

  EXPECT_FLOAT_EQ(static_cast<float>(primaries.red.x), 0.683F);
  EXPECT_FLOAT_EQ(static_cast<float>(primaries.green.y), 0.690F);
  EXPECT_FLOAT_EQ(static_cast<float>(primaries.blue.x), 0.150F);
  EXPECT_EQ(ClassifyDisplayPrimaries(primaries), OverlayGamut::kDisplayP3);
}

TEST(DisplayGamutTest, AnswersSrgbWithoutAWindow) {
  EXPECT_EQ(ReadWindowsDisplayGamut(nullptr), OverlayGamut::kSrgb);
}

TEST(DisplayGamutTest, QueriesTheOutputOfAWindow) {
  const OverlayGamut gamut = ReadWindowsDisplayGamut(GetDesktopWindow());

  EXPECT_LE(gamut, OverlayGamut::kRec2020);
}
#endif

}
}
