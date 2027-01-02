#include "lux/desktop_ui/glyph_blur.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

#include "lux/desktop_ui/font_face.h"

namespace lux::desktop_ui {
namespace {

GlyphBitmap Dot() {
  GlyphBitmap bitmap;
  bitmap.width = 3;
  bitmap.height = 3;
  bitmap.left = 2;
  bitmap.top = 10;
  bitmap.pixels = {0, 0, 0, 0, 255, 0, 0, 0, 0};
  return bitmap;
}

int Total(const GlyphBitmap& bitmap) {
  return std::accumulate(bitmap.pixels.begin(), bitmap.pixels.end(), 0);
}

std::uint8_t At(const GlyphBitmap& bitmap, int x, int y) {
  return bitmap.pixels[(static_cast<std::size_t>(y) *
                        static_cast<std::size_t>(bitmap.width)) +
                       static_cast<std::size_t>(x)];
}

TEST(GlyphBlurTest, NoBlurKeepsTheGlyphAsItIs) {
  const GlyphBitmap blurred = BlurGlyph(Dot(), 0);
  EXPECT_EQ(blurred.width, 3);
  EXPECT_EQ(blurred.pixels, Dot().pixels);
  EXPECT_EQ(GlyphBlurReach(0), 0);
  EXPECT_EQ(GlyphBlurReach(-1), 0);
}

TEST(GlyphBlurTest, TheBlurGrowsTheGlyphByThreeSigmasOnEachSide) {
  const GlyphBitmap blurred = BlurGlyph(Dot(), 2);
  EXPECT_EQ(GlyphBlurReach(2), 6);
  EXPECT_EQ(blurred.width, 15);
  EXPECT_EQ(blurred.height, 15);
  EXPECT_EQ(blurred.left, -4);
  EXPECT_EQ(blurred.top, 16);
}

TEST(GlyphBlurTest, TheBlurSpreadsCoverageEvenlyAndKeepsItsAmount) {
  GlyphBitmap square = Dot();
  square.pixels.assign(square.pixels.size(), 255);
  EXPECT_NEAR(Total(BlurGlyph(square, 2)), Total(square), Total(square) / 20);
  const GlyphBitmap blurred = BlurGlyph(Dot(), 2);
  const int centre = blurred.width / 2;
  EXPECT_GT(At(blurred, centre, centre), At(blurred, centre + 2, centre));
  EXPECT_EQ(At(blurred, centre - 2, centre), At(blurred, centre + 2, centre));
  EXPECT_EQ(At(blurred, centre, centre - 2), At(blurred, centre, centre + 2));
  EXPECT_EQ(At(blurred, 0, 0), 0);
}

TEST(GlyphBlurTest, AHugeBlurIsLimited) {
  EXPECT_EQ(GlyphBlurReach(1000), GlyphBlurReach(kMaxGlyphBlurSigma));
}

TEST(GlyphBlurTest, ATinyBlurKeepsTheOriginalCoverage) {
  const GlyphBitmap blurred = BlurGlyph(Dot(), 1e-30F);
  EXPECT_EQ(At(blurred, blurred.width / 2, blurred.height / 2), 255);
  EXPECT_EQ(Total(blurred), 255);
}

}
}
