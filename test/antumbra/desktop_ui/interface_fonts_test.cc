#include "lux/desktop_ui/interface_fonts.h"

#include <algorithm>
#include <array>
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
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/theme_files.h"
#include "woff2_encoder.h"
#ifdef LUX_TEST_THEME_FONTS
#include "umbra/theme/bundle.h"
#include "umbra/theme/store.h"
#endif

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
  EXPECT_FALSE(BuildInterfaceFonts(garbage, nullptr, nullptr, {}).ok());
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

TEST(InterfaceFontsTest, SelectsTheRegularFaceOnceForEachFamilyInTokenOrder) {
  constexpr std::string_view kProjection =
      R"({"fonts":{"text":{"faces":[)"
      R"({"style":"italic","weight":[400,400],"data":"aXRhbGlj"},)"
      R"({"style":"normal","weight":[100,350],"data":"bGlnaHQ="},)"
      R"({"style":"normal","weight":[450,500],"data":"bWVkaXVt"})"
      R"(]}}})";
  const std::vector<std::string> families{"text", "inherit", "text", "system"};
  const auto stack = ReadThemeFontStack(kProjection, families);
  ASSERT_TRUE(stack.ok());
  ASSERT_EQ(stack->size(), 2U);
  ASSERT_NE(stack->front(), nullptr);
  EXPECT_EQ(std::string(stack->front()->begin(), stack->front()->end()),
            "medium");
  EXPECT_EQ(stack->back(), nullptr);
}

TEST(InterfaceFontsTest, OpensThePackedWoff2OfAnEmbeddedTheme) {
  const auto source = Fixture("noto_sans_arabic_subset.ttf");
  const auto packed = umbra::theme::CreateOpenTypeSanitiser()->Sanitise(
      std::string(source->begin(), source->end()),
      umbra::theme::FontMode::kPack);
  ASSERT_TRUE(packed.ok);
  const auto woff = lux::theme_tool::EncodeWoff2(packed.bytes);
  ASSERT_TRUE(woff.has_value());
  std::ifstream fixture(LUX_TEST_COMPILED_FONT_THEME, std::ios::binary);
  const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(fixture),
                                        std::istreambuf_iterator<char>()};
  auto theme = umbra::theme::ReadCompiledTheme(bytes);
  ASSERT_TRUE(theme.has_value());
  const auto section = umbra::theme::ProjectFonts(
      {.families = {{.key = "test",
                     .family = "Noto Sans Arabic",
                     .licence = "OFL-1.1",
                     .faces = {{.file = "fonts/arabic.woff2",
                                .weight_low = 400,
                                .weight_high = 400,
                                .italic = false,
                                .bytes = *woff}}}}});
  theme->fonts = section;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  auto feed = umbra::theme::OpenCompiledTheme(
      std::move(*theme), {}, umbra::theme::Palette::kSrgb, diagnostics);
  ASSERT_NE(feed, nullptr);
  const auto style = StyleOf(*feed);
  ASSERT_TRUE(style.ok());
  const auto stack = ReadThemeFontStack(
      feed->Bodies().at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kFonts)),
      style->font_families);
  ASSERT_TRUE(stack.ok());
  const auto fonts = BuildInterfaceFonts(nullptr, nullptr, nullptr, *stack);
  ASSERT_TRUE(fonts.ok());
  EXPECT_NE(fonts->face, fonts->system_face);
  const auto shaped = fonts->shaper->Shape("م", TextDirection::kRightToLeft);
  ASSERT_EQ(shaped.glyphs.size(), 1U);
  EXPECT_NE(shaped.glyphs.front().glyph, 0U);
  EXPECT_EQ(shaped.glyphs.front().face_id, 0U);
  const auto bitmap =
      fonts->face->Rasterise(shaped.glyphs.front().glyph, 24.0F);
  ASSERT_TRUE(bitmap.has_value());
  EXPECT_GT(bitmap->width, 0);
}

#ifdef LUX_TEST_THEME_FONTS
TEST(InterfaceFontsTest, DrawsTheRegisteredFaceThenTheInheritedAndSystemFaces) {
  std::ifstream fixture(LUX_TEST_THEME_FONTS, std::ios::binary);
  const std::string bundle{std::istreambuf_iterator<char>(fixture),
                           std::istreambuf_iterator<char>()};
  std::vector<umbra::theme::Diagnostic> diagnostics;
  auto files = umbra::theme::UnpackBundle(bundle, diagnostics);
  ASSERT_TRUE(files.has_value());
  const auto source = Fixture("noto_sans_hebrew_subset.ttf");
  const auto sanitiser = umbra::theme::CreateOpenTypeSanitiser();
  const auto packed =
      sanitiser->Sanitise(std::string(source->begin(), source->end()),
                          umbra::theme::FontMode::kPack);
  ASSERT_TRUE(packed.ok);
  const std::string stored = packed.bytes + "unused trailing data";
  (*files)["fonts/face.ttf"] = stored;
  const auto checked =
      sanitiser->Sanitise(stored, umbra::theme::FontMode::kRuntime);
  ASSERT_TRUE(checked.ok);
  ASSERT_NE(stored, checked.bytes);
  const auto runtime = umbra::theme::PackBundle(*files, diagnostics);
  ASSERT_TRUE(runtime.has_value());
  const auto store = umbra::theme::MakeRuntimeThemeStore({}, nullptr);
  umbra::theme::RegistrationRequest request;
  request.bundle = *runtime;
  umbra::theme::RegisteredTheme registered;
  ASSERT_TRUE(store->Register(request, registered, diagnostics));
  umbra::theme::ThemeSelection selection;
  selection.id = registered.id;
  const auto feed = store->Open(selection, diagnostics);
  ASSERT_NE(feed, nullptr);
  const auto style = StyleOf(*feed);
  ASSERT_TRUE(style.ok());
  const auto stack = ReadThemeFontStack(
      feed->Bodies().at(
          static_cast<std::size_t>(umbra::theme::ThemeSection::kFonts)),
      style->font_families);
  ASSERT_TRUE(stack.ok());
  ASSERT_EQ(stack->size(), 2U);
  ASSERT_NE(stack->front(), nullptr);
  EXPECT_EQ(std::string(stack->front()->begin(), stack->front()->end()),
            checked.bytes);
  auto fonts = BuildInterfaceFonts(Fixture("noto_sans_arabic_subset.ttf"),
                                   nullptr, nullptr, *stack);
  ASSERT_TRUE(fonts.ok());
  auto builder = *UiOverlayBuilder::Create(fonts->face, 256);
  builder->SetInterfaceFaces(fonts->face, fonts->system_face, nullptr,
                             fonts->intermediate_faces);
  DrawList list;
  const std::array<std::string_view, 3> scripts{"ש", "م", "A"};
  const std::array<std::size_t, 3> face_ids{0U, kSystemFaceId - 1U,
                                            kSystemFaceId};
  for (std::size_t i = 0; i < scripts.size(); ++i) {
    const ShapedText shaped =
        fonts->shaper->Shape(scripts.at(i), TextDirection::kAuto);
    ASSERT_EQ(shaped.glyphs.size(), 1U);
    const auto& glyph = shaped.glyphs.front();
    ASSERT_NE(glyph.glyph, 0U);
    EXPECT_EQ(glyph.face_id, face_ids.at(i));
    list.DrawGlyph(glyph.glyph, Point{10.0F, 40.0F}, 24.0F,
                   Rgba{1.0F, 1.0F, 1.0F, 1.0F}, glyph.face_id);
  }
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(penumbra::desktop::OverlayTargetInfo{
      .pixels = penumbra::desktop::PixelSize{.width = 200, .height = 100},
      .pixel_density = 1.0F});
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(frame->vertices.size(), 18U);
  EXPECT_EQ(builder->AtlasGlyphCount(), 3U);
}
#endif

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
