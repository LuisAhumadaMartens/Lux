#include "umbra/theme/font_sfnt.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "font_test_support.h"
#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

using font_testing::FontSpec;
using font_testing::TrueTypeFont;
using font_testing::U16;
using font_testing::U32;

bool Has(const std::vector<std::string>& tags, std::string_view tag) {
  return std::ranges::find(tags, tag) != tags.end();
}

std::string Woff2Header(uint32_t total, uint32_t unpacked, uint16_t tables,
                        const std::string& directory) {
  std::string out;
  U32(out, 0x774F4632);
  U32(out, 0x00010000);
  U32(out, total);
  U16(out, tables);
  U16(out, 0);
  U32(out, unpacked);
  U32(out, 0);
  U16(out, 1);
  U16(out, 0);
  U32(out, 0);
  U32(out, 0);
  U32(out, 0);
  U32(out, 0);
  U32(out, 0);
  return out + directory;
}

std::string Woff2WithDirectory(uint32_t unpacked) {
  std::string directory;
  directory.push_back(static_cast<char>(10));
  directory.push_back(static_cast<char>(0x20));
  directory.push_back(static_cast<char>(0x20));
  directory.push_back(static_cast<char>(9));
  directory.push_back(static_cast<char>(0x10));
  directory.push_back(static_cast<char>(63));
  directory.append("TEST");
  directory.push_back(static_cast<char>(0x81));
  directory.push_back(static_cast<char>(0x00));
  const auto total = static_cast<uint32_t>(48 + directory.size());
  return Woff2Header(total, unpacked, 3, directory);
}

TEST(FontSfntTest, ReadsTheTableDirectoryOfAnSfnt) {
  const std::string font = TrueTypeFont(FontSpec{});
  const std::optional<FontDirectory> directory = ReadFontDirectory(font);
  ASSERT_TRUE(directory.has_value());
  EXPECT_EQ(directory->format, FontFormat::kSfnt);
  EXPECT_EQ(directory->unpacked_bytes, font.size());
  EXPECT_TRUE(Has(directory->tags, "glyf"));
  EXPECT_FALSE(Has(directory->tags, "fpgm"));
}

TEST(FontSfntTest, CountsTheTableLengthsAWoff2HeaderUnderstates) {
  const std::optional<FontDirectory> directory =
      ReadFontDirectory(Woff2WithDirectory(1));
  ASSERT_TRUE(directory.has_value());
  EXPECT_EQ(directory->unpacked_bytes, 32U + 16U + 128U);
}

TEST(FontSfntTest, ReportsHintingTables) {
  const std::optional<FontDirectory> directory = ReadFontDirectory(
      TrueTypeFont(FontSpec{.glyphs = 2, .hinting_tables = true}));
  ASSERT_TRUE(directory.has_value());
  EXPECT_TRUE(Has(directory->tags, "fpgm"));
  EXPECT_TRUE(Has(directory->tags, "prep"));
  EXPECT_TRUE(Has(directory->tags, "cvt "));
}

TEST(FontSfntTest, RejectsDataThatIsNotAFont) {
  EXPECT_FALSE(ReadFontDirectory("").has_value());
  EXPECT_FALSE(ReadFontDirectory("not a font at all, just text").has_value());
  EXPECT_FALSE(ReadFontDirectory(std::string("wOFF\0\0\0\0", 8)).has_value());
  std::string truncated = TrueTypeFont(FontSpec{});
  truncated.resize(truncated.size() - 40);
  EXPECT_FALSE(ReadFontDirectory(truncated).has_value());
  std::string collection = "ttcf";
  collection.append(40, '\0');
  EXPECT_FALSE(ReadFontDirectory(collection).has_value());
}

TEST(FontSfntTest, ReadsTheTableDirectoryOfAWoff2File) {
  const std::string font = Woff2WithDirectory(4096);
  const std::optional<FontDirectory> directory = ReadFontDirectory(font);
  ASSERT_TRUE(directory.has_value());
  EXPECT_EQ(directory->format, FontFormat::kWoff2);
  EXPECT_EQ(directory->unpacked_bytes, 4096U);
  EXPECT_EQ(directory->tags,
            (std::vector<std::string>{"glyf", "fpgm", "TEST"}));
}

TEST(FontSfntTest, RejectsAWoff2FileWhoseLengthDisagrees) {
  std::string font = Woff2WithDirectory(4096);
  font.push_back('\0');
  EXPECT_FALSE(ReadFontDirectory(font).has_value());
  font = Woff2WithDirectory(4096);
  font.resize(font.size() - 1);
  EXPECT_FALSE(ReadFontDirectory(font).has_value());
}

TEST(FontSfntTest, FindsTablesAndReadsTheirFields) {
  const std::string font = TrueTypeFont(FontSpec{.glyphs = 5, .embedding = 4});
  EXPECT_TRUE(FindSfntTable(font, "head").has_value());
  EXPECT_FALSE(FindSfntTable(font, "fpgm").has_value());
  EXPECT_EQ(SfntGlyphCount(font), 5);
  EXPECT_EQ(SfntEmbeddingFlags(font), 4);
}

TEST(FontSfntTest, DetectsInstructionsInSimpleAndCompositeGlyphs) {
  EXPECT_EQ(SfntHasGlyphInstructions(TrueTypeFont(FontSpec{})), false);
  EXPECT_EQ(SfntHasGlyphInstructions(TrueTypeFont(
                FontSpec{.glyphs = 2, .glyph_instructions = true})),
            true);
  EXPECT_EQ(SfntHasGlyphInstructions(TrueTypeFont(
                FontSpec{.glyphs = 3, .composite_instructions = true})),
            true);
}

TEST(FontSfntTest, ReportsOutlinesThatCannotBeRead) {
  std::string font = TrueTypeFont(FontSpec{.glyphs = 2});
  const std::optional<std::string_view> loca = FindSfntTable(font, "loca");
  ASSERT_TRUE(loca.has_value());
  const auto offset = static_cast<size_t>(loca->data() - font.data());
  font[offset + 11] = '\x7F';
  EXPECT_FALSE(SfntHasGlyphInstructions(font).has_value());
  EXPECT_FALSE(StripGlyphInstructions(font).has_value());
}

TEST(FontSfntTest, StripsInstructionsFromEveryGlyph) {
  const std::string hinted = TrueTypeFont(FontSpec{
      .glyphs = 3, .glyph_instructions = true, .composite_instructions = true});
  const std::optional<std::string> stripped = StripGlyphInstructions(hinted);
  ASSERT_TRUE(stripped.has_value());
  EXPECT_EQ(SfntHasGlyphInstructions(*stripped), false);
  EXPECT_EQ(SfntGlyphCount(*stripped), 3);
  EXPECT_LT(stripped->size(), hinted.size());
  const std::optional<std::string_view> head = FindSfntTable(*stripped, "head");
  ASSERT_TRUE(head.has_value());
  EXPECT_EQ(static_cast<uint8_t>((*head)[51]), 1);
  const std::optional<std::string> again = StripGlyphInstructions(*stripped);
  ASSERT_TRUE(again.has_value());
  EXPECT_EQ(*again, *stripped);
}

TEST(FontSfntTest, KeepsAFontWithoutOutlinesTableUnchanged) {
  const std::string font = BuildSfnt(
      0x4F54544F, {{"head", std::string(54, '\0')}, {"maxp", "abcd"}});
  EXPECT_EQ(StripGlyphInstructions(font), font);
  EXPECT_EQ(SfntHasGlyphInstructions(font), false);
}

TEST(FontSfntTest, BuildsASortedDirectoryWithPaddedTables) {
  const std::string font =
      BuildSfnt(0x00010000, {{"zzzz", "abc"}, {"aaaa", "defgh"}, {"mmmm", ""}});
  const std::optional<FontDirectory> directory = ReadFontDirectory(font);
  ASSERT_TRUE(directory.has_value());
  EXPECT_EQ(directory->tags,
            (std::vector<std::string>{"aaaa", "mmmm", "zzzz"}));
  EXPECT_EQ(font.size() % 4, 0U);
  EXPECT_EQ(FindSfntTable(font, "aaaa"), "defgh");
  EXPECT_EQ(FindSfntTable(font, "zzzz"), "abc");
}

}
}
