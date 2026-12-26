#include "lux/desktop_ui/window_sizing.h"

#include <gtest/gtest.h>

namespace lux::desktop_ui {
namespace {

constexpr double kWide = 16.0 / 9.0;
constexpr double kClassic = 4.0 / 3.0;
constexpr double kPortrait = 9.0 / 16.0;

WindowExtentLimits Screen(int width, int height) {
  return {.minimum = {}, .maximum = {.width = width, .height = height}};
}

void ExpectRatioWithinAPixel(const WindowExtent& extent, double ratio) {
  EXPECT_NEAR(extent.width / ratio, extent.height, 1.0)
      << extent.width << "x" << extent.height;
}

TEST(WindowSizingTest, ANewWindowFitsTheRatioInsideTheRequestedBox) {
  EXPECT_EQ(ExtentWithin({.width = 1280, .height = 720}, kWide, {}),
            (WindowExtent{.width = 1280, .height = 720}));
  EXPECT_EQ(ExtentWithin({.width = 1280, .height = 720}, kClassic, {}),
            (WindowExtent{.width = 960, .height = 720}));
  EXPECT_EQ(ExtentWithin({.width = 600, .height = 900}, kWide, {}),
            (WindowExtent{.width = 600, .height = 338}));
  EXPECT_EQ(ExtentWithin({.width = 1280, .height = 720}, kPortrait, {}),
            (WindowExtent{.width = 405, .height = 720}));
}

TEST(WindowSizingTest, ANewRatioKeepsTheWindowArea) {
  const WindowExtent classic =
      ExtentKeepingArea({.width = 1280, .height = 720}, kClassic, {});
  EXPECT_EQ(classic, (WindowExtent{.width = 1109, .height = 831}));
  const WindowExtent back = ExtentKeepingArea(classic, kWide, {});
  EXPECT_NEAR(back.width, 1280, 1);
  EXPECT_NEAR(back.height, 720, 1);
}

TEST(WindowSizingTest, AResizedWindowStaysOnTheScreen) {
  const WindowExtent tall = ExtentKeepingArea({.width = 1280, .height = 720},
                                              kPortrait, Screen(1440, 800));
  EXPECT_EQ(tall, (WindowExtent{.width = 450, .height = 800}));
  const WindowExtent wide = ExtentKeepingArea({.width = 1280, .height = 720},
                                              21.0 / 9.0, Screen(1280, 800));
  EXPECT_EQ(wide.width, 1280);
  ExpectRatioWithinAPixel(wide, 21.0 / 9.0);
}

TEST(WindowSizingTest, AResizedWindowIsNotShrunkBelowItsMinimum) {
  const WindowExtentLimits limits{.minimum = {.width = 640, .height = 480},
                                  .maximum = {.width = 2000, .height = 1200}};
  const WindowExtent wide =
      ExtentWithin({.width = 640, .height = 480}, kWide, limits);
  EXPECT_EQ(wide, (WindowExtent{.width = 853, .height = 480}));
  const WindowExtent tall =
      ExtentKeepingArea({.width = 640, .height = 480}, kPortrait, limits);
  EXPECT_EQ(tall, (WindowExtent{.width = 640, .height = 1138}));
}

TEST(WindowSizingTest, TheMinimumAndTheScreenOutrankAnExtremeRatio) {
  const WindowExtent sliver = ExtentKeepingArea({.width = 1280, .height = 720},
                                                10000.0, Screen(1440, 800));
  EXPECT_EQ(sliver, (WindowExtent{.width = 1440, .height = 1}));
  const WindowExtentLimits limits{.minimum = {.width = 320, .height = 240},
                                  .maximum = {.width = 1440, .height = 800}};
  EXPECT_EQ(ExtentKeepingArea({.width = 1280, .height = 720}, 10000.0, limits),
            (WindowExtent{.width = 1440, .height = 240}));
}

TEST(WindowSizingTest, AnUnusableSizeOrRatioIsLeftAlone) {
  const WindowExtent empty{.width = 0, .height = 720};
  EXPECT_EQ(ExtentWithin(empty, kWide, {}), empty);
  EXPECT_EQ(ExtentKeepingArea(empty, kWide, {}), empty);
  const WindowExtent window{.width = 1280, .height = 720};
  EXPECT_EQ(ExtentKeepingArea(window, 0.0, {}), window);
}

TEST(WindowSizingTest, TheSpaceRightOfAndBelowTheWindowBoundsItsGrowth) {
  EXPECT_EQ(ExtentOnScreen(1440, 100, 0, 640), 1340);
  EXPECT_EQ(ExtentOnScreen(1440, 100, 10, 640), 1330);
  EXPECT_EQ(ExtentOnScreen(1440, 1200, 0, 640), 640);
}

}
}
