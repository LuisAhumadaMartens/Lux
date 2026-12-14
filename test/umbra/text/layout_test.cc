#include "umbra/text/layout.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::text {
namespace {

TEST(TextLayoutTest, ResolvesMixedDirectionVisualRuns) {
  const TextAnalysis analysis = AnalyzeText("English العربية 123");

  const bool has_ltr = std::ranges::any_of(
      analysis.visual_runs,
      [](const BidiRun& run) { return !run.right_to_left; });
  const bool has_rtl =
      std::ranges::any_of(analysis.visual_runs,
                          [](const BidiRun& run) { return run.right_to_left; });
  EXPECT_TRUE(has_ltr);
  EXPECT_TRUE(has_rtl);
}

TEST(TextLayoutTest, FindsCjkLineBreakOpportunity) {
  constexpr std::string_view text = "日本語の字幕";
  const TextAnalysis analysis = AnalyzeText(text);

  ASSERT_FALSE(analysis.break_offsets.empty());
  EXPECT_LT(analysis.break_offsets.front(), text.size());
}

TEST(TextLayoutTest, HandlesMixedBidiAndCjkBreaksTogether) {
  constexpr std::string_view text = "English العربية 日本語の字幕";
  const TextAnalysis analysis = AnalyzeText(text);

  EXPECT_TRUE(std::ranges::any_of(analysis.visual_runs, [](const BidiRun& run) {
    return run.right_to_left;
  }));
  EXPECT_TRUE(std::ranges::any_of(
      analysis.break_offsets,
      [&](std::size_t offset) { return offset > 0 && offset < text.size(); }));
}

TEST(TextLayoutTest, BreakOffsetsAreByteBoundariesNotCodePointIndices) {
  constexpr std::string_view text = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
  const TextAnalysis analysis = AnalyzeText(text);

  EXPECT_EQ(analysis.break_offsets, (std::vector<std::size_t>{3, 6}));
}

TEST(TextLayoutTest, BreaksAfterSpacesAndHyphens) {
  const TextAnalysis analysis = AnalyzeText("ab cd-ef");

  EXPECT_EQ(analysis.break_offsets, (std::vector<std::size_t>{3, 6}));
}

TEST(TextLayoutTest, InvalidUtf8NeverYieldsABreakInsideASequence) {
  const std::string text = std::string("a\x80\x80") + "b \xC3\xA9 c";
  const TextAnalysis analysis = AnalyzeText(text);

  for (const std::size_t offset : analysis.break_offsets) {
    ASSERT_LE(offset, text.size());
    if (offset < text.size()) {
      EXPECT_NE(static_cast<unsigned char>(text[offset]) & 0xC0U, 0x80U);
    }
  }
}

TEST(TextLayoutTest, InvalidLeadBytesConsumeOneByteLikeTheBreakIterator) {
  for (const std::string_view lead : {"\xC0", "\xC1", "\xF5", "\xF7"}) {
    const std::string text = std::string(lead) + " ab cd";
    const TextAnalysis analysis = AnalyzeText(text);

    EXPECT_EQ(analysis.break_offsets, (std::vector<std::size_t>{2, 5}))
        << static_cast<int>(static_cast<unsigned char>(lead.front()));
  }
}

TEST(TextLayoutTest, EmptyTextHasNoRunsOrBreaks) {
  const TextAnalysis analysis = AnalyzeText("");

  EXPECT_TRUE(analysis.visual_runs.empty());
  EXPECT_TRUE(analysis.break_offsets.empty());
}

}
}
