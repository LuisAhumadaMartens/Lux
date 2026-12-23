#include "umbra/text/vertical_orientation.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace umbra::text {
namespace {

TEST(VerticalOrientationTest, LatinAndDigitsAreRotated) {
  for (const char32_t code_point : {U'A', U'z', U'0', U' ', U'.', U'é'}) {
    EXPECT_EQ(VerticalOrientationOf(code_point), VerticalOrientation::kRotated)
        << static_cast<std::uint32_t>(code_point);
  }
}

TEST(VerticalOrientationTest, CjkScriptsAreUpright) {
  for (const char32_t code_point : {U'あ', U'ア', U'中', U'가', U'Ａ', U'　',
                                    U'\U00020000', char32_t{0xE000}}) {
    EXPECT_EQ(VerticalOrientationOf(code_point), VerticalOrientation::kUpright)
        << static_cast<std::uint32_t>(code_point);
  }
}

TEST(VerticalOrientationTest, PunctuationFollowsTheProperty) {
  EXPECT_EQ(VerticalOrientationOf(U'、'),
            VerticalOrientation::kTransformedUpright);
  EXPECT_EQ(VerticalOrientationOf(U'。'),
            VerticalOrientation::kTransformedUpright);
  EXPECT_EQ(VerticalOrientationOf(U'\u2018'),
            VerticalOrientation::kTransformedRotated);
  EXPECT_EQ(VerticalOrientationOf(U'\u201C'),
            VerticalOrientation::kTransformedRotated);
}

TEST(VerticalOrientationTest, RangeEdgesAreExact) {
  EXPECT_EQ(VerticalOrientationOf(0x00A6), VerticalOrientation::kRotated);
  EXPECT_EQ(VerticalOrientationOf(0x00A7), VerticalOrientation::kUpright);
  EXPECT_EQ(VerticalOrientationOf(0x00A8), VerticalOrientation::kRotated);
  EXPECT_EQ(VerticalOrientationOf(0x10FFFF), VerticalOrientation::kRotated);
  EXPECT_EQ(VerticalOrientationOf(0), VerticalOrientation::kRotated);
}

TEST(VerticalOrientationTest, TheTableIsSortedAndDisjoint) {
  const auto ranges = internal::VerticalOrientationRanges();
  ASSERT_FALSE(ranges.empty());
  for (std::size_t index = 0; index < ranges.size(); ++index) {
    EXPECT_LE(ranges[index].first, ranges[index].last);
    EXPECT_NE(ranges[index].value, VerticalOrientation::kRotated);
    if (index > 0) {
      EXPECT_LT(ranges[index - 1].last, ranges[index].first);
    }
  }
}

TEST(VerticalOrientationTest, MixedTextSplitsIntoAlternatingRuns) {
  const std::string text =
      "ab\xE6\x97\xA5\xE6\x9C\xAC"
      "cd";
  const std::vector<OrientedRun> expected = {
      {.offset = 0, .length = 2, .upright = false},
      {.offset = 2, .length = 6, .upright = true},
      {.offset = 8, .length = 2, .upright = false}};
  EXPECT_EQ(SegmentVerticalOrientation(text), expected);
}

TEST(VerticalOrientationTest, EmptyTextHasNoRuns) {
  EXPECT_TRUE(SegmentVerticalOrientation("").empty());
}

TEST(VerticalOrientationTest, MarksFollowTheirBase) {
  const std::string upright_base = "\xE6\x97\xA5\xCC\x81";
  EXPECT_EQ(
      SegmentVerticalOrientation(upright_base),
      (std::vector<OrientedRun>{{.offset = 0, .length = 5, .upright = true}}));
  const std::string selector = "a\xEF\xB8\x8F";
  EXPECT_EQ(
      SegmentVerticalOrientation(selector),
      (std::vector<OrientedRun>{{.offset = 0, .length = 4, .upright = false}}));
}

TEST(VerticalOrientationTest, LeadingMarksUseTheirOwnProperty) {
  EXPECT_EQ(
      SegmentVerticalOrientation("\xCC\x81"),
      (std::vector<OrientedRun>{{.offset = 0, .length = 2, .upright = false}}));
}

TEST(VerticalOrientationTest, InvalidUtf8IsRotatedAndConsumedByteByByte) {
  const std::string text =
      "\xFF\xE6\x97"
      "a\xC0\x80";
  std::size_t covered = 0;
  for (const OrientedRun& run : SegmentVerticalOrientation(text)) {
    EXPECT_EQ(run.offset, covered);
    EXPECT_FALSE(run.upright);
    covered += run.length;
  }
  EXPECT_EQ(covered, text.size());
}

TEST(VerticalOrientationTest, TruncatedSequencesNeverRunPastTheEnd) {
  const std::vector<std::string> texts = {"\xE6", "\xE6\x97", "\xF0\x9F",
                                          "\xC3"};
  for (const std::string& text : texts) {
    std::size_t covered = 0;
    for (const OrientedRun& run : SegmentVerticalOrientation(text)) {
      covered += run.length;
    }
    EXPECT_EQ(covered, text.size());
  }
}

}
}
