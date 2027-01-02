#include "umbra/player/webvtt_cue_style.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/player/text_track.h"
#include "umbra/player/webvtt_parser.h"

namespace umbra::player {
namespace {

constexpr std::uint32_t kLime = 0xFF00FF00U;
constexpr std::uint32_t kRed = 0xFFFF0000U;
constexpr std::uint32_t kBlue = 0xFF0000FFU;

std::vector<StyledTextRun> Runs(std::string_view stylesheet,
                                std::string_view cue_text,
                                WebVttOptions options = {}) {
  std::string document = "WEBVTT\n\nSTYLE\n";
  document += stylesheet;
  document += "\n\n00:00.000 --> 00:01.000\n";
  document += cue_text;
  document += "\n";
  const WebVttResult result = WebVttParser::Parse(document, options);
  EXPECT_EQ(result.cues.size(), 1U);
  return result.cues.empty() ? std::vector<StyledTextRun>()
                             : result.cues.front().runs;
}

TEST(WebVttCueStyleTest, BareCueSelectorStylesEveryRun) {
  const auto runs =
      Runs("::cue { color: lime; font-weight: bold }", "one <i>two</i>");
  ASSERT_EQ(runs.size(), 2U);
  for (const StyledTextRun& run : runs) {
    EXPECT_TRUE(run.has_foreground_color);
    EXPECT_EQ(run.foreground_argb, kLime);
    EXPECT_TRUE(run.bold);
  }
  EXPECT_FALSE(runs[0].italic);
  EXPECT_TRUE(runs[1].italic);
}

TEST(WebVttCueStyleTest, ClassAndVoiceSelectorsMatchTheirRunsOnly) {
  const auto runs = Runs(
      "::cue(.alert) { color: #f00 }\n"
      "::cue(v[voice=\"Esme\"]) { font-style: italic; text-decoration: "
      "underline }",
      "plain <c.alert>hot</c> <v Esme>spoken</v>");
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_FALSE(runs[0].has_foreground_color);
  EXPECT_EQ(runs[1].foreground_argb, kRed);
  EXPECT_TRUE(runs[1].has_foreground_color);
  EXPECT_FALSE(runs[1].italic);
  EXPECT_FALSE(runs[2].has_foreground_color);
  EXPECT_TRUE(runs[3].italic);
  EXPECT_TRUE(runs[3].underline);
  EXPECT_FALSE(runs[3].has_foreground_color);
}

TEST(WebVttCueStyleTest, TypeSelectorsFollowTheMarkup) {
  const auto runs = Runs("::cue(b) { color: blue }\n::cue(i) { color: red }",
                         "<b>bold</b> <i>italic</i> none");
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].foreground_argb, kBlue);
  EXPECT_EQ(runs[2].foreground_argb, kRed);
  EXPECT_FALSE(runs[3].has_foreground_color);
}

TEST(WebVttCueStyleTest, MoreSpecificRulesWinWhateverTheirOrder) {
  const auto runs = Runs(
      "::cue(.a) { color: red }\n::cue { color: blue }\n"
      "::cue(.a) { color: lime }",
      "<c.a>text</c>");
  ASSERT_EQ(runs.size(), 1U);
  EXPECT_EQ(runs[0].foreground_argb, kLime);
}

TEST(WebVttCueStyleTest, AuthorRulesOverrideMarkupEmphasis) {
  const auto runs = Runs("::cue { font-weight: normal; font-style: normal }",
                         "<b>one</b><i>two</i>");
  ASSERT_EQ(runs.size(), 2U);
  EXPECT_FALSE(runs[0].bold);
  EXPECT_FALSE(runs[1].italic);
}

TEST(WebVttCueStyleTest, CompoundAndListedSelectorsAreSupported) {
  const auto runs = Runs("::cue(.a.b), ::cue(v[voice=\"X\"]) { color: red }",
                         "<c.a>only a</c><c.a.b>both</c><v X>voice</v>");
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_FALSE(runs[0].has_foreground_color);
  EXPECT_EQ(runs[1].foreground_argb, kRed);
  EXPECT_EQ(runs[2].foreground_argb, kRed);
}

TEST(WebVttCueStyleTest, ColourSyntaxCoversNamesHexAndFunctions) {
  struct Case {
    std::string_view value;
    bool valid;
    std::uint32_t argb;
  };
  const std::array<Case, 15> cases = {{
      {.value = "red", .valid = true, .argb = kRed},
      {.value = "RED", .valid = true, .argb = kRed},
      {.value = "#00f", .valid = true, .argb = kBlue},
      {.value = "#00ff00", .valid = true, .argb = kLime},
      {.value = "#ff000080", .valid = true, .argb = 0x80FF0000U},
      {.value = "rgb(255, 0, 0)", .valid = true, .argb = kRed},
      {.value = "rgb(100%, 0%, 0%)", .valid = true, .argb = kRed},
      {.value = "rgba(0, 0, 255, 0.5)", .valid = true, .argb = 0x800000FFU},
      {.value = "transparent", .valid = true, .argb = 0U},
      {.value = "red !important", .valid = true, .argb = kRed},
      {.value = "#12", .valid = false, .argb = 0},
      {.value = "rgb(1, 2)", .valid = false, .argb = 0},
      {.value = "rgb(a, b, c)", .valid = false, .argb = 0},
      {.value = "chartreuse1", .valid = false, .argb = 0},
      {.value = "", .valid = false, .argb = 0},
  }};
  for (const Case& test : cases) {
    SCOPED_TRACE(testing::Message() << test.value);
    const auto runs =
        Runs("::cue { color: " + std::string(test.value) + " }", "text");
    ASSERT_EQ(runs.size(), 1U);
    EXPECT_EQ(runs[0].has_foreground_color, test.valid);
    if (test.valid) {
      EXPECT_EQ(runs[0].foreground_argb, test.argb);
    }
  }
}

TEST(WebVttCueStyleTest, BackgroundColourStylesTheBoxOfMatchingRuns) {
  const auto runs = Runs(
      "::cue(.boxed) { background-color: rgba(32, 64, 0, 0.8) }\n"
      "::cue(.clear) { background-color: transparent-ish }",
      "plain <c.boxed>boxed</c> <c.clear>clear</c>");
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_FALSE(runs[0].has_background_color);
  EXPECT_TRUE(runs[1].has_background_color);
  EXPECT_EQ(runs[1].background_argb, 0xCC204000U);
  EXPECT_FALSE(runs[1].has_foreground_color);
  EXPECT_FALSE(runs[3].has_background_color);
}

TEST(WebVttCueStyleTest, FontWeightAcceptsKeywordsAndNumbers) {
  EXPECT_TRUE(Runs("::cue { font-weight: 700 }", "x")[0].bold);
  EXPECT_TRUE(Runs("::cue { font-weight: 600 }", "x")[0].bold);
  EXPECT_FALSE(Runs("::cue { font-weight: 400 }", "<b>x</b>")[0].bold);
  EXPECT_FALSE(Runs("::cue { font-weight: lighter }", "<b>x</b>")[0].bold);
  EXPECT_TRUE(Runs("::cue { font-weight: bolder }", "x")[0].bold);
}

TEST(WebVttCueStyleTest, TextDecorationNoneRemovesMarkupUnderline) {
  EXPECT_FALSE(
      Runs("::cue { text-decoration: none }", "<u>x</u>")[0].underline);
  EXPECT_TRUE(
      Runs("::cue { text-decoration-line: underline }", "x")[0].underline);
}

TEST(WebVttCueStyleTest, UnsupportedSelectorsAndPropertiesAreIgnored) {
  const auto runs = Runs(
      "::cue(#id) { color: red }\n::cue(b i) { color: red }\n"
      "::cue-region { color: red }\n::cue(.a:past) { color: red }\n"
      "::cue(ruby) { color: red }\n::cue { background-color: red; "
      "text-shadow: 1px 1px }\n/* ::cue { color: red } */",
      "<c.a>text</c>");
  ASSERT_EQ(runs.size(), 1U);
  EXPECT_FALSE(runs[0].has_foreground_color);
  EXPECT_FALSE(runs[0].bold);
}

TEST(WebVttCueStyleTest, ASingleStyleBlockMayHoldSeveralRules) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nSTYLE\n::cue(.a) { color: red }\n::cue(.b) { color: lime }\n"
      "\n00:00.000 --> 00:01.000\n<c.a>a</c><c.b>b</c>\n");
  ASSERT_EQ(result.styles.size(), 2U);
  ASSERT_EQ(result.cues.size(), 1U);
  ASSERT_EQ(result.cues[0].runs.size(), 2U);
  EXPECT_EQ(result.cues[0].runs[0].foreground_argb, kRed);
  EXPECT_EQ(result.cues[0].runs[1].foreground_argb, kLime);
}

TEST(WebVttCueStyleTest, DisabledStyleBlocksLeaveRunsUntouched) {
  WebVttOptions options;
  options.enable_style_blocks = false;
  const auto runs =
      Runs("::cue { color: red; font-weight: bold }", "text", options);
  ASSERT_EQ(runs.size(), 1U);
  EXPECT_FALSE(runs[0].has_foreground_color);
  EXPECT_FALSE(runs[0].bold);
}

TEST(WebVttCueStyleTest, StyleBlocksAfterTheFirstCueDoNotApply) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:01.000\nfirst\n\n"
      "STYLE\n::cue { color: red }\n\n00:01.000 --> 00:02.000\nsecond\n");
  ASSERT_EQ(result.cues.size(), 2U);
  EXPECT_FALSE(result.cues[0].runs[0].has_foreground_color);
  EXPECT_FALSE(result.cues[1].runs[0].has_foreground_color);
}

TEST(WebVttCueStyleTest, StylingSurvivesArbitraryBufferSplits) {
  const std::string input =
      "WEBVTT\n\nSTYLE\n::cue(.a) { color: red }\n\n"
      "00:00.000 --> 00:01.000\n<c.a>x</c>\n";
  for (size_t split = 0; split <= input.size(); ++split) {
    WebVttParser parser;
    std::vector<TextCue> cues;
    const auto callback = [&cues](TextCue cue) {
      cues.push_back(std::move(cue));
    };
    parser.Feed(std::string_view(input).substr(0, split), callback);
    parser.Feed(std::string_view(input).substr(split), callback);
    static_cast<void>(parser.Finish());
    ASSERT_EQ(cues.size(), 1U) << split;
    EXPECT_EQ(cues[0].runs[0].foreground_argb, kRed) << split;
  }
}

TEST(WebVttCueStyleTest, SheetBuiltFromNoStylesIsEmpty) {
  const WebVttCueStyleSheet sheet{std::vector<WebVttStyle>{}};
  EXPECT_TRUE(sheet.empty());
  std::vector<StyledTextRun> runs(1);
  sheet.Apply(runs, {});
  EXPECT_FALSE(runs[0].has_foreground_color);
}

TEST(WebVttCueStyleTest, RuleCountIsBounded) {
  std::string selectors;
  for (int i = 0; i < 5000; ++i) {
    selectors += "::cue(.c" + std::to_string(i) + "),";
  }
  selectors += "::cue(.last)";
  const std::vector<WebVttStyle> styles = {
      {.selector = selectors, .declarations = "color: red"}};
  const WebVttCueStyleSheet sheet(styles);
  EXPECT_EQ(sheet.RuleCount(), 4096U);
}

TEST(WebVttCueStyleTest, TheClassTypeMatchesOnlyInsideAClassSpan) {
  const auto runs = Runs("::cue(c) { color: red }",
                         "<b.x>a</b><c>b<i>c</i></c><v.x Esme>d</v>");
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_FALSE(runs[0].has_foreground_color);
  EXPECT_EQ(runs[1].foreground_argb, kRed);
  EXPECT_EQ(runs[2].foreground_argb, kRed);
  EXPECT_FALSE(runs[3].has_foreground_color);
}

TEST(WebVttCueStyleTest, ClassesOnOtherTagsMatchSelectors) {
  const auto runs = Runs(
      "::cue(v.loud[voice=\"Fred\"]) { color: red }\n"
      "::cue(i.note) { color: blue }",
      "<v.loud Fred>a</v><i.note>b</i>");
  ASSERT_EQ(runs.size(), 2U);
  EXPECT_EQ(runs[0].foreground_argb, kRed);
  EXPECT_EQ(runs[1].foreground_argb, kBlue);
}

}
}
