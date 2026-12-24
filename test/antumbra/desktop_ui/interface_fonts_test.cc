#include "lux/desktop_ui/interface_fonts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"

namespace lux::desktop_ui {
namespace {

constexpr std::string_view kArabic = "مرحبا";

std::shared_ptr<const std::vector<std::uint8_t>> Fixture(
    const std::string& name) {
  std::ifstream stream(std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return std::make_shared<const std::vector<std::uint8_t>>(
      std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

std::shared_ptr<const std::vector<std::uint8_t>> Embedded() {
  const std::span<const std::uint8_t> bytes = EmbeddedFontData();
  return std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(),
                                                           bytes.end());
}

std::unique_ptr<TextShaper> Inter(bool tabular) {
  return *TextShaper::Create(EmbeddedFontData(), 0,
                             TextShaperOptions{.tabular_numbers = tabular});
}

std::set<float> ClockWidths(const TextShaper& shaper,
                            const std::vector<std::string>& texts) {
  std::set<float> widths;
  for (const std::string& text : texts) {
    widths.insert(shaper.ShapeClock(text).advance);
  }
  return widths;
}

const std::vector<std::string> kShortClocks = {"0:00", "1:11", "4:44",
                                               "7:07", "8:08", "9:59"};
const std::vector<std::string> kLongClocks = {"10:00", "11:11", "27:48",
                                              "45:06", "59:59"};

TEST(TimecodeCellTest, AFontWithTabularFiguresKeepsOneWidth) {
  const auto shaper = Inter(true);
  EXPECT_EQ(ClockWidths(*shaper, kShortClocks).size(), 1U);
  EXPECT_EQ(ClockWidths(*shaper, kLongClocks).size(), 1U);
  EXPECT_GT(*ClockWidths(*shaper, kLongClocks).begin(),
            *ClockWidths(*shaper, kShortClocks).begin());
}

TEST(TimecodeCellTest, AFontWithoutTabularFiguresKeepsOneWidthInCells) {
  const auto shaper = Inter(false);
  std::set<float> digit_advances;
  for (const char digit : std::string("0123456789")) {
    digit_advances.insert(
        shaper->Shape(std::string(1, digit), TextDirection::kLeftToRight)
            .advance);
  }
  ASSERT_GT(digit_advances.size(), 1U);
  EXPECT_FLOAT_EQ(shaper->DigitCell(), *digit_advances.rbegin());
  EXPECT_EQ(ClockWidths(*shaper, kShortClocks).size(), 1U);
  EXPECT_EQ(ClockWidths(*shaper, kLongClocks).size(), 1U);
}

TEST(TimecodeCellTest, EveryDigitIsCentredInItsCell) {
  const auto shaper = Inter(false);
  const ShapedText clock = shaper->ShapeClock("1");
  const ShapedText plain = shaper->Shape("1", TextDirection::kLeftToRight);
  ASSERT_EQ(clock.glyphs.size(), 1U);
  EXPECT_FLOAT_EQ(clock.glyphs.front().x_advance, shaper->DigitCell());
  EXPECT_FLOAT_EQ(clock.glyphs.front().x_offset,
                  (shaper->DigitCell() - plain.advance) / 2);
}

TEST(TimecodeCellTest, TextThatIsNotADigitKeepsItsAdvance) {
  const auto shaper = Inter(false);
  const ShapedText clock = shaper->ShapeClock("0:00 / 1:05");
  const ShapedText separators =
      shaper->Shape(" / ", TextDirection::kLeftToRight);
  const ShapedText colon = shaper->Shape(":", TextDirection::kLeftToRight);
  EXPECT_FLOAT_EQ(clock.advance, (6 * shaper->DigitCell()) +
                                     separators.advance + (2 * colon.advance));
}

TEST(TimecodeCellTest, DigitsMissingFromTheFontTakeTheFallbackCell) {
  const auto bytes = Fixture("noto_sans_arabic_subset.ttf");
  auto arabic = TextShaper::Create(*bytes);
  ASSERT_TRUE(arabic.ok());
  EXPECT_FLOAT_EQ((*arabic)->DigitCell(), 0.0F);
  const std::shared_ptr<TextShaper> inter = Inter(false);
  (*arabic)->SetFallback(inter, kSystemFaceId);
  const ShapedText clock = (*arabic)->ShapeClock("0:00");
  EXPECT_GT(clock.advance, 0.0F);
  EXPECT_EQ(ClockWidths(**arabic, kShortClocks).size(), 1U);
}

TEST(InterfaceFontsTest, WithoutAnInheritedFontTheSystemFontIsThePrimary) {
  const absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(nullptr, nullptr);
  ASSERT_TRUE(fonts.ok());
  EXPECT_EQ(fonts->face, fonts->system_face);
  const ShapedText shaped =
      fonts->shaper->Shape("Play", TextDirection::kLeftToRight);
  ASSERT_EQ(shaped.glyphs.size(), 4U);
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    EXPECT_EQ(glyph.face_id, 0U);
  }
}

TEST(InterfaceFontsTest, AMissingScriptFallsThroughToTheSystemFont) {
  const absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(Embedded(), Fixture("noto_sans_arabic_subset.ttf"));
  ASSERT_TRUE(fonts.ok());
  EXPECT_NE(fonts->face, fonts->system_face);
  const ShapedText arabic =
      fonts->shaper->Shape(kArabic, TextDirection::kRightToLeft);
  ASSERT_FALSE(arabic.glyphs.empty());
  for (const ShapedGlyph& glyph : arabic.glyphs) {
    EXPECT_NE(glyph.glyph, 0U);
    EXPECT_EQ(glyph.face_id, kSystemFaceId);
  }
  const ShapedText mixed = fonts->shaper->Shape(
      std::string("Play ") + std::string(kArabic), TextDirection::kAuto);
  const bool primary = std::ranges::any_of(
      mixed.glyphs,
      [](const ShapedGlyph& glyph) { return glyph.face_id == 0; });
  const bool system = std::ranges::any_of(
      mixed.glyphs,
      [](const ShapedGlyph& glyph) { return glyph.face_id == kSystemFaceId; });
  EXPECT_TRUE(primary);
  EXPECT_TRUE(system);
  EXPECT_TRUE(std::ranges::none_of(
      mixed.glyphs, [](const ShapedGlyph& glyph) { return glyph.glyph == 0; }));
}

TEST(InterfaceFontsTest, AnUnreadableFontIsRejected) {
  const auto garbage = std::make_shared<const std::vector<std::uint8_t>>(
      std::vector<std::uint8_t>{1, 2, 3, 4});
  EXPECT_FALSE(BuildInterfaceFonts(garbage, nullptr).ok());
  EXPECT_FALSE(BuildInterfaceFonts(nullptr, garbage).ok());
}

TEST(InterfaceFontsTest, TheFacesOutliveTheCallersCopyOfTheBytes) {
  absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(Embedded(), Fixture("noto_sans_arabic_subset.ttf"));
  ASSERT_TRUE(fonts.ok());
  const ShapedText shaped =
      fonts->shaper->Shape("Play", TextDirection::kLeftToRight);
  EXPECT_TRUE(
      fonts->face->Rasterise(shaped.glyphs.front().glyph, 16.0F).has_value());
}

TEST(InterfaceFontsTest, TheOverlayDrawsAGlyphOfTheSystemFace) {
  const absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(Embedded(), Fixture("noto_sans_arabic_subset.ttf"));
  ASSERT_TRUE(fonts.ok());
  auto builder = *UiOverlayBuilder::Create(fonts->face, 256);
  builder->SetInterfaceFaces(fonts->face, fonts->system_face);
  const ShapedText arabic =
      fonts->shaper->Shape(kArabic, TextDirection::kRightToLeft);
  ASSERT_FALSE(arabic.glyphs.empty());
  DrawList list;
  list.DrawGlyph(arabic.glyphs.front().glyph, Point{10.0F, 40.0F}, 24.0F,
                 Rgba{1.0F, 1.0F, 1.0F, 1.0F}, kSystemFaceId);
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(penumbra::desktop::OverlayTargetInfo{
      .pixels = penumbra::desktop::PixelSize{.width = 200, .height = 100},
      .pixel_density = 1.0F});
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(frame->vertices.size(), 6U);
  EXPECT_EQ(builder->AtlasGlyphCount(), 1U);
}

TEST(InterfaceFontsTest, AGlyphOfTheSystemFaceIsSkippedUntilOneIsSet) {
  auto builder = *UiOverlayBuilder::Create(
      std::shared_ptr<const FontFace>(*FontFace::Create(EmbeddedFontData())),
      256);
  DrawList list;
  list.DrawGlyph(5, Point{10.0F, 40.0F}, 24.0F, Rgba{1.0F, 1.0F, 1.0F, 1.0F},
                 kSystemFaceId);
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(penumbra::desktop::OverlayTargetInfo{
      .pixels = penumbra::desktop::PixelSize{.width = 200, .height = 100},
      .pixel_density = 1.0F});
  ASSERT_TRUE(frame.ok());
  EXPECT_TRUE(frame->vertices.empty());
}

}
}
