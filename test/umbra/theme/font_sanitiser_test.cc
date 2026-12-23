#include "umbra/theme/font_sanitiser.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "font_test_support.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/font_sfnt.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace umbra::theme {
namespace {

using font_testing::FontSpec;
using font_testing::TrueTypeFont;
using font_testing::U16;
using font_testing::U32;
using testing_support::HasRule;

std::string ReadFile(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

class FontSanitiserTest : public testing::Test {
 protected:
  FontOutcome Run(const std::string& font, FontMode mode) {
    return sanitiser_->Sanitise(font, mode);
  }

  std::unique_ptr<FontSanitiser> sanitiser_ = CreateOpenTypeSanitiser();
};

TEST_F(FontSanitiserTest, AcceptsAValidFontAndReturnsAReadableRewrite) {
  const std::string font = TrueTypeFont(FontSpec{});
  const FontOutcome outcome = Run(font, FontMode::kRuntime);
  ASSERT_TRUE(outcome.ok) << outcome.rule << ": " << outcome.message;
  EXPECT_EQ(SfntGlyphCount(outcome.bytes), 2);
  EXPECT_EQ(SfntHasGlyphInstructions(outcome.bytes), false);
  const FontOutcome again = Run(outcome.bytes, FontMode::kRuntime);
  ASSERT_TRUE(again.ok) << again.rule << ": " << again.message;
  EXPECT_EQ(again.bytes, outcome.bytes);
}

TEST_F(FontSanitiserTest, RewritesTheFontInsteadOfPassingTheInputThrough) {
  const std::string font = TrueTypeFont(FontSpec{});
  std::string padded = font;
  padded.append(64, 'Z');
  const FontOutcome outcome = Run(padded, FontMode::kRuntime);
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_NE(outcome.bytes, padded);
  EXPECT_EQ(outcome.bytes.find("ZZZZ"), std::string::npos);
  EXPECT_EQ(outcome.bytes, Run(font, FontMode::kRuntime).bytes);
}

TEST_F(FontSanitiserTest, RejectsHintingTablesAtRuntime) {
  const FontOutcome outcome =
      Run(TrueTypeFont(FontSpec{.glyphs = 2, .hinting_tables = true}),
          FontMode::kRuntime);
  EXPECT_FALSE(outcome.ok);
  EXPECT_EQ(outcome.rule, "theme.font.hinting");
}

TEST_F(FontSanitiserTest, RejectsGlyphInstructionsAtRuntime) {
  for (const FontSpec& spec :
       {FontSpec{.glyphs = 2, .glyph_instructions = true},
        FontSpec{.glyphs = 3, .composite_instructions = true}}) {
    const FontOutcome outcome = Run(TrueTypeFont(spec), FontMode::kRuntime);
    EXPECT_FALSE(outcome.ok);
    EXPECT_EQ(outcome.rule, "theme.font.hinting");
  }
}

TEST_F(FontSanitiserTest, PackingStripsEveryKindOfHinting) {
  const FontSpec spec{.glyphs = 3,
                      .hinting_tables = true,
                      .glyph_instructions = true,
                      .composite_instructions = true};
  const FontOutcome packed = Run(TrueTypeFont(spec), FontMode::kPack);
  ASSERT_TRUE(packed.ok) << packed.rule << ": " << packed.message;
  const std::optional<FontDirectory> directory =
      ReadFontDirectory(packed.bytes);
  ASSERT_TRUE(directory.has_value());
  for (const std::string_view tag : {"fpgm", "prep", "cvt "}) {
    EXPECT_EQ(std::ranges::count(directory->tags, std::string(tag)), 0) << tag;
  }
  EXPECT_EQ(SfntHasGlyphInstructions(packed.bytes), false);
  EXPECT_EQ(SfntGlyphCount(packed.bytes), 3);
  const FontOutcome runtime = Run(packed.bytes, FontMode::kRuntime);
  EXPECT_TRUE(runtime.ok) << runtime.rule << ": " << runtime.message;
}

TEST_F(FontSanitiserTest, RejectsAFaceOverTheStoredLimitBeforeSanitising) {
  const FontOutcome outcome =
      Run(std::string(kMaxFontFaceBytes + 1, 'x'), FontMode::kRuntime);
  EXPECT_FALSE(outcome.ok);
  EXPECT_EQ(outcome.rule, "theme.font.size");
}

TEST_F(FontSanitiserTest, RejectsMoreGlyphsThanTheLimit) {
  const FontOutcome outcome = Run(
      TrueTypeFont(FontSpec{.glyphs = kMaxFontGlyphs + 1}), FontMode::kRuntime);
  EXPECT_FALSE(outcome.ok);
  EXPECT_EQ(outcome.rule, "theme.font.glyphs") << outcome.message;
  const FontOutcome limit =
      Run(TrueTypeFont(FontSpec{.glyphs = kMaxFontGlyphs}), FontMode::kRuntime);
  EXPECT_TRUE(limit.ok) << limit.rule << ": " << limit.message;
}

TEST_F(FontSanitiserTest, RejectsAWoff2FileThatUnpacksOverTheLimit) {
  std::string woff2;
  U32(woff2, 0x774F4632);
  U32(woff2, 0x00010000);
  U32(woff2, 52);
  U16(woff2, 1);
  U16(woff2, 0);
  U32(woff2, static_cast<uint32_t>(kMaxFontUnpackedBytes + 1));
  woff2.append(28, '\0');
  woff2.push_back(static_cast<char>(0));
  woff2.push_back(static_cast<char>(1));
  woff2.push_back(static_cast<char>(1));
  woff2.push_back(static_cast<char>(1));
  const FontOutcome outcome = Run(woff2, FontMode::kRuntime);
  EXPECT_FALSE(outcome.ok);
  EXPECT_EQ(outcome.rule, "theme.font.unpacked");
}

TEST_F(FontSanitiserTest, RejectsAFontWhoseOs2ForbidsEmbedding) {
  for (const uint16_t flags : {uint16_t{0x0002}, uint16_t{0x0200}}) {
    const FontOutcome outcome =
        Run(TrueTypeFont(FontSpec{.glyphs = 2, .embedding = flags}),
            FontMode::kRuntime);
    EXPECT_FALSE(outcome.ok) << flags;
    EXPECT_EQ(outcome.rule, "theme.font.embedding");
  }
  for (const uint16_t flags : {uint16_t{0x0004}, uint16_t{0x0008}}) {
    EXPECT_TRUE(Run(TrueTypeFont(FontSpec{.glyphs = 2, .embedding = flags}),
                    FontMode::kRuntime)
                    .ok)
        << flags;
  }
}

TEST_F(FontSanitiserTest, RejectsACorruptFont) {
  std::string font = TrueTypeFont(FontSpec{});
  const std::optional<std::string_view> head = FindSfntTable(font, "head");
  ASSERT_TRUE(head.has_value());
  const auto offset = static_cast<size_t>(head->data() - font.data());
  font[offset + 12] = '\0';
  const FontOutcome outcome = Run(font, FontMode::kRuntime);
  EXPECT_FALSE(outcome.ok);
  EXPECT_EQ(outcome.rule, "theme.font.sanitiser");
  EXPECT_FALSE(outcome.message.empty());
  EXPECT_EQ(Run("garbage garbage garbage garbage", FontMode::kPack).rule,
            "theme.font.format");
}

TEST_F(FontSanitiserTest, ARealHintedFontIsRejectedAtRuntimeAndPacksCleanly) {
  for (const char* name :
       {"noto_sans_hebrew_subset.ttf", "noto_sans_arabic_subset.ttf",
        "noto_sans_jp_subset.ttf"}) {
    const std::string font =
        ReadFile(std::string(LUX_TEST_FONT_DIR) + "/" + name);
    ASSERT_FALSE(font.empty()) << name;
    const FontOutcome runtime = Run(font, FontMode::kRuntime);
    EXPECT_FALSE(runtime.ok) << name;
    EXPECT_EQ(runtime.rule, "theme.font.hinting") << name;
    const FontOutcome packed = Run(font, FontMode::kPack);
    ASSERT_TRUE(packed.ok) << name << " " << packed.rule << ": "
                           << packed.message;
    const FontOutcome again = Run(packed.bytes, FontMode::kRuntime);
    EXPECT_TRUE(again.ok) << name << " " << again.rule << ": " << again.message;
    EXPECT_EQ(again.bytes, packed.bytes) << name;
  }
}

TEST_F(FontSanitiserTest, ThemeFontsLoadFromTheRealSanitiser) {
  const std::string font = TrueTypeFont(FontSpec{});
  const std::string manifest =
      R"({"id":"cat.example.dusk","fonts":{"text":{"family":"Test",)"
      R"("licence":"OFL-1.1","licenceFile":"fonts/ofl.txt",)"
      R"("faces":[{"file":"fonts/test.ttf"}]},"bad":{"family":"Bad",)"
      R"("licence":"OFL-1.1","licenceFile":"fonts/ofl.txt",)"
      R"("faces":[{"file":"fonts/bad.ttf"}]}}})";
  const ThemeFiles files{{"theme.json", manifest},
                         {"fonts/ofl.txt", "licence"},
                         {"fonts/test.ttf", font},
                         {"fonts/bad.ttf", "broken"}};
  std::vector<Diagnostic> diagnostics;
  const ThemeFonts fonts = LoadThemeFonts(files, sanitiser_.get(), diagnostics);
  ASSERT_EQ(fonts.families.size(), 1U);
  EXPECT_EQ(fonts.families.front().key, "text");
  EXPECT_EQ(fonts.families.front().faces.front().bytes,
            Run(font, FontMode::kRuntime).bytes);
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.format", Severity::kWarning));
}

}
}
