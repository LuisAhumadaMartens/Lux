#include "lux/desktop_ui/system_fallback.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fake_system_fonts.h"
#include "gtest/gtest.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/text_shaper.h"
#ifdef __APPLE__
#include "penumbra/desktop/system_fonts.h"
#endif
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"

namespace lux::desktop_ui {
namespace {

using testing::FakeSystemFonts;
using testing::FixtureSystemFont;

penumbra::SystemFont Japanese() {
  return FixtureSystemFont(
      std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/noto_sans_jp_subset.ttf",
      "NotoSansJP-Regular");
}

penumbra::SystemFont Arabic() {
  return FixtureSystemFont(
      std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/noto_sans_arabic_subset.ttf",
      "NotoSansArabic-Regular");
}

struct Chain {
  std::shared_ptr<FakeSystemFonts> provider;
  std::shared_ptr<const SystemFallback> fallback;
  InterfaceFonts fonts;

  [[nodiscard]] ShapedText Shape(
      std::string_view text,
      TextDirection direction = TextDirection::kLeftToRight,
      std::string_view language = {}) const {
    return fonts.shaper->Shape(text, direction, language);
  }
};

Chain MakeChain(std::vector<penumbra::SystemFont> fonts) {
  Chain chain;
  chain.provider = std::make_shared<FakeSystemFonts>(std::move(fonts));
  chain.fallback = std::make_shared<const SystemFallback>(chain.provider);
  chain.fonts = *BuildInterfaceFonts(nullptr, nullptr, chain.fallback);
  return chain;
}

bool FromFallback(const ShapedGlyph& glyph) {
  return glyph.face_id >= kFirstFallbackFaceId &&
         glyph.face_id != kSystemFaceId;
}

TEST(SystemFallbackTest, AMissingScriptIsShapedByAProviderFace) {
  const Chain chain = MakeChain({Japanese()});
  const ShapedText shaped = chain.Shape("日本語");
  ASSERT_EQ(shaped.glyphs.size(), 3U);
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    EXPECT_NE(glyph.glyph, 0U);
    ASSERT_TRUE(FromFallback(glyph));
    const FontFace* face = chain.fallback->Find(glyph.face_id);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->Rasterise(glyph.glyph, 16.0F).has_value());
  }
  EXPECT_EQ(shaped.glyphs[1].cluster, 3U);
  EXPECT_EQ(shaped.glyphs[2].cluster, 6U);
  EXPECT_GT(shaped.advance, 2.0F);
}

TEST(SystemFallbackTest, TextTheBundledFontCoversNeverAsksThePlatform) {
  const Chain chain = MakeChain({Japanese()});
  const ShapedText shaped = chain.Shape("Play Привет 0:00");
  EXPECT_TRUE(std::ranges::none_of(shaped.glyphs, FromFallback));
  EXPECT_TRUE(chain.provider->Requests().empty());
}

TEST(SystemFallbackTest, ALoadedFaceServesLaterCharactersWithoutAQuery) {
  const Chain chain = MakeChain({Japanese()});
  EXPECT_TRUE(std::ranges::all_of(chain.Shape("日本").glyphs, FromFallback));
  EXPECT_TRUE(std::ranges::all_of(chain.Shape("映像日").glyphs, FromFallback));
  ASSERT_EQ(chain.provider->Requests().size(), 1U);
  EXPECT_EQ(chain.provider->Requests().front().code_point, U'日');
}

TEST(SystemFallbackTest, AMissingCharacterIsAskedForOnce) {
  const Chain chain = MakeChain({});
  for (int round = 0; round < 3; ++round) {
    const ShapedText shaped = chain.Shape("日日");
    ASSERT_EQ(shaped.glyphs.size(), 2U);
    EXPECT_EQ(shaped.glyphs.front().glyph, 0U);
    EXPECT_EQ(shaped.glyphs.front().face_id, 0U);
  }
  EXPECT_EQ(chain.provider->Requests().size(), 1U);
}

TEST(SystemFallbackTest, QueriesAreBoundedForHostileText) {
  const Chain chain = MakeChain({});
  constexpr char32_t kFirstIdeograph = 0x4E00;
  constexpr int kCharacters = 1500;
  std::string text;
  for (int index = 0; index < kCharacters; ++index) {
    const char32_t code_point = kFirstIdeograph + static_cast<char32_t>(index);
    text += static_cast<char>(0xE0 | (code_point >> 12));
    text += static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
    text += static_cast<char>(0x80 | (code_point & 0x3F));
  }
  EXPECT_EQ(chain.Shape(text).glyphs.size(),
            static_cast<std::size_t>(kCharacters));
  EXPECT_EQ(chain.provider->Requests().size(), 1024U);
}

TEST(SystemFallbackTest, EachScriptTakesTheFirstCandidateThatCoversIt) {
  const Chain chain = MakeChain({Arabic(), Japanese()});
  const ShapedText shaped = chain.Shape("日 and مرحبا");
  std::size_t japanese = 0;
  std::size_t arabic = 0;
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    EXPECT_NE(glyph.glyph, 0U);
    if (!FromFallback(glyph)) {
      continue;
    }
    (glyph.cluster == 0 ? japanese : arabic) = glyph.face_id;
  }
  EXPECT_NE(japanese, 0U);
  EXPECT_NE(arabic, 0U);
  EXPECT_NE(japanese, arabic);
}

TEST(SystemFallbackTest, AdjacentScriptsKeepTheirTextOrderInBothDirections) {
  const Chain chain = MakeChain({Japanese(), Arabic()});
  const ShapedText forward = chain.Shape("日ب", TextDirection::kAuto);
  ASSERT_GT(forward.glyphs.size(), 1U);
  EXPECT_EQ(forward.glyphs.front().cluster, 0U);
  EXPECT_EQ(forward.glyphs.back().cluster, 3U);
  EXPECT_NE(forward.glyphs.front().face_id, forward.glyphs.back().face_id);
  const ShapedText backward = chain.Shape("日ب", TextDirection::kRightToLeft);
  ASSERT_EQ(backward.glyphs.size(), forward.glyphs.size());
  EXPECT_EQ(backward.glyphs.front().cluster, 3U);
  EXPECT_EQ(backward.glyphs.back().cluster, 0U);
}

TEST(SystemFallbackTest, ArabicFromTheProviderJoinsInVisualOrder) {
  const Chain chain = MakeChain({Arabic()});
  const ShapedText shaped = chain.Shape("مرحبا", TextDirection::kRightToLeft);
  ASSERT_GT(shaped.glyphs.size(), 1U);
  EXPECT_TRUE(std::ranges::all_of(shaped.glyphs, FromFallback));
  EXPECT_TRUE(std::ranges::is_sorted(shaped.glyphs, std::ranges::greater{},
                                     &ShapedGlyph::cluster));
  EXPECT_EQ(shaped.direction, TextDirection::kRightToLeft);
}

TEST(SystemFallbackTest, UprightVerticalTextAdvancesDownTheColumn) {
  const Chain chain = MakeChain({Japanese()});
  const ShapedText shaped = chain.Shape("日本、", TextDirection::kTopToBottom);
  ASSERT_EQ(shaped.glyphs.size(), 3U);
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    EXPECT_TRUE(FromFallback(glyph));
    EXPECT_GT(glyph.y_advance, 0.0F);
    EXPECT_FLOAT_EQ(glyph.x_advance, 0.0F);
  }
  EXPECT_NE(shaped.glyphs.back().glyph, chain.Shape("、").glyphs.front().glyph);
}

TEST(SystemFallbackTest, TheCueLanguageReachesThePlatform) {
  const Chain chain = MakeChain({});
  static_cast<void>(chain.Shape("漢", TextDirection::kLeftToRight, "zh-Hant"));
  ASSERT_EQ(chain.provider->Requests().size(), 1U);
  EXPECT_EQ(chain.provider->Requests().front().language, "zh-Hant");
}

TEST(SystemFallbackTest, KanaOrHangulNameTheLanguageOfUntaggedText) {
  const Chain japanese = MakeChain({});
  static_cast<void>(japanese.Shape("漢字の"));
  ASSERT_FALSE(japanese.provider->Requests().empty());
  EXPECT_EQ(japanese.provider->Requests().front().language, "ja");
  const Chain korean = MakeChain({});
  static_cast<void>(korean.Shape("漢한"));
  ASSERT_FALSE(korean.provider->Requests().empty());
  EXPECT_EQ(korean.provider->Requests().front().language, "ko");
}

TEST(SystemFallbackTest, TheWholeTextNamesTheLanguageOfEachMissingPiece) {
  const Chain chain = MakeChain({});
  static_cast<void>(chain.Shape("第2話の"));
  ASSERT_GT(chain.provider->Requests().size(), 1U);
  for (const FakeSystemFonts::Request& request : chain.provider->Requests()) {
    EXPECT_EQ(request.language, "ja");
  }
}

TEST(SystemFallbackTest, AVariationSelectorStaysWithItsBaseFace) {
  const Chain chain = MakeChain({Japanese()});
  const ShapedText shaped = chain.Shape("日\uFE00本");
  EXPECT_TRUE(std::ranges::all_of(shaped.glyphs, [](const ShapedGlyph& glyph) {
    return FromFallback(glyph) && glyph.glyph != 0;
  }));
  EXPECT_EQ(chain.provider->Requests().size(), 1U);
}

TEST(SystemFallbackTest, UnreadableAndWronglyNamedCandidatesAreSkipped) {
  penumbra::SystemFont broken{
      .data = penumbra::SharedBytes::Adopt({1, 2, 3, 4}),
      .face_index = 0,
      .postscript_name = {}};
  penumbra::SystemFont renamed = Japanese();
  renamed.postscript_name = "SomeOtherFace";
  const Chain chain =
      MakeChain({std::move(broken), std::move(renamed), Japanese()});
  const ShapedText shaped = chain.Shape("日");
  ASSERT_EQ(shaped.glyphs.size(), 1U);
  EXPECT_TRUE(FromFallback(shaped.glyphs.front()));
}

TEST(SystemFallbackTest, ACollectionFaceIsChosenByItsIndex) {
  for (const std::uint32_t face_index : {0U, 1U}) {
    penumbra::SystemFont font = FixtureSystemFont(LUX_UI_FONT_COLLECTION, {});
    font.face_index = face_index;
    const Chain chain = MakeChain({std::move(font)});
    const ShapedText shaped = chain.Shape("ب", TextDirection::kRightToLeft);
    ASSERT_EQ(shaped.glyphs.size(), 1U);
    EXPECT_NE(shaped.glyphs.front().glyph, 0U);
    EXPECT_TRUE(FromFallback(shaped.glyphs.front()));
  }
}

#ifdef __APPLE__
TEST(SystemFallbackTest, ThePlatformDrawsChineseJapaneseAndKorean) {
  const auto fallback = std::make_shared<const SystemFallback>(
      penumbra::desktop::CreateSystemFontProvider());
  const auto fonts = BuildInterfaceFonts(nullptr, nullptr, fallback);
  ASSERT_TRUE(fonts.ok());
  const std::vector<std::pair<std::string_view, std::string_view>> samples{
      {"ja", "日本語のかな"},
      {"ko", "한국어"},
      {"zh-Hans", "汉语简体"},
      {"zh-Hant", "漢語繁體"}};
  for (const auto& [language, text] : samples) {
    const ShapedText shaped =
        fonts->shaper->Shape(text, TextDirection::kLeftToRight, language);
    ASSERT_FALSE(shaped.glyphs.empty()) << language;
    for (const ShapedGlyph& glyph : shaped.glyphs) {
      EXPECT_NE(glyph.glyph, 0U) << language;
      const FontFace* face = fallback->Find(glyph.face_id);
      ASSERT_NE(face, nullptr) << language;
      const auto bitmap = face->Rasterise(glyph.glyph, 32.0F);
      ASSERT_TRUE(bitmap.has_value()) << language;
      EXPECT_GT(bitmap->width, 0) << language;
    }
  }
}

TEST(SystemFallbackTest, ThePlatformDrawsEveryGenericFamily) {
  const auto fallback = std::make_shared<const SystemFallback>(
      penumbra::desktop::CreateSystemFontProvider());
  const auto fonts = BuildInterfaceFonts(nullptr, nullptr, fallback);
  ASSERT_TRUE(fonts.ok());
  for (const penumbra::GenericFontFamily family :
       {penumbra::GenericFontFamily::kMonospace,
        penumbra::GenericFontFamily::kSerif,
        penumbra::GenericFontFamily::kSansSerif}) {
    const auto shaped = fallback->ShapeGeneric(
        family, "Caption", TextDirection::kLeftToRight, {}, *fonts->shaper);
    ASSERT_TRUE(shaped.has_value());
    for (const ShapedGlyph& glyph : shaped->glyphs) {
      const FontFace* face = fallback->Find(glyph.face_id);
      ASSERT_NE(face, nullptr);
      const auto bitmap = face->Rasterise(glyph.glyph, 32.0F);
      ASSERT_TRUE(bitmap.has_value());
      EXPECT_GT(bitmap->width, 0);
    }
  }
}
#endif

TEST(SystemFallbackTest, AnInheritedFontFallsThroughToTheProvider) {
  const auto provider = std::make_shared<FakeSystemFonts>(
      std::vector<penumbra::SystemFont>{Japanese()});
  const auto embedded = std::make_shared<const std::vector<std::uint8_t>>(
      EmbeddedFontData().begin(), EmbeddedFontData().end());
  const auto fonts = BuildInterfaceFonts(
      embedded, nullptr, std::make_shared<const SystemFallback>(provider));
  ASSERT_TRUE(fonts.ok());
  const ShapedText shaped =
      fonts->shaper->Shape("A日", TextDirection::kLeftToRight);
  ASSERT_EQ(shaped.glyphs.size(), 2U);
  EXPECT_EQ(shaped.glyphs[0].face_id, 0U);
  EXPECT_TRUE(FromFallback(shaped.glyphs[1]));
}

TEST(SystemFallbackTest, TheOverlayDrawsProviderGlyphsAndSkipsStaleOnes) {
  const Chain chain = MakeChain({Japanese()});
  auto builder = *UiOverlayBuilder::Create(chain.fonts.face, 256);
  builder->SetInterfaceFaces(chain.fonts.face, chain.fonts.system_face,
                             chain.fallback);
  const ShapedText shaped = chain.Shape("日");
  ASSERT_EQ(shaped.glyphs.size(), 1U);
  const penumbra::desktop::OverlayTargetInfo target{
      .pixels = penumbra::desktop::PixelSize{.width = 200, .height = 100},
      .pixel_density = 1.0F};
  DrawList list;
  list.DrawGlyph(shaped.glyphs.front().glyph, Point{10.0F, 40.0F}, 24.0F,
                 Rgba{1.0F, 1.0F, 1.0F, 1.0F}, shaped.glyphs.front().face_id);
  list.DrawGlyph(1, Point{40.0F, 40.0F}, 24.0F, Rgba{1.0F, 1.0F, 1.0F, 1.0F},
                 shaped.glyphs.front().face_id + 1);
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(target);
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(frame->vertices.size(), 6U);
  EXPECT_EQ(builder->AtlasGlyphCount(), 1U);
}

penumbra::SystemFont Monospace() {
  return FixtureSystemFont(
      std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/noto_sans_mono_subset.ttf",
      "NotoSansMono-Regular");
}

TEST(CssGenericFamilyTest, ReadsTheFirstUnquotedGenericKeyword) {
  using penumbra::GenericFontFamily;
  EXPECT_EQ(CssGenericFamily("monospace"), GenericFontFamily::kMonospace);
  EXPECT_EQ(CssGenericFamily("serif"), GenericFontFamily::kSerif);
  EXPECT_EQ(CssGenericFamily("Sans-Serif"), GenericFontFamily::kSansSerif);
  EXPECT_EQ(CssGenericFamily(
                R"("Courier New", "Liberation Mono", "Courier", monospace)"),
            GenericFontFamily::kMonospace);
  EXPECT_EQ(CssGenericFamily(R"("a, serif", sans-serif)"),
            GenericFontFamily::kSansSerif);
  EXPECT_EQ(CssGenericFamily(R"('a, serif', monospace, serif)"),
            GenericFontFamily::kMonospace);
}

TEST(CssGenericFamilyTest, IgnoresNamesAndMalformedLists) {
  EXPECT_FALSE(CssGenericFamily("").has_value());
  EXPECT_FALSE(CssGenericFamily("Arial").has_value());
  EXPECT_FALSE(CssGenericFamily(R"("monospace")").has_value());
  EXPECT_FALSE(CssGenericFamily(R"("unterminated, serif)").has_value());
  EXPECT_FALSE(CssGenericFamily(R"("escaped\", serif")").has_value());
  EXPECT_FALSE(CssGenericFamily(R"("trailing\)").has_value());
}

struct GenericChain {
  std::shared_ptr<FakeSystemFonts> provider;
  std::shared_ptr<const SystemFallback> fallback;
  InterfaceFonts bundled;

  [[nodiscard]] std::optional<ShapedText> Shape(
      std::string_view text,
      penumbra::GenericFontFamily family =
          penumbra::GenericFontFamily::kMonospace) const {
    return fallback->ShapeGeneric(family, text, TextDirection::kLeftToRight, {},
                                  *bundled.shaper);
  }
};

GenericChain MakeGenericChain(FakeSystemFonts::GenericFonts generics) {
  GenericChain chain;
  chain.provider = std::make_shared<FakeSystemFonts>(
      std::vector<penumbra::SystemFont>{}, std::move(generics));
  chain.fallback = std::make_shared<const SystemFallback>(chain.provider);
  chain.bundled = *BuildInterfaceFonts(nullptr, nullptr, chain.fallback);
  return chain;
}

TEST(GenericFontTest, ShapesWithTheProviderFaceAndAsksOnce) {
  const GenericChain chain = MakeGenericChain(
      {{penumbra::GenericFontFamily::kMonospace, {Monospace()}}});
  const auto narrow = chain.Shape("il");
  const auto wide = chain.Shape("MW");
  ASSERT_TRUE(narrow.has_value());
  ASSERT_TRUE(wide.has_value());
  EXPECT_EQ(narrow->advance, wide->advance);
  EXPECT_NE(
      chain.bundled.shaper->Shape("il", TextDirection::kLeftToRight).advance,
      chain.bundled.shaper->Shape("MW", TextDirection::kLeftToRight).advance);
  for (const ShapedGlyph& glyph : narrow->glyphs) {
    EXPECT_GE(glyph.face_id, kFirstFallbackFaceId);
    EXPECT_NE(chain.fallback->Find(glyph.face_id), nullptr);
  }
  EXPECT_EQ(chain.provider->GenericRequests().size(), 1U);
}

TEST(GenericFontTest, UsesTheBundledFaceForAMissingCharacter) {
  const GenericChain chain = MakeGenericChain(
      {{penumbra::GenericFontFamily::kMonospace, {Monospace()}}});
  const auto shaped = chain.Shape("a\u00E9b");
  ASSERT_TRUE(shaped.has_value());
  ASSERT_EQ(shaped->glyphs.size(), 3U);
  EXPECT_GE(shaped->glyphs.at(0).face_id, kFirstFallbackFaceId);
  EXPECT_EQ(shaped->glyphs.at(1).face_id, 0U);
  EXPECT_NE(shaped->glyphs.at(1).glyph, 0U);
  EXPECT_EQ(shaped->glyphs.at(1).cluster, 1U);
  EXPECT_GE(shaped->glyphs.at(2).face_id, kFirstFallbackFaceId);
}

TEST(GenericFontTest, ReportsNoShapingWithoutAUsableFace) {
  const GenericChain chain = MakeGenericChain(
      {{penumbra::GenericFontFamily::kSerif,
        {{.data = penumbra::SharedBytes::Copy(std::vector<std::uint8_t>{1, 2}),
          .face_index = 0,
          .postscript_name = "Broken"}}}});
  EXPECT_FALSE(chain.Shape("a").has_value());
  EXPECT_FALSE(chain.Shape("a").has_value());
  EXPECT_FALSE(
      chain.Shape("a", penumbra::GenericFontFamily::kSerif).has_value());
  EXPECT_EQ(chain.provider->GenericRequests().size(), 2U);
}

TEST(GenericFontTest, SkipsAFaceThatCannotBeOpened) {
  const GenericChain chain = MakeGenericChain(
      {{penumbra::GenericFontFamily::kMonospace,
        {{.data = penumbra::SharedBytes::Copy(std::vector<std::uint8_t>{1, 2}),
          .face_index = 0,
          .postscript_name = "Broken"},
         Monospace()}}});
  EXPECT_TRUE(chain.Shape("a").has_value());
}
}
}
