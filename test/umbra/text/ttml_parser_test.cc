#include "umbra/text/ttml_parser.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "umbra/player/text_track.h"

namespace umbra::text {
namespace {

TEST(TtmlParserTest, ParsesOffsetTimesAndStyledText) {
  constexpr std::string_view input =
      "<tt xmlns='http://www.w3.org/ns/ttml' "
      "xmlns:tts='http://www.w3.org/ns/ttml#styling'>"
      "<body begin='1s'><div><p begin='500ms' dur='2s'>"
      "Hello <span tts:fontStyle='italic'>world</span>"
      "</p></div></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const player::TextCue& cue = parsed->text_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 1.5);
  EXPECT_DOUBLE_EQ(cue.end_time, 3.5);
  ASSERT_EQ(cue.runs.size(), 2U);
  EXPECT_EQ(cue.runs[0].text, "Hello ");
  EXPECT_EQ(cue.runs[1].text, "world");
  EXPECT_TRUE(cue.runs[1].italic);
}

TEST(TtmlParserTest, InheritsForegroundFromContentThenRegion) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style id='base' color='red'/><style id='chained' style='base'/>"
      "<style id='local' color='black'/>"
      "</styling><layout><region id='main' style='local'>"
      "<style color='NaVy'/></region></layout></head>"
      "<body><div region='main'><p dur='1s'>Region</p>"
      "<p dur='1s' style='local chained'>Reference"
      "<span style='chained' color='rgba( 1 , 2 , 3 , 4 )'>Inline</span>"
      "<span color='#FFFFFF'>White</span>"
      "<span color='transparent'>Clear</span></p>"
      "<div color='lime'><p dur='1s'>Ancestor</p></div>"
      "</div><div><p dur='1s'>Default</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 4U);
  EXPECT_TRUE(parsed->text_cues[0].runs.front().has_foreground_color);
  EXPECT_EQ(parsed->text_cues[0].runs.front().foreground_argb, 0xFF000080U);
  const auto& runs = parsed->text_cues[1].runs;
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].foreground_argb, 0xFFFF0000U);
  EXPECT_EQ(runs[1].foreground_argb, 0x04010203U);
  EXPECT_TRUE(runs[2].has_foreground_color);
  EXPECT_EQ(runs[2].foreground_argb, 0xFFFFFFFFU);
  EXPECT_TRUE(runs[3].has_foreground_color);
  EXPECT_EQ(runs[3].foreground_argb, 0U);
  EXPECT_EQ(parsed->text_cues[2].runs.front().foreground_argb, 0xFF00FF00U);
  EXPECT_FALSE(parsed->text_cues[3].runs.front().has_foreground_color);
}

TEST(TtmlParserTest, CompositesBackgroundsDownTheContentChain) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style id='fill' backgroundColor='#00800080'/>"
      "</styling><layout><region id='main' backgroundColor='red'/>"
      "</layout></head>"
      "<body backgroundColor='#ffffff'><div region='main'>"
      "<p dur='1s' style='fill'>Block<span backgroundColor='blue'>Inline"
      "</span></p>"
      "<p dur='1s'><span backgroundColor='transparent'>Clear</span></p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const auto& block = parsed->text_cues[0].runs;
  ASSERT_EQ(block.size(), 2U);
  EXPECT_TRUE(block[0].has_background_color);
  EXPECT_EQ(block[0].background_argb, 0xFF7FBF7FU);
  EXPECT_EQ(block[1].background_argb, 0xFF0000FFU);
  const auto& clear = parsed->text_cues[1].runs;
  ASSERT_EQ(clear.size(), 1U);
  EXPECT_TRUE(clear[0].has_background_color);
  EXPECT_EQ(clear[0].background_argb, 0xFFFFFFFFU);
}

TEST(TtmlParserTest, KeepsAnAuthoredTransparentBackground) {
  const auto parsed = ParseTtml(
      "<tt><body><div backgroundColor='transparent'>"
      "<p dur='1s' backgroundColor='rgba(0,0,0,0)'>None</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
  EXPECT_TRUE(parsed->text_cues[0].runs[0].has_background_color);
  EXPECT_EQ(parsed->text_cues[0].runs[0].background_argb, 0U);
}

TEST(TtmlParserTest, ScalesRunAlphaByTheRegionOpacity) {
  const auto parsed = ParseTtml(
      "<tt><head><styling><style id='dim' opacity='0.5'/></styling><layout>"
      "<region id='half' style='dim'/><region id='clamped' opacity='3'/>"
      "<region id='gone' opacity='-1'/><region id='bad' opacity='faint'/>"
      "</layout></head><body><div>"
      "<p region='half' dur='1s' color='#FF8040' backgroundColor='#0000FF'>"
      "Tint<span color='#00FF0080' backgroundColor='transparent'>Span</span>"
      "<br/>Plain</p>"
      "<p region='half' dur='1s'>Default</p>"
      "<p region='clamped' dur='1s'>Full</p>"
      "<p region='gone' dur='1s' color='red'>None</p>"
      "<p region='bad' dur='1s' opacity='0.1'>Ignored</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  const auto& half = parsed->text_cues[0].runs;
  ASSERT_EQ(half.size(), 4U);
  EXPECT_EQ(half[0].foreground_argb, 0x80FF8040U);
  EXPECT_EQ(half[0].background_argb, 0x800000FFU);
  EXPECT_EQ(half[1].foreground_argb, 0x4000FF00U);
  EXPECT_EQ(half[1].background_argb, 0x800000FFU);
  EXPECT_EQ(half[2].text, "\n");
  EXPECT_EQ(half[2].foreground_argb, 0xFFFF8040U);
  EXPECT_EQ(half[3].foreground_argb, 0x80FF8040U);
  const auto& plain = parsed->text_cues[1].runs;
  ASSERT_EQ(plain.size(), 1U);
  EXPECT_TRUE(plain[0].has_foreground_color);
  EXPECT_EQ(plain[0].foreground_argb, 0x80FFFFFFU);
  EXPECT_FALSE(plain[0].has_background_color);
  EXPECT_FALSE(parsed->text_cues[2].runs[0].has_foreground_color);
  EXPECT_EQ(parsed->text_cues[3].runs[0].foreground_argb, 0x00FF0000U);
  EXPECT_FALSE(parsed->text_cues[4].runs[0].has_foreground_color);
}

TEST(TtmlParserTest, IgnoresOpacityThatAnAnimationControls) {
  const auto parsed = ParseTtml(
      "<tt><head><layout><region id='fade' opacity='0'>"
      "<set begin='1s' opacity='1'/></region></layout></head>"
      "<body><div region='fade'><p dur='2s'>Visible</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_FALSE(parsed->text_cues[0].runs[0].has_foreground_color);
}

TEST(TtmlParserTest, LeavesRunsWithoutAuthoredBackgroundUnset) {
  const auto parsed = ParseTtml(
      "<tt><head><layout><region id='main' backgroundColor='red'/></layout>"
      "</head><body><div region='main'><p dur='1s'>Plain"
      "<span backgroundColor='not-a-colour'>Bad</span></p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  for (const auto& run : parsed->text_cues[0].runs) {
    EXPECT_FALSE(run.has_background_color);
    EXPECT_EQ(run.background_argb, 0U);
  }
}

TEST(TtmlParserTest, ResolvesFontSizesAgainstTheRootHeight) {
  const auto parsed = ParseTtml(
      "<tt cellResolution='32 20' extent='640px 400px'><body>"
      "<p dur='1s' fontSize='2c'>Cells<span fontSize='50%'>Half"
      "<span fontSize='3em'>Triple</span></span><span fontSize='40px'>Px"
      "</span></p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& cue = parsed->text_cues[0];
  EXPECT_EQ(cue.font_size_basis_height, 100.0);
  ASSERT_EQ(cue.runs.size(), 4U);
  EXPECT_DOUBLE_EQ(cue.runs[0].font_size, 10.0);
  EXPECT_DOUBLE_EQ(cue.runs[1].font_size, 5.0);
  EXPECT_DOUBLE_EQ(cue.runs[2].font_size, 15.0);
  EXPECT_DOUBLE_EQ(cue.runs[3].font_size, 10.0);
}

TEST(TtmlParserTest, ChainsRelativeFontSizesThroughTheContentTree) {
  const auto parsed = ParseTtml(
      "<tt><body fontSize='50%'><div fontSize='200%'>"
      "<p dur='1s' fontSize='1.5em'>Text</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
  EXPECT_NEAR(parsed->text_cues[0].runs[0].font_size, 100.0 / 15.0 * 1.5, 1e-9);
}

TEST(TtmlParserTest, InheritsFontSizeFromContentThenRegion) {
  const auto parsed = ParseTtml(
      "<tt><head><styling><style id='big' fontSize='3c'/></styling><layout>"
      "<region id='a' style='big'/><region id='b'/></layout></head><body>"
      "<div region='a'><p dur='1s'>Region</p>"
      "<p dur='1s' fontSize='1c'>Own</p></div>"
      "<div region='b'><p dur='1s'>None</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].runs[0].font_size, 20.0);
  EXPECT_NEAR(parsed->text_cues[1].runs[0].font_size, 100.0 / 15.0, 1e-9);
  EXPECT_EQ(parsed->text_cues[2].runs[0].font_size, 0.0);
  EXPECT_EQ(parsed->text_cues[2].font_size_basis_height, 0.0);
}

TEST(TtmlParserTest, IgnoresUnusableFontSizes) {
  const auto parsed = ParseTtml(
      "<tt cellResolution='0 0'><body><p dur='1s'>Plain"
      "<span fontSize='0c'>Zero</span><span fontSize='-1c'>Negative</span>"
      "<span fontSize='1c 2c'>Pair</span><span fontSize='12'>Bare</span>"
      "<span fontSize='24px'>Pixels</span><span fontSize='1e3%'>Float</span>"
      "</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  for (const auto& run : parsed->text_cues[0].runs) {
    EXPECT_EQ(run.font_size, 0.0) << run.text;
  }
  EXPECT_EQ(parsed->text_cues[0].font_size_basis_height, 0.0);
}

TEST(TtmlParserTest, ClampsHugeFontSizesToTheFrameHeight) {
  const auto parsed =
      ParseTtml("<tt><body><p dur='1s' fontSize='900c'>Huge</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].runs[0].font_size, 100.0);
}

TEST(TtmlParserTest, InheritsFontFamilyFromContentThenRegion) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style id='base' fontFamily='serif'/>"
      "<style id='chained' style='base'/>"
      "</styling><layout><region id='main'>"
      "<style fontFamily='monospace'/></region></layout></head>"
      "<body><div region='main'><p dur='1s'>Region</p>"
      "<p dur='1s' style='chained'>Reference"
      "<span fontFamily='sansSerif'>Inline</span></p>"
      "<div fontFamily='Georgia'><p dur='1s'>Ancestor</p></div>"
      "</div><div><p dur='1s'>Default</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 4U);
  EXPECT_EQ(parsed->text_cues[0].runs.front().font_family, "monospace");
  ASSERT_EQ(parsed->text_cues[1].runs.size(), 2U);
  EXPECT_EQ(parsed->text_cues[1].runs[0].font_family, "serif");
  EXPECT_EQ(parsed->text_cues[1].runs[1].font_family, "sans-serif");
  EXPECT_EQ(parsed->text_cues[2].runs.front().font_family, "\"Georgia\"");
  EXPECT_TRUE(parsed->text_cues[3].runs.front().font_family.empty());
}

TEST(TtmlParserTest, MapsGenericFontFamiliesToCssFallbackLists) {
  const auto family = [](std::string_view value) {
    const std::string input = "<tt><body><div><p dur='1s' fontFamily=\"" +
                              std::string(value) +
                              "\">Text</p></div></body></tt>";
    const auto parsed = ParseTtml(input);
    EXPECT_TRUE(parsed.ok()) << parsed.status();
    return parsed.ok() && !parsed->text_cues.empty()
               ? parsed->text_cues.front().runs.front().font_family
               : std::string();
  };
  EXPECT_EQ(family("default"),
            "\"Courier New\", \"Liberation Mono\", \"Courier\", monospace");
  EXPECT_EQ(family("monospaceSerif, monospace"),
            "\"Courier New\", \"Liberation Mono\", \"Courier\", monospace");
  EXPECT_EQ(family("proportionalSansSerif"),
            "\"Arial\", \"Helvetica\", \"Liberation Sans\", sans-serif");
  EXPECT_EQ(family("monospaceSansSerif"), "\"Consolas\", monospace");
  EXPECT_EQ(family("proportionalSerif"), "serif");
  EXPECT_EQ(family(" Fira Sans ,sansSerif"), "\"Fira Sans\", sans-serif");
}

TEST(TtmlParserTest, QuotesAndEscapesAuthoredFontFamilyNames) {
  const auto parsed = ParseTtml(
      "<tt><body><div>"
      "<p dur='1s' fontFamily='\"Serif, Bold\", &apos;Say \"Hi\"&apos;'>One</p>"
      "<p dur='1s' fontFamily='\"Unclosed, name'>Two</p>"
      "<p dur='1s' fontFamily='&quot;a\\b&quot;'>Three</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_EQ(parsed->text_cues[0].runs.front().font_family,
            "\"Serif, Bold\", \"Say \\\"Hi\\\"\"");
  EXPECT_EQ(parsed->text_cues[1].runs.front().font_family,
            "\"Unclosed, name\"");
  EXPECT_EQ(parsed->text_cues[2].runs.front().font_family, "\"a\\\\b\"");
}

TEST(TtmlParserTest, IgnoresUnusableFontFamilyValues) {
  const std::string long_name(600, 'x');
  std::string wide_list;
  for (int index = 0; index < 16; ++index) {
    wide_list += std::string(40, static_cast<char>('a' + index)) + ",";
  }
  const auto parsed = ParseTtml(
      "<tt><body><div fontFamily='serif'>"
      "<p dur='1s' fontFamily=''>Empty</p>"
      "<p dur='1s' fontFamily=' , ,'>Commas</p>"
      "<p dur='1s' fontFamily='Bad&#9;Name'>Control</p>"
      "<p dur='1s' fontFamily='" +
      long_name +
      "'>Long</p>"
      "<p dur='1s' fontFamily='" +
      wide_list +
      "'>Wide</p>"
      "<p dur='1s' fontFamily='\"\"'>Blank</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 6U);
  for (std::size_t index = 0; index < parsed->text_cues.size(); ++index) {
    EXPECT_EQ(parsed->text_cues[index].runs.front().font_family, "serif")
        << index;
  }
}

TEST(TtmlParserTest, KeepsTheFirstSixteenFontFamilyNames) {
  std::string list;
  for (int index = 0; index < 100; ++index) {
    list += "F" + std::to_string(index) + ",";
  }
  const auto parsed = ParseTtml("<tt><body><div><p dur='1s' fontFamily='" +
                                list + "'>Text</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const std::string& family =
      parsed->text_cues.front().runs.front().font_family;
  EXPECT_TRUE(family.starts_with("\"F0\", \"F1\", \"F2\""));
  EXPECT_TRUE(family.ends_with("\"F15\"")) << family;
}

TEST(TtmlParserTest, InvalidForegroundDoesNotClearInheritedStyle) {
  constexpr std::array<std::string_view, 10> invalid = {
      "#123",      "#ff0000tail", "rgb(-1,0,0)", "rgb(256,0,0)",
      "rgb(1,2)",  "rgb(1,2,3,)", "rgba(1,2,3)", "rgba(1,2,3,0.5)",
      "rgb(1,,3)", "orange"};
  for (const std::string_view value : invalid) {
    SCOPED_TRACE(value);
    const std::string input = "<tt><body color='aqua'><p dur='1s' color='" +
                              std::string(value) + "'>Text</p></body></tt>";
    const auto parsed = ParseTtml(input);
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U);
    const auto& run = parsed->text_cues.front().runs.front();
    EXPECT_TRUE(run.has_foreground_color);
    EXPECT_EQ(run.foreground_argb, 0xFF00FFFFU);
  }
}

TEST(TtmlParserTest, RejectsInvalidOffsetTimeExpressions) {
  constexpr std::array<std::string_view, 9> invalid = {
      "1", "-1s", "+1s", "1e2s", "1E2ms", ".5s", "1.s", "1  s", "1ss"};
  constexpr std::array<std::string_view, 3> attributes = {"begin", "end",
                                                          "dur"};
  for (const std::string_view attribute : attributes) {
    for (const std::string_view value : invalid) {
      const std::string input =
          "<tt><body><p " + std::string(attribute) + "='" + std::string(value) +
          (attribute == "begin" ? "' dur='1s" : "") + "'>x</p></body></tt>";
      EXPECT_FALSE(ParseTtml(input).ok()) << attribute << "=" << value;
    }
  }
}

TEST(TtmlParserTest, AcceptsDecimalOffsetTimesWithEachMetric) {
  constexpr std::array<std::string_view, 6> valid = {
      "1.25h", "1.25m", "1.25s", "1.25ms", "1.25f", "1.25t"};
  constexpr std::array<double, 6> seconds = {4500.0,        75.0,        1.25,
                                             1.25 / 1000.0, 1.25 / 30.0, 1.25};
  for (std::size_t index = 0; index < valid.size(); ++index) {
    const std::string_view value = valid.at(index);
    const std::string input = "<tt><body><p begin='" + std::string(value) +
                              "' dur='1s'>x</p></body></tt>";
    const auto parsed = ParseTtml(input);
    ASSERT_TRUE(parsed.ok()) << value << ": " << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U) << value;
    EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, seconds.at(index))
        << value;
  }
}

TEST(TtmlParserTest, PreservesMixedContentOrderAndStyles) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'>Before "
      "<span fontStyle='italic'>inside <span fontWeight='bold'>bold</span>"
      " after</span> between<br/>last<span/> end</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 8U);
  EXPECT_EQ(runs[0].text, "Before ");
  EXPECT_EQ(runs[1].text, "inside ");
  EXPECT_TRUE(runs[1].italic);
  EXPECT_EQ(runs[2].text, "bold");
  EXPECT_TRUE(runs[2].italic);
  EXPECT_TRUE(runs[2].bold);
  EXPECT_EQ(runs[3].text, " after");
  EXPECT_TRUE(runs[3].italic);
  EXPECT_EQ(runs[4].text, " between");
  EXPECT_FALSE(runs[4].italic);
  EXPECT_EQ(runs[5].text, "\n");
  EXPECT_EQ(runs[6].text, "last");
  EXPECT_EQ(runs[7].text, " end");
}

TEST(TtmlParserTest, InheritsInlineStylesAndAllowsNestedOverrides) {
  const auto parsed = ParseTtml(
      "<tt><body fontWeight='bold'><div fontStyle='italic'>"
      "<p dur='1s' textDecoration='underline'>one "
      "<span fontWeight='normal' fontStyle='normal' "
      "textDecoration='noUnderline'>two "
      "<span fontWeight='bold' textDecoration='underline'>three</span>"
      "</span> four</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].text, "one ");
  EXPECT_TRUE(runs[0].bold);
  EXPECT_TRUE(runs[0].italic);
  EXPECT_TRUE(runs[0].underline);
  EXPECT_EQ(runs[1].text, "two ");
  EXPECT_FALSE(runs[1].bold);
  EXPECT_FALSE(runs[1].italic);
  EXPECT_FALSE(runs[1].underline);
  EXPECT_EQ(runs[2].text, "three");
  EXPECT_TRUE(runs[2].bold);
  EXPECT_FALSE(runs[2].italic);
  EXPECT_TRUE(runs[2].underline);
  EXPECT_EQ(runs[3].text, " four");
  EXPECT_TRUE(runs[3].bold);
  EXPECT_TRUE(runs[3].italic);
  EXPECT_TRUE(runs[3].underline);
}

TEST(TtmlParserTest, ResolvesObliqueWithInheritanceAndOverrides) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style xml:id='slanted' fontStyle='oblique'/>"
      "</styling></head><body style='slanted'><div>"
      "<p dur='1s'>one<span fontStyle='normal'>two"
      "<span fontStyle='oblique'>three</span>four</span>five</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 5U);
  EXPECT_EQ(runs[0].text, "one");
  EXPECT_TRUE(runs[0].italic);
  EXPECT_EQ(runs[1].text, "two");
  EXPECT_FALSE(runs[1].italic);
  EXPECT_EQ(runs[2].text, "three");
  EXPECT_TRUE(runs[2].italic);
  EXPECT_EQ(runs[3].text, "four");
  EXPECT_FALSE(runs[3].italic);
  EXPECT_EQ(runs[4].text, "five");
  EXPECT_TRUE(runs[4].italic);
}

TEST(TtmlParserTest, ResolvesReferencedStylesInOrderWithInlineOverrides) {
  const auto parsed = ParseTtml(
      "<tt xmlns:tts='http://www.w3.org/ns/ttml#styling'><head><styling>"
      "<style xml:id='chain' style='base reset' tts:fontStyle='italic'/>"
      "<style xml:id='base' tts:fontWeight='bold' "
      "tts:fontStyle='normal' tts:textDecoration='underline'/>"
      "<style xml:id='reset' tts:fontWeight='normal' "
      "tts:textDecoration='noUnderline'/>"
      "</styling></head><body style='base'><div style='chain'>"
      "<p dur='1s'>one<span style='reset base' fontWeight='normal'>two"
      "<span style='chain' textDecoration='underline'>three</span>"
      "</span>four</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].text, "one");
  EXPECT_FALSE(runs[0].bold);
  EXPECT_TRUE(runs[0].italic);
  EXPECT_FALSE(runs[0].underline);
  EXPECT_EQ(runs[1].text, "two");
  EXPECT_FALSE(runs[1].bold);
  EXPECT_FALSE(runs[1].italic);
  EXPECT_TRUE(runs[1].underline);
  EXPECT_EQ(runs[2].text, "three");
  EXPECT_FALSE(runs[2].bold);
  EXPECT_TRUE(runs[2].italic);
  EXPECT_TRUE(runs[2].underline);
  EXPECT_EQ(runs[3].text, "four");
  EXPECT_FALSE(runs[3].bold);
  EXPECT_TRUE(runs[3].italic);
  EXPECT_FALSE(runs[3].underline);
}

TEST(TtmlParserTest, ResolvesSharedChainedReferencesAndXmlWhitespace) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style xml:id='shared' fontWeight='bold'/>"
      "<style xml:id='first' style='shared' fontStyle='italic'/>"
      "<style xml:id='second' style='shared' fontWeight='normal'/>"
      "<style xml:id='combined' style='first&#x9;second'/>"
      "</styling></head><body><p dur='1s' style='combined'>x</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
  const auto& run = parsed->text_cues[0].runs[0];
  EXPECT_FALSE(run.bold);
  EXPECT_TRUE(run.italic);
}

TEST(TtmlParserTest, InheritsPropertiesAbsentFromReferencedStyles) {
  const auto parsed = ParseTtml(
      "<tt><head><styling><style xml:id='italic' fontStyle='italic'/>"
      "<style xml:id='reset' fontWeight='normal'/></styling></head>"
      "<body fontWeight='bold' textDecoration='underline'>"
      "<p dur='1s' style='italic'>a<span style='reset'>b</span>c</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_TRUE(runs[0].bold);
  EXPECT_TRUE(runs[0].italic);
  EXPECT_TRUE(runs[0].underline);
  EXPECT_FALSE(runs[1].bold);
  EXPECT_TRUE(runs[1].italic);
  EXPECT_TRUE(runs[1].underline);
  EXPECT_TRUE(runs[2].bold);
}

TEST(TtmlParserTest, OmitsHiddenContentBeforeCollapsingWhitespace) {
  constexpr std::string_view kDocument = R"ttml(
    <tt xmlns="http://www.w3.org/ns/ttml" xmlns:tts="http://www.w3.org/ns/ttml#styling">
      <head>
        <styling>
          <style xml:id="hidden" tts:display="none"/>
          <style xml:id="chained" style="hidden"/>
          <style xml:id="shown" tts:display="auto"/>
        </styling>
        <layout>
          <region xml:id="hidden-region"><style style="chained"/></region>
          <region xml:id="shown-region"/>
        </layout>
      </head>
      <body dur="4s" region="shown-region">
        <div style="chained"><p tts:display="auto">Hidden division</p></div>
        <div>
          <p region="hidden-region">Hidden region <span region="shown-region">Hidden child</span></p>
          <p style="shown chained">Hidden by last reference</p>
          <p style="chained" tts:display="auto">First <span style="chained">
            <span tts:display="auto">Hidden span</span><br/>
          </span><span region="hidden-region">
            Hidden region <span region="shown-region">Hidden child</span>
          </span> second</p>
          <p style="chained shown">Third</p>
        </div>
      </body>
    </tt>)ttml";
  const auto parsed = ParseTtml(kDocument);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2);
  std::string text;
  for (const auto& run : parsed->text_cues[0].runs) {
    text += run.text;
  }
  EXPECT_EQ(text, "First second");
  ASSERT_EQ(parsed->text_cues[1].runs.size(), 1);
  EXPECT_EQ(parsed->text_cues[1].runs[0].text, "Third");
}

TEST(TtmlParserTest, OmitsHiddenBodyEvenWhenParagraphUsesAuto) {
  const auto parsed = ParseTtml(R"ttml(
    <tt xmlns="http://www.w3.org/ns/ttml" xmlns:tts="http://www.w3.org/ns/ttml#styling">
      <body tts:display="none">
        <div><p dur="1s" tts:display="auto">Hidden body</p></div>
      </body>
    </tt>)ttml");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->text_cues.empty());
}

TEST(TtmlParserTest, RejectsInvalidTimingAndStylesInHiddenContent) {
  constexpr std::array<std::string_view, 4> invalid = {
      "<tt><body display='none'><p begin='invalid' dur='1s'>x</p></body></tt>",
      "<tt><body><p display='none' begin='2s' end='1s'>x</p></body></tt>",
      "<tt><body><p dur='1s'>x<span display='none'><span style='missing'/>"
      "</span></p></body></tt>",
      "<tt><head><layout><region xml:id='r' display='none'/></layout></head>"
      "<body region='r'><p dur='1s'>x<span style='missing'/></p></body></tt>"};
  for (const auto input : invalid) {
    EXPECT_FALSE(ParseTtml(input).ok()) << input;
  }
  const std::string input = "<tt><body><p display='none' begin='1" +
                            std::string(308, '0') +
                            "s' dur='1s'>x</p></body></tt>";
  ASSERT_TRUE(ParseTtml(input).ok());
  TtmlParserOptions options;
  options.sample_time_offset = 1e308;
  EXPECT_FALSE(ParseTtml(input, options).ok());
}

TEST(TtmlParserTest, ResolvesAndInheritsParagraphDirection) {
  const auto parsed = ParseTtml(
      "<tt xmlns:tts='http://www.w3.org/ns/ttml#styling'><head><styling>"
      "<style xml:id='rtl' tts:direction='rtl'/>"
      "<style xml:id='ltr' tts:direction='ltr'/>"
      "<style xml:id='chain' style='ltr rtl'/>"
      "<style xml:id='unset' fontWeight='bold'/>"
      "</styling></head><body style='chain'><div>"
      "<p dur='1s'>inherited</p>"
      "<p dur='1s' style='unset'>still inherited</p>"
      "<p dur='1s' style='rtl ltr'>reference override</p>"
      "<p dur='1s' style='ltr' tts:direction='rtl'>inline override</p>"
      "<p dur='1s' tts:direction='ltr'>inline reset</p>"
      "<p dur='1s' tts:direction='invalid'>fallback</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 6U);
  EXPECT_TRUE(parsed->text_cues[0].right_to_left);
  EXPECT_TRUE(parsed->text_cues[1].right_to_left);
  EXPECT_FALSE(parsed->text_cues[2].right_to_left);
  EXPECT_TRUE(parsed->text_cues[3].right_to_left);
  EXPECT_FALSE(parsed->text_cues[4].right_to_left);
  EXPECT_FALSE(parsed->text_cues[5].right_to_left);
}

TEST(TtmlParserTest, ParagraphDirectionDefaultsAndDoesNotLeakAcrossSiblings) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'>default</p>"
      "<div direction='rtl'><p dur='1s'>rtl</p>"
      "<p dur='1s' direction='ltr'>ltr</p>"
      "<p dur='1s'>rtl again</p></div>"
      "<p dur='1s'>default again</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  EXPECT_FALSE(parsed->text_cues[0].right_to_left);
  EXPECT_TRUE(parsed->text_cues[1].right_to_left);
  EXPECT_FALSE(parsed->text_cues[2].right_to_left);
  EXPECT_TRUE(parsed->text_cues[3].right_to_left);
  EXPECT_FALSE(parsed->text_cues[4].right_to_left);
}

TEST(TtmlParserTest, ResolvesParagraphAlignmentIndependentlyOfPosition) {
  const auto parsed = ParseTtml(
      "<tt><head><styling><style xml:id='base' textAlign='left'/>"
      "<style xml:id='chain' style='base' textAlign='center'/>"
      "</styling><layout><region xml:id='r' style='base' origin='20% 30%'>"
      "<style textAlign='right'/></region></layout></head>"
      "<body><p region='r' dur='1s'>region</p>"
      "<div style='chain'><p region='r' dur='1s'>ancestor</p>"
      "<p region='r' style='chain' textAlign='left' dur='1s'>inline</p>"
      "<p textAlign='invalid' dur='1s'>inherited</p></div>"
      "<p dur='1s'>default</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  const auto& cues = parsed->text_cues;
  EXPECT_EQ(cues[0].alignment, "end");
  EXPECT_EQ(cues[1].alignment, "center");
  EXPECT_EQ(cues[2].alignment, "start");
  EXPECT_EQ(cues[3].alignment, "center");
  EXPECT_EQ(cues[4].alignment, "start");
  EXPECT_EQ(cues[0].position_alignment, "line-left");
  EXPECT_DOUBLE_EQ(cues[0].position, 20.0);
  EXPECT_DOUBLE_EQ(cues[0].line, 30.0);
  EXPECT_EQ(cues[4].position_alignment, "center");
}

TEST(TtmlParserTest, KeepsPhysicalAlignmentInRightToLeftParagraphs) {
  const auto parsed = ParseTtml(
      "<tt><body>"
      "<p dur='1s' direction='rtl' textAlign='left'>a</p>"
      "<p dur='1s' direction='rtl' textAlign='right'>b</p>"
      "<p dur='1s' direction='rtl' textAlign='start'>c</p>"
      "<p dur='1s' direction='rtl' textAlign='end'>d</p>"
      "<p dur='1s' textAlign='left'>e</p>"
      "<p dur='1s' textAlign='right'>f</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 6U);
  const auto& cues = parsed->text_cues;
  EXPECT_EQ(cues[0].alignment, "end");
  EXPECT_EQ(cues[1].alignment, "start");
  EXPECT_EQ(cues[2].alignment, "start");
  EXPECT_EQ(cues[3].alignment, "end");
  EXPECT_EQ(cues[4].alignment, "start");
  EXPECT_EQ(cues[5].alignment, "end");
}

TEST(TtmlParserTest, AuthoredEdgeAlignmentWithoutARegionSpansTheRoot) {
  const auto parsed = ParseTtml(
      "<tt><body>"
      "<p dur='1s' textAlign='right'>a</p>"
      "<p dur='1s' textAlign='start'>b</p>"
      "<p dur='1s' textAlign='center'>c</p>"
      "<p dur='1s'>d</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 4U);
  const auto& cues = parsed->text_cues;
  for (std::size_t index = 0; index < 2; ++index) {
    SCOPED_TRACE(index);
    EXPECT_EQ(cues[index].position, 0);
    EXPECT_EQ(cues[index].position_alignment, "line-left");
    EXPECT_EQ(cues[index].size, 100);
    EXPECT_TRUE(cues[index].line_auto);
  }
  for (std::size_t index = 2; index < 4; ++index) {
    SCOPED_TRACE(index);
    EXPECT_EQ(cues[index].position, 50);
    EXPECT_EQ(cues[index].position_alignment, "center");
  }
}

TEST(TtmlParserTest, ContentDirectionOverridesRegionDirection) {
  const auto parsed = ParseTtml(
      "<tt><head><layout>"
      "<region xml:id='rtl' writingMode='rltb'/>"
      "<region xml:id='ltr' writingMode='rl' direction='ltr'/>"
      "</layout></head><body>"
      "<div region='rtl'>"
      "<p dur='1s'>regional default</p>"
      "<p dur='1s' direction='ltr'>paragraph override</p>"
      "</div>"
      "<div region='rtl' direction='ltr'>"
      "<p dur='1s'>ancestor override</p>"
      "</div>"
      "<p dur='1s' region='ltr'>explicit region direction</p>"
      "<p dur='1s'>default direction</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  EXPECT_TRUE(parsed->text_cues[0].right_to_left);
  EXPECT_FALSE(parsed->text_cues[1].right_to_left);
  EXPECT_FALSE(parsed->text_cues[2].right_to_left);
  EXPECT_FALSE(parsed->text_cues[3].right_to_left);
  EXPECT_FALSE(parsed->text_cues[4].right_to_left);
}

TEST(TtmlParserTest, RejectsInvalidStyleReferenceGraphs) {
  constexpr std::array<std::string_view, 7> invalid = {
      "<tt><head><styling><style xml:id='a' style='a'/></styling></head></tt>",
      "<tt><head><styling><style xml:id='a' style='b'/>"
      "<style xml:id='b' style='a'/></styling></head></tt>",
      "<tt><head><styling><style xml:id='a' style='missing'/>"
      "</styling></head></tt>",
      "<tt><head><styling><style xml:id='a'/><style xml:id='a'/>"
      "</styling></head></tt>",
      "<tt><body><p dur='1s' style='missing'>x</p></body></tt>",
      "<tt><body><p dur='1s'>x<br style='missing'/></p></body></tt>",
      "<tt><head><style xml:id='a'/></head>"
      "<body><p dur='1s' style='a'>x</p></body></tt>"};
  for (const auto input : invalid) {
    EXPECT_FALSE(ParseTtml(input).ok()) << input;
  }
}

TEST(TtmlParserTest, ResolvesLongStyleChainsWithoutRecursiveExpansion) {
  std::string input = "<tt><head><styling>";
  for (int i = 0; i < 5000; ++i) {
    input += "<style xml:id='s" + std::to_string(i) + "'";
    if (i != 0) {
      input += " style='s" + std::to_string(i - 1) + "'";
      if (i > 1) {
        input.pop_back();
        input += " s" + std::to_string(i - 2) + "'";
      }
    } else {
      input += " fontWeight='bold'";
    }
    input += "/>";
  }
  input += "</styling></head><body><p dur='1s' style='s4999'>x</p></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
  EXPECT_TRUE(parsed->text_cues[0].runs[0].bold);
}

TEST(TtmlParserTest, ResolvesTextDecorationTokensWithoutSubstringMatches) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s' textDecoration='underline'>"
      "<span textDecoration='lineThrough noUnderline'>one</span>"
      "<span textDecoration='lineThrough'>two</span>"
      "<span textDecoration='none'>three</span>"
      "</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_FALSE(runs[0].underline);
  EXPECT_TRUE(runs[1].underline);
  EXPECT_FALSE(runs[2].underline);
}

TEST(TtmlParserTest, CollapsesDefaultWhitespaceAcrossInlineBoundaries) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'> \t A \n <span fontStyle='italic'> \tB "
      "<span/>  C </span>  D \r\n </p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].text, "A ");
  EXPECT_EQ(runs[1].text, "B ");
  EXPECT_TRUE(runs[1].italic);
  EXPECT_EQ(runs[2].text, "C ");
  EXPECT_TRUE(runs[2].italic);
  EXPECT_EQ(runs[3].text, "D");
}

TEST(TtmlParserTest, PreservesWhitespaceAndNormalizesXmlLineEndings) {
  const auto parsed = ParseTtml(
      "<tt xml:space='preserve'><body><p dur='1s'> \tA\r\nB\rC&#13;"
      "<span>  D\n</span><br/>  E </p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_EQ(runs[0].text, " \tA\nB\nC\r");
  EXPECT_EQ(runs[1].text, "  D\n");
  EXPECT_EQ(runs[2].text, "\n");
  EXPECT_EQ(runs[3].text, "  E ");
}

TEST(TtmlParserTest, InheritsAndResetsXmlSpace) {
  const auto parsed = ParseTtml(
      "<tt xml:space='preserve'><body><div><p dur='1s'> A "
      "<span xml:space='default'>  B  <span> C </span> D  </span>"
      "<span xml:space='preserve'>  E\n F  </span> G </p>"
      "<p dur='1s' xml:space='default'>  H <span xml:space='preserve'>"
      " I  </span>  J  </p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const auto& first = parsed->text_cues[0].runs;
  ASSERT_EQ(first.size(), 6U);
  EXPECT_EQ(first[0].text, " A ");
  EXPECT_EQ(first[1].text, "B ");
  EXPECT_EQ(first[2].text, "C ");
  EXPECT_EQ(first[3].text, "D ");
  EXPECT_EQ(first[4].text, "  E\n F  ");
  EXPECT_EQ(first[5].text, " G ");
  const auto& second = parsed->text_cues[1].runs;
  ASSERT_EQ(second.size(), 3U);
  EXPECT_EQ(second[0].text, "H ");
  EXPECT_EQ(second[1].text, " I  ");
  EXPECT_EQ(second[2].text, "J");
  EXPECT_FALSE(ParseTtml("<tt xml:space='invalid'/>").ok());
}

TEST(TtmlParserTest, TreatsBreaksAndPreservedLinefeedsAsBoundaries) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'>  A <span>  <br/>  B  </span> <br/>"
      " <span xml:space='preserve'>\n  C \n</span>  D "
      "<span xml:space='preserve'>\n</span> E  </p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const auto& runs = parsed->text_cues[0].runs;
  ASSERT_EQ(runs.size(), 8U);
  EXPECT_EQ(runs[0].text, "A");
  EXPECT_EQ(runs[1].text, "\n");
  EXPECT_EQ(runs[2].text, "B");
  EXPECT_EQ(runs[3].text, "\n");
  EXPECT_EQ(runs[4].text, "\n  C \n");
  EXPECT_EQ(runs[5].text, "D");
  EXPECT_EQ(runs[6].text, "\n");
  EXPECT_EQ(runs[7].text, "E");
}

TEST(TtmlParserTest, PreservesNestedRubyAnnotationTextInOrder) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'><span ruby='text'>before "
      "<span>nested</span> after<br/>last</span></p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(parsed->text_cues[0].ruby_annotation, "before nested after\nlast");
}

TEST(TtmlParserTest, NormalizesRubyAndKeepsNonXmlWhitespace) {
  const auto parsed = ParseTtml(
      "<tt><body><p dur='1s'><span ruby='text'>  A&#160;"
      "  <span> B </span> <br/> C  </span></p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(parsed->text_cues[0].ruby_annotation, "A\xc2\xa0 B\nC");
}

TEST(TtmlParserTest, ResolvesEndAndDurationAgainstParentTiming) {
  constexpr std::string_view input =
      "<tt><body begin='2s'><div begin='1s' end='8s' dur='6s'>"
      "<p begin='1s' end='5s' dur='2s'>duration</p>"
      "<p begin='1s' end='3s' dur='4s'>end</p>"
      "<p begin='1s' end='9s' dur='8s'>parent</p>"
      "</div></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 4.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 6.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].start_time, 4.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].end_time, 6.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].start_time, 4.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].end_time, 9.0);
}

TEST(TtmlParserTest, RejectsInvalidEndOrDurationWhenBothSpecified) {
  EXPECT_FALSE(ParseTtml("<tt><body><p end='2s' dur='invalid'>x</p>"
                         "</body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt><body><p end='invalid' dur='2s'>x</p>"
                         "</body></tt>")
                   .ok());
}

TEST(TtmlParserTest, IntersectsRegionAndImplicitEndBeforeAddingSampleOffset) {
  constexpr std::string_view input =
      "<tt tickRate='10'><head><layout>"
      "<region xml:id='r' begin='20t' dur='5s'/>"
      "</layout></head><body region='r'>"
      "<p end='2s'>before</p>"
      "<p begin='7s' dur='1s'>after</p>"
      "<p>visible</p>"
      "</body></tt>";
  TtmlParserOptions options;
  options.implicit_end = 5.0;
  options.sample_time_offset = 10.0;
  options.max_cues = 1;
  const auto parsed = ParseTtml(input, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues.front().start_time, 12.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues.front().end_time, 15.0);
  ASSERT_EQ(parsed->text_cues.front().runs.size(), 1U);
  EXPECT_EQ(parsed->text_cues.front().runs.front().text, "visible");
}

TEST(TtmlParserTest, AppliesFrameAndTickRates) {
  constexpr std::string_view input =
      "<tt ttp:frameRate='25' ttp:tickRate='100'>"
      "<body><div><p begin='50t' dur='25f'>x</p></div></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 0.5);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 1.5);
}

TEST(TtmlParserTest, DefaultsTickRateAccordingToExplicitFrameRate) {
  const auto default_rate =
      ParseTtml("<tt><body><p begin='100t' dur='1t'>x</p></body></tt>");
  ASSERT_TRUE(default_rate.ok()) << default_rate.status();
  ASSERT_EQ(default_rate->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(default_rate->text_cues[0].start_time, 100.0);
  EXPECT_DOUBLE_EQ(default_rate->text_cues[0].end_time, 101.0);
  const auto frame_rate = ParseTtml(
      "<tt frameRate='25' frameRateMultiplier='2 1'>"
      "<body><p begin='100t' dur='50t'>x</p></body></tt>");
  ASSERT_TRUE(frame_rate.ok()) << frame_rate.status();
  ASSERT_EQ(frame_rate->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(frame_rate->text_cues[0].start_time, 2.0);
  EXPECT_DOUBLE_EQ(frame_rate->text_cues[0].end_time, 3.0);
  const auto sub_frames = ParseTtml(
      "<tt frameRate='25' subFrameRate='2'><body>"
      "<p begin='100t' dur='50t'>x</p></body></tt>");
  ASSERT_TRUE(sub_frames.ok()) << sub_frames.status();
  ASSERT_EQ(sub_frames->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(sub_frames->text_cues[0].start_time, 2.0);
  EXPECT_DOUBLE_EQ(sub_frames->text_cues[0].end_time, 3.0);
  EXPECT_FALSE(ParseTtml("<tt frameRate='25' subFrameRate='0'/>").ok());
}

TEST(TtmlParserTest, RejectsNonFiniteComputedTimes) {
  EXPECT_FALSE(ParseTtml("<tt><body><p begin='1e308h' dur='1s'>x</p>"
                         "</body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt tickRate='1e-308'><body>"
                         "<p begin='2t' dur='1s'>x</p></body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt><body><p begin='1e308s' dur='1e308s'>x</p>"
                         "</body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt><body end='2s'><p end='1e308h'>x</p>"
                         "</body></tt>")
                   .ok());
  TtmlParserOptions options;
  options.sample_time_offset = 1e308;
  EXPECT_FALSE(ParseTtml("<tt><body><p begin='1e308s' dur='1s'>x</p>"
                         "</body></tt>",
                         options)
                   .ok());
}

TEST(TtmlParserTest, AcceptsCommentsAndLeadingPredefinedEntities) {
  const auto parsed = ParseTtml(
      "<!-- <!DOCTYPE tt> --><tt><body><p dur='1s'>&quot;Hi&quot;"
      "<!-- note --></p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
  EXPECT_EQ(parsed->text_cues[0].runs[0].text, "\"Hi\"");
  EXPECT_FALSE(
      ParseTtml("<tt><body><p dur='1s'>&unknown;</p></body></tt>").ok());
  EXPECT_FALSE(ParseTtml("<tt><!ENTITY x 'x'></tt>").ok());
}

TEST(TtmlParserTest, DecodesNumericReferencesInTextAndAttributes) {
  for (const auto& [reference, expected] :
       {std::pair{"&#9;&#10;&#13;&#32;", "\x09\x0a\x0d\x20"},
        std::pair{"&#x7F;&#128;&#x7ff;&#2048;",
                  "\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80"},
        std::pair{"&#xD7FF;&#xE000;&#65533;",
                  "\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbd"},
        std::pair{"&#x10000;&#128512;&#x10FFFF;",
                  "\xf0\x90\x80\x80\xf0\x9f\x98\x80\xf4\x8f\xbf\xbf"},
        std::pair{"&#000000000000000000065;&#x0004a;&#38;#60;&#60;&#34;"
                  "&#38;xxe;",
                  "AJ&#60;<\"&xxe;"}}) {
    const std::string input =
        "<tt><body><p dur='1s' xml:space='preserve' xml:lang='" +
        std::string(reference) + "'>" + std::string(reference) +
        "</p></body></tt>";
    const auto parsed = ParseTtml(input);
    ASSERT_TRUE(parsed.ok()) << reference << ": " << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U);
    ASSERT_EQ(parsed->text_cues[0].runs.size(), 1U);
    EXPECT_EQ(parsed->text_cues[0].runs[0].text, expected) << reference;
    EXPECT_EQ(parsed->text_cues[0].runs[0].language, expected) << reference;
  }
}

TEST(TtmlParserTest, RejectsInvalidNumericReferencesInTextAndAttributes) {
  for (const std::string_view reference :
       {"&#0;",          "&#8;",
        "&#11;",         "&#12;",
        "&#14;",         "&#31;",
        "&#xD800;",      "&#xDFFF;",
        "&#xFFFE;",      "&#xFFFF;",
        "&#x110000;",    "&#1114112;",
        "&#4294967296;", "&#999999999999999999999999;",
        "&#x100000000;", "&#;",
        "&#x;",          "&#X41;",
        "&#-1;",         "&# +1;",
        "&#1a;",         "&#x1g;",
        "&#x 41;",       "&#65",
        "&#x41"}) {
    for (const bool attribute : {false, true}) {
      const std::string input =
          attribute ? "<tt><body><p dur='1s' xml:lang='" +
                          std::string(reference) + "'>x</p></body></tt>"
                    : "<tt><body><p dur='1s'>" + std::string(reference) +
                          "</p></body></tt>";
      const auto parsed = ParseTtml(input);
      ASSERT_FALSE(parsed.ok()) << reference << " attribute=" << attribute;
      EXPECT_EQ(parsed.status().code(), absl::StatusCode::kDataLoss)
          << reference << " attribute=" << attribute;
    }
  }
}

TEST(TtmlParserTest, InheritsLanguageAndRegionFromAncestors) {
  const auto parsed = ParseTtml(
      "<tt xml:lang='en'><body region='body'><div region='div'>"
      "<p dur='1s'>A<span>B</span><span xml:lang='fr'>C</span>"
      "<span xml:lang=''>D</span></p>"
      "<p dur='1s' region='local' xml:lang='de'>E</p>"
      "</div><p dur='1s'>F</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_EQ(parsed->text_cues[0].region, "div");
  ASSERT_EQ(parsed->text_cues[0].runs.size(), 4U);
  EXPECT_EQ(parsed->text_cues[0].runs[0].language, "en");
  EXPECT_EQ(parsed->text_cues[0].runs[1].language, "en");
  EXPECT_EQ(parsed->text_cues[0].runs[2].language, "fr");
  EXPECT_EQ(parsed->text_cues[0].runs[3].language, "");
  EXPECT_EQ(parsed->text_cues[1].region, "local");
  EXPECT_EQ(parsed->text_cues[1].runs[0].language, "de");
  EXPECT_EQ(parsed->text_cues[2].region, "body");
}

TEST(TtmlParserTest, ResolvesRegionLayoutAndContentOverrides) {
  const auto parsed = ParseTtml(
      "<tt xmlns:tts='http://www.w3.org/ns/ttml#styling'><head><styling>"
      "<style xml:id='chain' style='base later'/>"
      "<style xml:id='later' tts:origin='30% 40%'/>"
      "<style xml:id='base' tts:origin='10% 20%' "
      "tts:writingMode='tbrl'/>"
      "<style xml:id='horizontal' tts:writingMode='lrtb'/>"
      "<style xml:id='place' tts:origin='60% 70%'/>"
      "</styling><layout>"
      "<region xml:id='a' style='chain' tts:origin=' 15%&#xA;25% '/>"
      "<region xml:id='b' style='base'/>"
      "<region xml:id='c' style='chain'/>"
      "</layout></head><body region='a'><div>"
      "<p dur='1s'>region</p>"
      "<p dur='1s' style='horizontal place'>content</p>"
      "<p dur='1s' region='b' writingMode='tblr'>other</p>"
      "<p dur='1s' region='missing'>unknown</p>"
      "<p dur='1s' region='c'>chained</p>"
      "<p dur='1s' style='place' origin='5% 6%' "
      "writingMode='lrtb'>inline</p>"
      "</div><div style='horizontal'><p dur='1s'>inherited</p></div>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 7U);
  const auto& vertical = parsed->text_cues[0];
  EXPECT_EQ(vertical.region, "a");
  EXPECT_TRUE(vertical.vertical);
  EXPECT_FALSE(vertical.vertical_growing_right);
  EXPECT_DOUBLE_EQ(vertical.position, 25);
  EXPECT_DOUBLE_EQ(vertical.line, 15);
  EXPECT_FALSE(vertical.snap_to_lines);
  EXPECT_EQ(vertical.position_alignment, "line-left");
  EXPECT_EQ(vertical.line_alignment, "start");
  EXPECT_FALSE(parsed->text_cues[1].vertical);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].position, 60);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].line, 70);
  EXPECT_TRUE(parsed->text_cues[2].vertical);
  EXPECT_TRUE(parsed->text_cues[2].vertical_growing_right);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].position, 20);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].line, 10);
  EXPECT_EQ(parsed->text_cues[3].region, "missing");
  EXPECT_DOUBLE_EQ(parsed->text_cues[3].position, 50);
  EXPECT_TRUE(parsed->text_cues[3].snap_to_lines);
  EXPECT_TRUE(parsed->text_cues[4].vertical);
  EXPECT_DOUBLE_EQ(parsed->text_cues[4].position, 40);
  EXPECT_DOUBLE_EQ(parsed->text_cues[4].line, 30);
  EXPECT_FALSE(parsed->text_cues[5].vertical);
  EXPECT_FALSE(parsed->text_cues[5].vertical_growing_right);
  EXPECT_DOUBLE_EQ(parsed->text_cues[5].position, 5);
  EXPECT_DOUBLE_EQ(parsed->text_cues[5].line, 6);
  EXPECT_FALSE(parsed->text_cues[6].vertical);
  EXPECT_DOUBLE_EQ(parsed->text_cues[6].position, 15);
  EXPECT_DOUBLE_EQ(parsed->text_cues[6].line, 25);
}

TEST(TtmlParserTest, ResolvesNestedRegionStylesBeforeInlineStyles) {
  const auto parsed = ParseTtml(
      "<tt><head><styling>"
      "<style xml:id='base' origin='10% 20%' writingMode='lrtb'/>"
      "<style xml:id='nested' origin='30% 40%' writingMode='tbrl'/>"
      "</styling><layout>"
      "<region xml:id='r' style='base' writingMode='lrtb'>"
      "<style style='nested'/><style origin='50% 60%'/>"
      "</region><region xml:id='r2' style='base'>"
      "<style style='nested'/></region></layout></head>"
      "<body region='r'><p dur='1s'>x</p>"
      "<p dur='1s' region='r2'>y</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const auto& cue = parsed->text_cues.front();
  EXPECT_FALSE(cue.vertical);
  EXPECT_DOUBLE_EQ(cue.position, 50);
  EXPECT_DOUBLE_EQ(cue.line, 60);
  const auto& nested = parsed->text_cues.back();
  EXPECT_TRUE(nested.vertical);
  EXPECT_DOUBLE_EQ(nested.position, 40);
  EXPECT_DOUBLE_EQ(nested.line, 30);
}

TEST(TtmlParserTest, ValidatesSupportedRegionOriginsAndWritingModes) {
  for (const std::string_view origin :
       {"", "10px 20px", "10% 20px", "10% 20% 30%", "nan% 20%", "1e2% 20%",
        "10%20%", "10.% 20%"}) {
    const auto parsed = ParseTtml(
        "<tt><head><layout><region xml:id='r' origin='" + std::string(origin) +
        "' writingMode='tbrl-invalid'/></layout></head>"
        "<body region='r'><p dur='1s'>x</p></body></tt>");
    ASSERT_TRUE(parsed.ok()) << origin << ": " << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U);
    EXPECT_DOUBLE_EQ(parsed->text_cues[0].position, 50) << origin;
    EXPECT_TRUE(parsed->text_cues[0].snap_to_lines) << origin;
    EXPECT_FALSE(parsed->text_cues[0].vertical);
  }
  const auto parsed = ParseTtml(
      "<tt><head><layout><region xml:id='r' origin='-.5% +120.5%' "
      "writingMode='tb-lr'/></layout></head><body region='r'>"
      "<p dur='1s'>x</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_TRUE(parsed->text_cues[0].vertical);
  EXPECT_TRUE(parsed->text_cues[0].vertical_growing_right);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].position, 100);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].line, 0);
  for (const std::string_view mode : {"tb", "tbrl", "tb-rl"}) {
    const auto growing_left = ParseTtml(
        "<tt><head><layout><region xml:id='r' writingMode='" +
        std::string(mode) +
        "'/></layout></head><body region='r'><p dur='1s'>x</p></body></tt>");
    ASSERT_TRUE(growing_left.ok()) << mode << ": " << growing_left.status();
    ASSERT_EQ(growing_left->text_cues.size(), 1U);
    EXPECT_TRUE(growing_left->text_cues[0].vertical) << mode;
    EXPECT_FALSE(growing_left->text_cues[0].vertical_growing_right) << mode;
  }
}

TEST(TtmlParserTest, ResolvesMixedUnitOriginsAgainstRootPixelExtent) {
  const auto parsed = ParseTtml(
      "<tt tts:extent='400px 200px'><head><layout>"
      "<region xml:id='r' tts:origin='100px 60%' tts:writingMode='tbrl' "
      "tts:extent='20px 30px'/></layout></head><body region='r'>"
      "<p dur='1s'>mixed</p><p dur='1s' tts:origin='-10px 300px'>clamped</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const auto& mixed = parsed->text_cues[0];
  EXPECT_TRUE(mixed.vertical);
  EXPECT_FALSE(mixed.snap_to_lines);
  EXPECT_DOUBLE_EQ(mixed.position, 60);
  EXPECT_DOUBLE_EQ(mixed.line, 25);
  EXPECT_DOUBLE_EQ(mixed.size, 15);
  const auto& clamped = parsed->text_cues[1];
  EXPECT_FALSE(clamped.snap_to_lines);
  EXPECT_DOUBLE_EQ(clamped.position, 100);
  EXPECT_DOUBLE_EQ(clamped.line, 0);
}

TEST(TtmlParserTest, AppliesOnlyTheRegionsInlineExtent) {
  const auto parsed = ParseTtml(
      "<tt tts:extent='400px 200px'><head><styling>"
      "<style xml:id='base' tts:extent='50% 30%'/>"
      "<style xml:id='chained' style='base'/>"
      "</styling><layout>"
      "<region xml:id='mixed' style='chained' tts:writingMode='tbrl'>"
      "<style tts:extent='100px 40%'/></region>"
      "<region xml:id='full' style='chained' tts:extent='auto'/>"
      "<region xml:id='invalid' style='chained' tts:extent='20% -25%'/>"
      "<region xml:id='large' tts:extent='250% 50%'/>"
      "</layout></head><body region='mixed'><div>"
      "<p dur='1s'>vertical</p>"
      "<p dur='1s' tts:writingMode='lrtb' tts:extent='75% 75%'>horizontal</p>"
      "<p dur='1s' region='full'>auto</p>"
      "<p dur='1s' region='invalid'>invalid override</p>"
      "<p dur='1s' region='large'>clamped</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].size, 40);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].size, 25);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].size, 100);
  EXPECT_DOUBLE_EQ(parsed->text_cues[3].size, 50);
  EXPECT_DOUBLE_EQ(parsed->text_cues[4].size, 100);
  for (const auto& cue : parsed->text_cues) {
    EXPECT_TRUE(cue.size_is_region_extent);
  }
}

player::TextCue PaddedCue(const std::string& root_attributes,
                          const std::string& region_attributes) {
  const auto parsed = ParseTtml(
      "<tt " + root_attributes + "><head><layout><region xml:id='r' " +
      region_attributes +
      "/></layout></head><body><div><p dur='1s' region='r'>text</p></div>"
      "</body></tt>");
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->text_cues.size(), 1U);
  return parsed->text_cues.empty() ? player::TextCue{}
                                   : parsed->text_cues.front();
}

TEST(TtmlParserTest, InsetsTheCueByPixelPaddingInTheRegion) {
  const auto cue = PaddedCue("tts:extent='400px 200px'",
                             "tts:origin='10% 20%' tts:extent='50% 50%' "
                             "tts:padding='20px 40px'");
  EXPECT_DOUBLE_EQ(cue.position, 20);
  EXPECT_DOUBLE_EQ(cue.line, 30);
  EXPECT_DOUBLE_EQ(cue.size, 30);
  EXPECT_EQ(cue.line_alignment, "start");
  EXPECT_EQ(cue.position_alignment, "line-left");
  EXPECT_FALSE(cue.snap_to_lines);
}

TEST(TtmlParserTest, InsetsTheCueByCellPaddingAtTheCellResolution) {
  const auto cue = PaddedCue("ttp:cellResolution='20 10'",
                             "tts:origin='0% 0%' tts:padding='1c 2c'");
  EXPECT_DOUBLE_EQ(cue.line, 10);
  EXPECT_DOUBLE_EQ(cue.position, 10);
  EXPECT_DOUBLE_EQ(cue.size, 80);
}

TEST(TtmlParserTest, InsetsTheCueByPercentagesOfTheRegionExtent) {
  const auto cue = PaddedCue(
      "", "tts:origin='10% 10%' tts:extent='50% 40%' tts:padding='10% 20%'");
  EXPECT_DOUBLE_EQ(cue.line, 14);
  EXPECT_DOUBLE_EQ(cue.position, 20);
  EXPECT_DOUBLE_EQ(cue.size, 30);
}

TEST(TtmlParserTest, ScalesEmPaddingByTheRegionFontSizeAndAspectRatio) {
  const auto cue =
      PaddedCue("tts:extent='400px 200px' ttp:cellResolution='40 20'",
                "tts:origin='0% 0%' tts:fontSize='2c' tts:padding='1em'");
  EXPECT_DOUBLE_EQ(cue.line, 10);
  EXPECT_DOUBLE_EQ(cue.position, 5);
  EXPECT_DOUBLE_EQ(cue.size, 90);
}

TEST(TtmlParserTest, MapsPaddingEdgesThroughTheInlineDirection) {
  const auto left_to_right =
      PaddedCue("", "tts:origin='0% 0%' tts:padding='1% 2% 3% 4%'");
  EXPECT_DOUBLE_EQ(left_to_right.line, 1);
  EXPECT_DOUBLE_EQ(left_to_right.position, 4);
  EXPECT_DOUBLE_EQ(left_to_right.size, 94);
  const auto right_to_left = PaddedCue(
      "",
      "tts:origin='0% 0%' tts:writingMode='rltb' tts:padding='1% 2% 3% 4%'");
  EXPECT_DOUBLE_EQ(right_to_left.line, 1);
  EXPECT_DOUBLE_EQ(right_to_left.position, 2);
  EXPECT_DOUBLE_EQ(right_to_left.size, 94);
}

TEST(TtmlParserTest, ExpandsOneTwoAndThreeValuePadding) {
  const auto one = PaddedCue("", "tts:origin='0% 0%' tts:padding='5%'");
  EXPECT_DOUBLE_EQ(one.position, 5);
  EXPECT_DOUBLE_EQ(one.size, 90);
  const auto two = PaddedCue("", "tts:origin='0% 0%' tts:padding='1% 6%'");
  EXPECT_DOUBLE_EQ(two.line, 1);
  EXPECT_DOUBLE_EQ(two.position, 6);
  EXPECT_DOUBLE_EQ(two.size, 88);
  const auto three = PaddedCue("", "tts:origin='0% 0%' tts:padding='1% 6% 2%'");
  EXPECT_DOUBLE_EQ(three.position, 6);
  EXPECT_DOUBLE_EQ(three.size, 88);
}

TEST(TtmlParserTest, KeepsPaddingInsideTheDisplayAlignedBlock) {
  const std::string region =
      "tts:origin='0% 50%' tts:extent='100% 50%' tts:padding='10%' ";
  const auto after = PaddedCue("", region + "tts:displayAlign='after'");
  EXPECT_EQ(after.line_alignment, "end");
  EXPECT_DOUBLE_EQ(after.line, 95);
  EXPECT_DOUBLE_EQ(after.position, 10);
  const auto middle = PaddedCue("", region + "tts:displayAlign='center'");
  EXPECT_EQ(middle.line_alignment, "center");
  EXPECT_DOUBLE_EQ(middle.line, 75);
}

TEST(TtmlParserTest, IgnoresPaddingItCannotResolve) {
  for (const char* region : {
           "tts:origin='5% 5%' tts:padding='1% 2% 3% 4% 5%'",
           "tts:origin='5% 5%' tts:padding='wide'",
           "tts:origin='5% 5%' tts:padding='-1%'",
           "tts:origin='5% 5%' tts:padding='10px'",
           "tts:origin='5% 5%' tts:padding='1em'",
           "tts:origin='5% 5%' tts:padding='0% 0px'",
           "tts:origin='5% 5%' tts:padding='1%' tts:writingMode='tbrl'",
       }) {
    const auto cue = PaddedCue("", region);
    EXPECT_DOUBLE_EQ(cue.position, 5) << region;
    EXPECT_DOUBLE_EQ(cue.line, 5) << region;
    EXPECT_DOUBLE_EQ(cue.size, 100) << region;
    EXPECT_EQ(cue.position_alignment, "line-left") << region;
  }
}

TEST(TtmlParserTest, ClampsPaddingThatLeavesNoContentBox) {
  const auto cue = PaddedCue(
      "", "tts:origin='0% 0%' tts:padding='60%' tts:extent='100% 50%'");
  EXPECT_DOUBLE_EQ(cue.size, 0);
  EXPECT_DOUBLE_EQ(cue.position, 60);
  EXPECT_DOUBLE_EQ(cue.line, 30);
}

TEST(TtmlParserTest, ReportsTheRegionRectangleAndItsBackground) {
  const auto cue = PaddedCue("tts:extent='400px 200px'",
                             "tts:origin='40px 20px' tts:extent='50% 25%' "
                             "tts:backgroundColor='#ff0000' tts:padding='5%'");
  EXPECT_TRUE(cue.has_region_box);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 10);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 10);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 50);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 25);
  EXPECT_TRUE(cue.has_region_background);
  EXPECT_EQ(cue.region_background_argb, 0xFFFF0000U);
}

TEST(TtmlParserTest, DefaultsTheRegionRectangleToTheWholeFrame) {
  const auto cue = PaddedCue("", "tts:backgroundColor='#00ff0080'");
  EXPECT_TRUE(cue.has_region_box);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 0);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 0);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 100);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 100);
  EXPECT_EQ(cue.region_background_argb, 0x8000FF00U);
}

TEST(TtmlParserTest, ClipsTheRegionRectangleToTheFrame) {
  const auto cue = PaddedCue("",
                             "tts:origin='80% 90%' tts:extent='60% 50%' "
                             "tts:backgroundColor='white'");
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 20);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 10);
}

TEST(TtmlParserTest, ScalesTheRegionBackgroundByTheRegionOpacity) {
  const auto cue =
      PaddedCue("", "tts:backgroundColor='#ff000080' tts:opacity='0.5'");
  EXPECT_TRUE(cue.has_region_background);
  EXPECT_EQ(cue.region_background_argb, 0x40FF0000U);
}

TEST(TtmlParserTest, SkipsRegionBackgroundsThatPaintNothing) {
  EXPECT_FALSE(
      PaddedCue("", "tts:backgroundColor='transparent'").has_region_background);
  EXPECT_FALSE(PaddedCue("", "tts:backgroundColor='red' tts:opacity='0'")
                   .has_region_background);
  EXPECT_FALSE(PaddedCue("", "tts:extent='50% 50%'").has_region_background);
}

TEST(TtmlParserTest, DropsTheBackgroundOfAHiddenRegion) {
  const auto parsed = ParseTtml(
      "<tt><head><layout><region xml:id='r' tts:backgroundColor='red' "
      "tts:visibility='hidden'/></layout></head><body><div>"
      "<p dur='1s' region='r'><span tts:visibility='visible'>shown</span></p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_TRUE(parsed->text_cues.front().has_region_box);
  EXPECT_FALSE(parsed->text_cues.front().has_region_background);
}

TEST(TtmlParserTest, KeepsTheRegionBackgroundOffTheRunsAndOutOfOtherRegions) {
  const auto parsed = ParseTtml(
      "<tt><head><layout>"
      "<region xml:id='a' tts:backgroundColor='red'/>"
      "<region xml:id='b'/></layout></head><body><div>"
      "<p dur='1s' region='a'>one</p><p dur='1s' region='b'>two</p>"
      "<p dur='1s' region='missing'>three</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_TRUE(parsed->text_cues[0].has_region_background);
  EXPECT_FALSE(parsed->text_cues[0].runs.front().has_background_color);
  EXPECT_TRUE(parsed->text_cues[1].has_region_box);
  EXPECT_FALSE(parsed->text_cues[1].has_region_background);
  EXPECT_FALSE(parsed->text_cues[2].has_region_box);
  EXPECT_FALSE(parsed->text_cues[2].has_region_background);
}

player::TextCue LineHeightCue(const std::string& root_attributes,
                              const std::string& styling,
                              const std::string& paragraph_attributes,
                              const std::string& text = "text") {
  const auto parsed = ParseTtml(
      "<tt " + root_attributes + "><head><styling>" + styling +
      "</styling><layout><region xml:id='r' tts:fontSize='1c'/></layout>"
      "</head><body><div><p dur='1s' region='r' " +
      paragraph_attributes + ">" + text + "</p></div></body></tt>");
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->text_cues.size(), 1U);
  return parsed->text_cues.empty() ? player::TextCue{}
                                   : parsed->text_cues.front();
}

TEST(TtmlParserTest, ResolvesLineHeightAgainstTheFrameHeight) {
  const auto pixels =
      LineHeightCue("tts:extent='640px 480px'", "", "tts:lineHeight='30px'");
  EXPECT_DOUBLE_EQ(pixels.line_height, 6.25);
  EXPECT_DOUBLE_EQ(pixels.font_size_basis_height, 100);
  const auto cells =
      LineHeightCue("ttp:cellResolution='32 20'", "", "tts:lineHeight='2c'");
  EXPECT_DOUBLE_EQ(cells.line_height, 10);
}

TEST(TtmlParserTest, ResolvesRelativeLineHeightAgainstTheParagraphFontSize) {
  const auto percent = LineHeightCue("ttp:cellResolution='32 20'", "",
                                     "tts:fontSize='2c' tts:lineHeight='125%'");
  EXPECT_DOUBLE_EQ(percent.line_height, 12.5);
  const auto em = LineHeightCue("ttp:cellResolution='32 20'", "",
                                "tts:fontSize='2c' tts:lineHeight='1.5em'");
  EXPECT_DOUBLE_EQ(em.line_height, 15);
  const auto default_size =
      LineHeightCue("ttp:cellResolution='32 20'", "", "tts:lineHeight='200%'");
  EXPECT_DOUBLE_EQ(default_size.line_height, 10);
}

TEST(TtmlParserTest, InheritsAndResetsLineHeight) {
  const std::string styling =
      "<style xml:id='tall' tts:lineHeight='10%'/>"
      "<style xml:id='plain' tts:lineHeight='normal'/>";
  const auto parsed = ParseTtml(
      "<tt><head><styling>" + styling +
      "</styling><layout><region xml:id='r' style='tall'/></layout></head>"
      "<body style='tall'><div><p dur='1s'>body</p>"
      "<p dur='1s' style='plain'>plain</p>"
      "<p dur='1s' region='r'>region</p>"
      "<p dur='1s' region='r' style='plain'>region "
      "plain</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 4U);
  EXPECT_NEAR(parsed->text_cues[0].line_height, 0.6666666667, 1e-9);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].line_height, 0);
  EXPECT_NEAR(parsed->text_cues[2].line_height, 0.6666666667, 1e-9);
  EXPECT_DOUBLE_EQ(parsed->text_cues[3].line_height, 0);
}

TEST(TtmlParserTest, IgnoresLineHeightItCannotResolve) {
  for (const char* value : {"normal", "bad", "-5%", "0%", "30px", "1 2"}) {
    const auto cue =
        LineHeightCue("", "", std::string("tts:lineHeight='") + value + "'");
    EXPECT_DOUBLE_EQ(cue.line_height, 0) << value;
  }
}

TEST(TtmlParserTest, IgnoresLineHeightOnSpans) {
  const auto cue =
      LineHeightCue("", "", "", "<span tts:lineHeight='20%'>spanned</span>");
  EXPECT_DOUBLE_EQ(cue.line_height, 0);
}

TEST(TtmlParserTest, AnchorsTheBlockToTheRegionsDisplayAlign) {
  const auto parsed = ParseTtml(
      "<tt tts:extent='400px 200px'><head><styling>"
      "<style xml:id='after' tts:displayAlign='after'/></styling><layout>"
      "<region xml:id='before' tts:origin='10% 20%' tts:extent='80% 50%'/>"
      "<region xml:id='middle' tts:origin='10% 20%' tts:extent='80% 50%' "
      "tts:displayAlign='center'/>"
      "<region xml:id='bottom' style='after' tts:origin='100px 40px' "
      "tts:extent='50% 25%'/>"
      "<region xml:id='bare' tts:displayAlign='after'/>"
      "<region xml:id='deep' tts:origin='0% 80%' tts:extent='100% 100%' "
      "tts:displayAlign='after'/>"
      "<region xml:id='upright' tts:origin='10% 10%' tts:extent='20% 80%' "
      "tts:writingMode='tbrl' tts:displayAlign='after'/>"
      "</layout></head><body><div>"
      "<p dur='1s' region='before'>before</p>"
      "<p dur='1s' region='middle'>middle</p>"
      "<p dur='1s' region='bottom'>bottom</p>"
      "<p dur='1s' region='bare'>bare</p>"
      "<p dur='1s' region='deep'>deep</p>"
      "<p dur='1s' region='upright'>upright</p>"
      "<p dur='1s' region='middle' tts:displayAlign='after'>content</p>"
      "<p dur='1s' region='bottom' tts:origin='0% 0%'>moved</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 8U);
  const auto& cues = parsed->text_cues;
  EXPECT_EQ(cues[0].line_alignment, "start");
  EXPECT_DOUBLE_EQ(cues[0].line, 20);
  EXPECT_EQ(cues[1].line_alignment, "center");
  EXPECT_DOUBLE_EQ(cues[1].line, 45);
  EXPECT_DOUBLE_EQ(cues[1].position, 10);
  EXPECT_FALSE(cues[1].snap_to_lines);
  EXPECT_EQ(cues[2].line_alignment, "end");
  EXPECT_DOUBLE_EQ(cues[2].line, 45);
  EXPECT_DOUBLE_EQ(cues[2].position, 25);
  EXPECT_EQ(cues[3].line_alignment, "end");
  EXPECT_DOUBLE_EQ(cues[3].line, 100);
  EXPECT_DOUBLE_EQ(cues[3].position, 0);
  EXPECT_FALSE(cues[3].snap_to_lines);
  EXPECT_EQ(cues[4].line_alignment, "end");
  EXPECT_DOUBLE_EQ(cues[4].line, 100);
  EXPECT_TRUE(cues[5].vertical);
  EXPECT_EQ(cues[5].line_alignment, "start");
  EXPECT_DOUBLE_EQ(cues[5].line, 10);
  EXPECT_EQ(cues[6].line_alignment, "center");
  EXPECT_DOUBLE_EQ(cues[6].line, 45);
  EXPECT_EQ(cues[7].line_alignment, "end");
  EXPECT_DOUBLE_EQ(cues[7].line, 25);
  EXPECT_DOUBLE_EQ(cues[7].position, 0);
}

TEST(TtmlParserTest, AnchorsRegionCuesWithoutAnOriginToTheRegionsBeforeEdge) {
  const auto parsed = ParseTtml(
      "<tt><head><layout>"
      "<region xml:id='full' tts:extent='100% 100%'/>"
      "<region xml:id='before' tts:extent='80% 30%' tts:displayAlign='before'/>"
      "</layout></head><body><div>"
      "<p dur='1s' region='full'>full</p>"
      "<p dur='1s' region='before'>before</p>"
      "<p dur='1s'>unplaced</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  for (std::size_t index = 0; index < 2; ++index) {
    const auto& cue = parsed->text_cues[index];
    EXPECT_FALSE(cue.snap_to_lines) << index;
    EXPECT_EQ(cue.line_alignment, "start") << index;
    EXPECT_EQ(cue.position_alignment, "line-left") << index;
    EXPECT_DOUBLE_EQ(cue.line, 0) << index;
    EXPECT_DOUBLE_EQ(cue.position, 0) << index;
  }
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].size, 80);
  EXPECT_TRUE(parsed->text_cues[2].snap_to_lines);
  EXPECT_EQ(parsed->text_cues[2].position_alignment, "center");
}

TEST(TtmlParserTest, RequiresPositivePixelExtentForPixelOrigins) {
  for (const std::string_view extent :
       {"auto", "400px 0px", "-400px 200px", "400px 100%", "400px 200px 1px"}) {
    const auto parsed =
        ParseTtml("<tt tts:extent='" + std::string(extent) +
                  "'><body><p dur='1s' tts:origin='100px 10%'>pixel</p>"
                  "<p dur='1s' tts:origin='0% 0%'>percentage</p></body></tt>");
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 2U);
    EXPECT_TRUE(parsed->text_cues[0].snap_to_lines) << extent;
    EXPECT_FALSE(parsed->text_cues[1].snap_to_lines) << extent;
    EXPECT_DOUBLE_EQ(parsed->text_cues[1].position, 0) << extent;
    EXPECT_DOUBLE_EQ(parsed->text_cues[1].line, 0) << extent;
  }
}

TEST(TtmlParserTest, RequiresRootPixelDimensionsForPixelRegionExtents) {
  const auto parsed = ParseTtml(
      "<tt><head><layout><region xml:id='r' tts:extent='100px 40%'/>"
      "</layout></head><body region='r'><p dur='1s'>default</p></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].size, 100);
}

TEST(TtmlParserTest, RejectsInvalidRegionStyleReferencesAndDuplicateIds) {
  for (const std::string_view input :
       {"<tt><head><layout><region xml:id='r' style='missing'/></layout>"
        "</head><body><p dur='1s'>x</p></body></tt>",
        "<tt><head><layout><region xml:id='r'><style style='missing'/>"
        "</region></layout></head><body><p dur='1s'>x</p></body></tt>",
        "<tt><head><layout><region xml:id='r'/><region xml:id='r'/>"
        "</layout></head><body><p dur='1s'>x</p></body></tt>"}) {
    const auto parsed = ParseTtml(input);
    ASSERT_FALSE(parsed.ok());
    EXPECT_EQ(parsed.status().code(), absl::StatusCode::kDataLoss);
  }
}

TEST(TtmlParserTest, AppliesFrameRateMultiplierToClockTime) {
  constexpr std::string_view input =
      "<tt ttp:frameRate='30' ttp:frameRateMultiplier=' \t1000 \r\n1001\t '>"
      "<body><div><p begin='00:00:01:15' dur='30f'>x</p></div></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_NEAR(parsed->text_cues[0].start_time, 1.5005, 0.000001);
  EXPECT_NEAR(parsed->text_cues[0].end_time, 2.5015, 0.000001);
}

TEST(TtmlParserTest, ValidatesClockTimeSyntaxAndRanges) {
  for (const std::string_view value :
       {"0:00:00", "00:0:00", "00:00:0", "-1:00:00", "00:+1:00", "00:00:1e1",
        "00:00:01.", "00:00:01.5:01", "00:00:01:1", "00:60:00", "00:00:61",
        "00:00:60.1", "00:00:60.0000000000000000001", "00:00:01:30",
        "00:00:01:01.", "00:00:01:01.1"}) {
    for (const std::string_view attribute : {"begin", "end", "dur"}) {
      const auto parsed = ParseTtml(
          "<tt><body><p " + std::string(attribute) + "='" + std::string(value) +
          (attribute == "begin" ? "' dur='2s" : "' begin='0s") +
          "'>x</p></body></tt>");
      EXPECT_FALSE(parsed.ok()) << attribute << "=" << value;
    }
  }
}

TEST(TtmlParserTest, ResolvesClockFramesAndSubframes) {
  const auto parsed = ParseTtml(
      "<tt frameRate='30' frameRateMultiplier='1000 1001' subFrameRate='4'>"
      "<body><p begin='00:00:01:29.3' dur='00:00:00.5'>x</p>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_NEAR(parsed->text_cues[0].start_time, 1.0 + (29.75 / (30.0 / 1.001)),
              0.000001);
  EXPECT_NEAR(parsed->text_cues[0].end_time, 1.5 + (29.75 / (30.0 / 1.001)),
              0.000001);
  EXPECT_FALSE(ParseTtml("<tt frameRate='30' frameRateMultiplier='2 1' "
                         "subFrameRate='4'><body><p begin='00:00:00:30.0' "
                         "dur='1s'>x</p></body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt subFrameRate='4'><body><p "
                         "begin='00:00:00:01.4' dur='1s'>x</p></body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt subFrameRate='0'/>").ok());
  const auto default_subframes = ParseTtml(
      "<tt><body><p begin='00:00:00:01.0' dur='1s'>x</p></body></tt>");
  ASSERT_TRUE(default_subframes.ok()) << default_subframes.status();
  ASSERT_EQ(default_subframes->text_cues.size(), 1U);
  EXPECT_NEAR(default_subframes->text_cues[0].start_time, 1.0 / 30.0, 0.000001);
  const auto high_rate = ParseTtml(
      "<tt frameRate='120'><body><p begin='00:00:00:100' "
      "dur='1s'>x</p></body></tt>");
  ASSERT_TRUE(high_rate.ok()) << high_rate.status();
  ASSERT_EQ(high_rate->text_cues.size(), 1U);
  EXPECT_NEAR(high_rate->text_cues[0].start_time, 100.0 / 120.0, 0.000001);
}

TEST(TtmlParserTest, RejectsInvalidFrameRateMultipliers) {
  constexpr std::string_view prefix = "<tt ttp:frameRateMultiplier='";
  constexpr std::string_view suffix =
      "'><body><div><p begin='0s' dur='1s'>x</p></div></body></tt>";
  EXPECT_FALSE(
      ParseTtml(std::string(prefix) + "0 1001" + std::string(suffix)).ok());
  EXPECT_FALSE(
      ParseTtml(std::string(prefix) + "1000 2.5" + std::string(suffix)).ok());
  EXPECT_FALSE(
      ParseTtml(std::string(prefix) + "1000.0 1001" + std::string(suffix))
          .ok());
  EXPECT_FALSE(
      ParseTtml(std::string(prefix) + "1000 1001 extra" + std::string(suffix))
          .ok());
}

TEST(TtmlParserTest, RejectsExternalEntityPayloads) {
  constexpr std::string_view input =
      "<!DOCTYPE tt [<!ENTITY x SYSTEM 'file:///etc/passwd'>]>"
      "<tt><body><div><p begin='0s' dur='1s'>&x;</p></div></body></tt>";
  const auto parsed = ParseTtml(input);
  ASSERT_FALSE(parsed.ok());
  EXPECT_EQ(parsed.status().code(), absl::StatusCode::kDataLoss);
}

TEST(TtmlParserTest, RejectsBillionLaughsPayload) {
  constexpr std::string_view input =
      "<!DOCTYPE tt [<!ENTITY a 'ha'><!ENTITY b '&a;&a;&a;&a;'>]>"
      "<tt><body><div><p begin='0s' dur='1s'>&b;</p></div></body></tt>";
  EXPECT_FALSE(ParseTtml(input).ok());
}

TEST(TtmlParserTest, EnforcesDocumentAndDepthLimits) {
  TtmlParserOptions options;
  options.max_document_bytes = 8;
  EXPECT_FALSE(ParseTtml("<tt><body/></tt>", options).ok());
  options.max_document_bytes = 1024;
  options.max_depth = 2;
  EXPECT_FALSE(ParseTtml("<tt><body><div/></body></tt>", options).ok());
  options.max_depth = 64;
  options.max_cues = 1;
  EXPECT_FALSE(ParseTtml("<tt><body><div><p begin='0s' dur='1s'>a</p>"
                         "<p begin='1s' dur='1s'>b</p></div></body></tt>",
                         options)
                   .ok());
}

TEST(TtmlParserTest, AppliesSampleTimeOffset) {
  constexpr std::string_view input =
      "<tt><body><div><p begin='1s' dur='2s'>x</p></div></body></tt>";
  TtmlParserOptions options;
  options.sample_time_offset = 8.0;
  const auto parsed = ParseTtml(input, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 9.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 11.0);
}

std::string RunText(const player::TextCue& cue) {
  std::string text;
  for (const auto& run : cue.runs) {
    text += run.text;
  }
  return text;
}

TEST(TtmlParserTest, ChainsSequenceChildrenFromThePreviousEnd) {
  const auto parsed = ParseTtml(
      "<tt><body><div timeContainer='seq' begin='1s'>"
      "<p dur='2s'>a</p><p begin='1s' dur='2s'>b</p><p end='1s'>c</p>"
      "</div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 1.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 3.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].start_time, 4.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].end_time, 6.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].start_time, 6.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].end_time, 7.0);
}

TEST(TtmlParserTest, EndsSequenceContainersAtTheirLastChild) {
  const auto parsed = ParseTtml(
      "<tt><body><div timeContainer='seq'>"
      "<p dur='2s'>a</p><p dur='3s'>b</p></div>"
      "<div><p begin='5s' dur='1s'>c</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].start_time, 2.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].end_time, 5.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].start_time, 5.0);
}

TEST(TtmlParserTest, SplitsAParagraphAtTimedSpans) {
  const auto parsed = ParseTtml(
      "<tt><body><div><p begin='1s' dur='6s'>"
      "<span end='2s'>one</span> <span begin='1s' end='5s'>two</span> "
      "<span begin='3s'>three</span></p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 5U);
  const std::array<std::pair<double, double>, 5> times = {
      {{1.0, 2.0}, {2.0, 3.0}, {3.0, 4.0}, {4.0, 6.0}, {6.0, 7.0}}};
  const std::array<std::string_view, 5> texts = {"one", "one two", "two",
                                                 "two three", "three"};
  for (std::size_t index = 0; index < times.size(); ++index) {
    EXPECT_DOUBLE_EQ(parsed->text_cues.at(index).start_time,
                     times.at(index).first);
    EXPECT_DOUBLE_EQ(parsed->text_cues.at(index).end_time,
                     times.at(index).second);
    EXPECT_EQ(RunText(parsed->text_cues.at(index)), texts.at(index));
  }
  EXPECT_NE(parsed->text_cues[0].id, parsed->text_cues[1].id);
}

TEST(TtmlParserTest, DerivesAParagraphEndFromItsTimedContent) {
  const auto parsed = ParseTtml(
      "<tt><body><div><p>\n <span begin='1s' end='3s'>a</span>\n"
      "</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 1.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 3.0);
  EXPECT_FALSE(
      ParseTtml("<tt><body><div><p begin='1s'>a</p></div></body></tt>").ok());
}

TEST(TtmlParserTest, NeverShowsTextDirectlyInASequenceParagraph) {
  const auto parsed = ParseTtml(
      "<tt><body><div><p timeContainer='seq' dur='4s'>lost<br/>"
      "<span dur='1s'>one</span><span dur='1s'>two</span></p></div>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  EXPECT_EQ(RunText(parsed->text_cues[0]), "one");
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].start_time, 1.0);
  EXPECT_EQ(RunText(parsed->text_cues[1]), "two");
}

TEST(TtmlParserTest, SkipsParagraphsBeyondTheirContainerEnd) {
  const auto parsed = ParseTtml(
      "<tt><body><div dur='1s'><p begin='2s' dur='1s'>late</p>"
      "<p end='1s'>on time</p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(RunText(parsed->text_cues[0]), "on time");
  EXPECT_FALSE(
      ParseTtml("<tt><body><p begin='2s' end='1s'>x</p></body></tt>").ok());
}

TEST(TtmlParserTest, BoundsTheWorkOfManyTimedSpans) {
  std::string input = "<tt><body><div><p dur='2000s'>";
  for (int index = 0; index < 700; ++index) {
    input += "<span begin='" + std::to_string(index) + "s'>w</span>";
  }
  input += "</p></div></body></tt>";
  EXPECT_FALSE(ParseTtml(input).ok());
}

TEST(TtmlParserTest, RejectsInvalidContainerTimingAttributes) {
  EXPECT_FALSE(ParseTtml("<tt><body><div><p dur='1s'><span begin='soon'>x"
                         "</span></p></div></body></tt>")
                   .ok());
  EXPECT_FALSE(ParseTtml("<tt><body timeContainer='seq'><div end='later'>"
                         "<p dur='1s'>x</p></div></body></tt>")
                   .ok());
}

std::string Namespaced(std::string_view head, std::string_view body,
                       std::string_view root_attributes = "") {
  return "<tt xmlns='http://www.w3.org/ns/ttml' "
         "xmlns:tts='http://www.w3.org/ns/ttml#styling' "
         "xmlns:ttm='http://www.w3.org/ns/ttml#metadata' "
         "xmlns:f='urn:example:foreign' " +
         std::string(root_attributes) + "><head>" + std::string(head) +
         "</head><body>" + std::string(body) + "</body></tt>";
}

std::string Text(const player::TextCue& cue) {
  std::string text;
  for (const auto& run : cue.runs) {
    text += run.text;
  }
  return text;
}

TEST(TtmlParserTest, IgnoresElementsFromForeignNamespaces) {
  const auto parsed = ParseTtml(Namespaced(
      "",
      "<div><p dur='1s'>a<f:span>no<span>nor this</span></f:span>b<f:br/>c"
      "<metadata><f:x>no</f:x><title>no</title></metadata>"
      "<ttm:title>no</ttm:title><x:y xmlns:x='urn:other'>no</x:y>"
      "<span xmlns='urn:other'>no</span>d<br/>e</p>"
      "<f:p dur='1s'>no</f:p></div><f:div><p dur='1s'>no</p></f:div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(Text(parsed->text_cues.front()), "abcd\ne");
}

TEST(TtmlParserTest, IgnoresAttributesFromForeignNamespaces) {
  const auto parsed = ParseTtml(Namespaced(
      "<layout><region xml:id='r' tts:origin='10% 20%' "
      "f:origin='50% 50%'/></layout>",
      "<div region='r' f:region='other' f:begin='9s' f:color='red'>"
      "<p dur='1s' f:style='missing' f:display='none'>text</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const player::TextCue& cue = parsed->text_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 0.0);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 10.0);
  EXPECT_FALSE(cue.runs.front().has_foreground_color);
}

TEST(TtmlParserTest, AcceptsAnyPrefixForTheTtmlNamespaces) {
  for (const std::string_view uri :
       {std::string_view("http://www.w3.org/ns/ttml"),
        std::string_view("http://www.w3.org/2006/10/ttaf1"),
        std::string_view("urn:example:dialect")}) {
    SCOPED_TRACE(uri);
    const std::string input =
        "<a:tt xmlns:a='" + std::string(uri) +
        "' xmlns:s='http://www.w3.org/ns/ttml#styling'><a:body><a:div>"
        "<a:p dur='1s' s:color='red'>x<a:br/>y</a:p></a:div></a:body></a:tt>";
    const auto parsed = ParseTtml(input);
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U);
    EXPECT_EQ(Text(parsed->text_cues.front()), "x\ny");
    EXPECT_EQ(parsed->text_cues.front().runs.front().foreground_argb,
              0xFFFF0000U);
  }
}

TEST(TtmlParserTest, ScopesNamespaceDeclarationsToTheirElement) {
  const auto parsed = ParseTtml(
      "<tt xmlns='http://www.w3.org/ns/ttml' xmlns:x='urn:foreign'><body>"
      "<div xmlns:x='http://www.w3.org/ns/ttml'><x:p dur='1s'>inner</x:p>"
      "</div><div xmlns:x='urn:foreign'/><x:div><p dur='1s'>no</p></x:div>"
      "</body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(Text(parsed->text_cues.front()), "inner");
}

TEST(TtmlParserTest, StillRejectsRepeatedAttributesInForeignNamespaces) {
  EXPECT_FALSE(
      ParseTtml(Namespaced("", "<div><p dur='1s' f:a='1' f:a='2'>x</p></div>"))
          .ok());
}

TEST(TtmlParserTest, AppliesInitialValuesBeneathSpecifiedStyles) {
  const auto parsed = ParseTtml(Namespaced(
      "<styling><initial tts:color='red' tts:fontStyle='italic'/>"
      "<initial tts:color='lime' tts:backgroundColor='blue'/>"
      "<initial tts:textAlign='center' tts:color='nonsense'/>"
      "<style xml:id='plain' tts:color='white' tts:fontStyle='normal'/>"
      "</styling><layout><region xml:id='r'/></layout>",
      "<div region='r'><p dur='1s'>initial</p>"
      "<p dur='1s' style='plain' tts:backgroundColor='black'>own</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const player::TextCue& initial = parsed->text_cues[0];
  EXPECT_EQ(initial.alignment, "center");
  EXPECT_TRUE(initial.runs.front().italic);
  EXPECT_EQ(initial.runs.front().foreground_argb, 0xFF00FF00U);
  EXPECT_EQ(initial.runs.front().background_argb, 0xFF0000FFU);
  EXPECT_EQ(initial.region_background_argb, 0xFF0000FFU);
  const auto& own = parsed->text_cues[1].runs.front();
  EXPECT_FALSE(own.italic);
  EXPECT_EQ(own.foreground_argb, 0xFFFFFFFFU);
  EXPECT_EQ(own.background_argb, 0xFF000000U);
}

TEST(TtmlParserTest, AppliesInitialValuesWithoutADeclaredRegion) {
  const auto parsed = ParseTtml(
      Namespaced("<styling><initial tts:color='red' tts:backgroundColor='blue' "
                 "tts:origin='10% 20%' tts:extent='50% 30%'/></styling>",
                 "<div><p dur='1s'>x</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const player::TextCue& cue = parsed->text_cues.front();
  EXPECT_EQ(cue.runs.front().foreground_argb, 0xFFFF0000U);
  EXPECT_DOUBLE_EQ(cue.position, 10.0);
  EXPECT_DOUBLE_EQ(cue.line, 20.0);
  EXPECT_DOUBLE_EQ(cue.size, 50.0);
  EXPECT_TRUE(cue.has_region_box);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 30.0);
}

TEST(TtmlParserTest, AppliesAnInitialDisplayOfNoneUntilOverridden) {
  const auto parsed = ParseTtml(
      "<tt><head><styling><initial display='none'/></styling><layout>"
      "<region id='r' display='auto'/></layout></head>"
      "<body display='auto'><div region='r' display='auto'>"
      "<p dur='1s'>no</p><p dur='1s' display='auto'>"
      "<span display='auto'>yes</span><span>no</span></p></div></body></tt>");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_EQ(Text(parsed->text_cues.front()), "yes");
}

TEST(TtmlParserTest, ScalesContentFontSizesFromTheRegionOrInitialSize) {
  const auto parsed = ParseTtml(Namespaced(
      "<styling><initial tts:fontSize='20rh'/></styling><layout>"
      "<region xml:id='a'/><region xml:id='b' tts:fontSize='10rh'/></layout>",
      "<div><p region='a' dur='1s' tts:fontSize='50%'>a</p>"
      "<p region='b' dur='1s' tts:fontSize='50%'>b</p>"
      "<p dur='1s' tts:fontSize='50%'>c</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].runs.front().font_size, 10.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].runs.front().font_size, 5.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[2].runs.front().font_size, 10.0);
}

struct Box {
  double x;
  double y;
  double width;
  double height;
};

void ExpectBox(std::string_view initial, std::string_view region,
               std::string_view root_attributes, const Box& expected) {
  SCOPED_TRACE(std::string(initial) + " | " + std::string(region));
  const auto parsed = ParseTtml(
      Namespaced("<styling><initial " + std::string(initial) +
                     "/></styling><layout><region xml:id='r' " +
                     std::string(region) + "/></layout>",
                 "<div region='r'><p dur='1s'>x</p></div>", root_attributes));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const player::TextCue& cue = parsed->text_cues.front();
  ASSERT_TRUE(cue.has_region_box);
  EXPECT_NEAR(cue.region_x_percent, expected.x, 1e-9);
  EXPECT_NEAR(cue.region_y_percent, expected.y, 1e-9);
  EXPECT_NEAR(cue.region_width_percent, expected.width, 1e-9);
  EXPECT_NEAR(cue.region_height_percent, expected.height, 1e-9);
}

TEST(TtmlParserTest, ResolvesRootRelativeRegionLengths) {
  ExpectBox("", "tts:origin='10rw 20rh' tts:extent='50rw 30rh'", "",
            {.x = 10.0, .y = 20.0, .width = 50.0, .height = 30.0});
  ExpectBox("", "tts:origin='10rh 20rw' tts:extent='50rh 30rw'",
            "tts:extent='640px 480px'",
            {.x = 7.5, .y = 80.0 / 3.0, .width = 37.5, .height = 40.0});
  ExpectBox("", "tts:origin='10rh 20rw' tts:extent='50rh 30rw'", "",
            {.x = 0.0, .y = 0.0, .width = 100.0, .height = 100.0});
  for (const std::string_view malformed :
       {std::string_view("tts:extent='50rx 30rh'"),
        std::string_view("tts:extent='rw rh'"),
        std::string_view("tts:extent='-5rw 30rh'"),
        std::string_view("tts:origin='10 rw 20rh'")}) {
    ExpectBox("", malformed, "",
              {.x = 0.0, .y = 0.0, .width = 100.0, .height = 100.0});
  }
}

TEST(TtmlParserTest, ResolvesPositionAgainstTheRegionExtent) {
  const std::string extent = "tts:extent='60% 20%' ";
  struct Case {
    std::string_view position;
    double x;
    double y;
  };
  constexpr std::array kCases{
      Case{.position = "center", .x = 20.0, .y = 40.0},
      Case{.position = "left", .x = 0.0, .y = 40.0},
      Case{.position = "right", .x = 40.0, .y = 40.0},
      Case{.position = "top", .x = 20.0, .y = 0.0},
      Case{.position = "bottom", .x = 20.0, .y = 80.0},
      Case{.position = "25%", .x = 10.0, .y = 40.0},
      Case{.position = "25% 75%", .x = 10.0, .y = 60.0},
      Case{.position = "bottom left", .x = 0.0, .y = 80.0},
      Case{.position = "left bottom", .x = 0.0, .y = 80.0},
      Case{.position = "center 25%", .x = 20.0, .y = 20.0},
      Case{.position = "25% center", .x = 10.0, .y = 40.0},
      Case{.position = "bottom 10% center", .x = 20.0, .y = 72.0},
      Case{.position = "center bottom 10%", .x = 20.0, .y = 72.0},
      Case{.position = "right 10% top", .x = 36.0, .y = 0.0},
      Case{.position = "top right 10%", .x = 36.0, .y = 0.0},
      Case{.position = "right 10rw bottom 5rh", .x = 30.0, .y = 75.0},
      Case{.position = "bottom 5rh left 10rw", .x = 10.0, .y = 75.0},
  };
  for (const Case& item : kCases) {
    ExpectBox("", extent + "tts:position='" + std::string(item.position) + "'",
              "", {.x = item.x, .y = item.y, .width = 60.0, .height = 20.0});
  }
  ExpectBox("", extent + "tts:position='-10% 120%'", "",
            {.x = 0.0, .y = 96.0, .width = 60.0, .height = 4.0});
  ExpectBox("", extent + "tts:position='left 64px top 48px'",
            "tts:extent='640px 480px'",
            {.x = 10.0, .y = 10.0, .width = 60.0, .height = 20.0});
}

TEST(TtmlParserTest, IgnoresMalformedPositions) {
  for (const std::string_view position :
       {std::string_view(""), std::string_view("10"),
        std::string_view("middle"), std::string_view("left right"),
        std::string_view("top 25%"), std::string_view("center 10% top"),
        std::string_view("25% left top"), std::string_view("left 1% right 1%"),
        std::string_view("center center center"),
        std::string_view("left 1% top 1% top"),
        std::string_view("48px 48px")}) {
    ExpectBox(
        "", "tts:extent='60% 20%' tts:position='" + std::string(position) + "'",
        "", {.x = 0.0, .y = 0.0, .width = 60.0, .height = 20.0});
  }
}

TEST(TtmlParserTest, ChoosesBetweenPositionAndOrigin) {
  const std::string extent = "tts:extent='60% 20%' ";
  ExpectBox("", extent + "tts:origin='1% 2%' tts:position='right bottom'", "",
            {.x = 40.0, .y = 80.0, .width = 60.0, .height = 20.0});
  ExpectBox("tts:position='right bottom'", extent + "tts:origin='1% 2%'", "",
            {.x = 1.0, .y = 2.0, .width = 60.0, .height = 20.0});
  ExpectBox("tts:origin='1% 2%'", extent + "tts:position='right bottom'", "",
            {.x = 40.0, .y = 80.0, .width = 60.0, .height = 20.0});
  ExpectBox("tts:position='right bottom'", extent, "",
            {.x = 40.0, .y = 80.0, .width = 60.0, .height = 20.0});
  ExpectBox("tts:origin='1% 2%' tts:extent='60% 20%'", "", "",
            {.x = 1.0, .y = 2.0, .width = 60.0, .height = 20.0});
}

TEST(TtmlParserTest, ResolvesRootRelativeTextLengths) {
  const auto parsed = ParseTtml(
      Namespaced("<layout><region xml:id='r' tts:extent='80rw 40rh' "
                 "tts:padding='1rh 2rw 3rh 4rw' tts:fontSize='10rh'/></layout>",
                 "<div region='r'><p dur='1s' tts:lineHeight='12rh'>a"
                 "<span tts:fontSize='10rw'>b</span></p></div>",
                 "tts:extent='640px 480px'"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  const player::TextCue& cue = parsed->text_cues.front();
  EXPECT_DOUBLE_EQ(cue.position, 4.0);
  EXPECT_DOUBLE_EQ(cue.line, 1.0);
  EXPECT_DOUBLE_EQ(cue.size, 74.0);
  EXPECT_DOUBLE_EQ(cue.line_height, 12.0);
  ASSERT_EQ(cue.runs.size(), 2U);
  EXPECT_DOUBLE_EQ(cue.runs[0].font_size, 10.0);
  EXPECT_NEAR(cue.runs[1].font_size, 40.0 / 3.0, 1e-9);
}

TEST(TtmlParserTest, IgnoresCrossAxisFontSizesWithoutAPixelExtent) {
  const auto parsed = ParseTtml(
      Namespaced("", "<div><p dur='1s' tts:fontSize='10rw'>x</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->text_cues.front().runs.front().font_size, 0.0);
}

player::TextEmphasis FirstEmphasis(const std::string& value) {
  const auto parsed =
      ParseTtml(Namespaced("", "<div><p dur='1s'><span tts:textEmphasis='" +
                                   value + "'>x</span></p></div>"));
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() && !parsed->text_cues.empty()
             ? parsed->text_cues.front().runs.front().emphasis
             : player::TextEmphasis{};
}

TEST(TtmlParserTest, ResolvesTextEmphasisDefaults) {
  using player::TextEmphasisPosition;
  using player::TextEmphasisStyle;
  using player::TextEmphasisSymbol;
  const auto automatic = FirstEmphasis("auto");
  EXPECT_EQ(automatic.style, TextEmphasisStyle::kAuto);
  EXPECT_EQ(automatic.position, TextEmphasisPosition::kOutside);
  EXPECT_FALSE(automatic.has_color);
  const auto filled = FirstEmphasis("filled");
  EXPECT_EQ(filled.style, TextEmphasisStyle::kFilled);
  EXPECT_EQ(filled.symbol, TextEmphasisSymbol::kCircle);
  const auto sesame = FirstEmphasis("sesame");
  EXPECT_EQ(sesame.style, TextEmphasisStyle::kFilled);
  EXPECT_EQ(sesame.symbol, TextEmphasisSymbol::kSesame);
  const auto all = FirstEmphasis("after  rgb(255, 0, 0) dot open");
  EXPECT_EQ(all.style, TextEmphasisStyle::kOpen);
  EXPECT_EQ(all.symbol, TextEmphasisSymbol::kDot);
  EXPECT_EQ(all.position, TextEmphasisPosition::kAfter);
  EXPECT_TRUE(all.has_color);
  EXPECT_EQ(all.color_argb, 0xFFFF0000U);
  const auto placed = FirstEmphasis("before current");
  EXPECT_EQ(placed.style, TextEmphasisStyle::kAuto);
  EXPECT_EQ(placed.position, TextEmphasisPosition::kBefore);
  EXPECT_FALSE(placed.has_color);
  EXPECT_EQ(FirstEmphasis("none").style, TextEmphasisStyle::kNone);
}

TEST(TtmlParserTest, KeepsThePreviousTextEmphasisWhenTheValueIsMalformed) {
  for (const std::string value :
       {"", "  ", "bold", "filled open", "dot circle", "before after",
        "none dot", "auto sesame", "red lime", "current red",
        "filled &apos;x&apos;", "rgb(1, 2) dot"}) {
    SCOPED_TRACE(value);
    const auto parsed = ParseTtml(Namespaced(
        "<styling><style xml:id='s' tts:textEmphasis='open dot'/></styling>",
        "<div><p dur='1s'><span style='s' tts:textEmphasis='" + value +
            "'>x</span></p></div>"));
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    const auto emphasis = parsed->text_cues.front().runs.front().emphasis;
    EXPECT_EQ(emphasis.style, player::TextEmphasisStyle::kOpen);
    EXPECT_EQ(emphasis.symbol, player::TextEmphasisSymbol::kDot);
  }
}

TEST(TtmlParserTest, InheritsTextEmphasisByTheUsualStylePrecedence) {
  const auto parsed = ParseTtml(Namespaced(
      "<styling><initial tts:textEmphasis='dot'/>"
      "<style xml:id='s' tts:textEmphasis='sesame'/></styling>"
      "<layout><region xml:id='r'/>"
      "<region xml:id='q' tts:textEmphasis='open'/></layout>",
      "<div region='r'><p dur='1s'>initial<span tts:textEmphasis='none'>off"
      "</span></p></div>"
      "<div region='q'><p dur='1s'>region<span style='s'>referenced</span>"
      "<span style='s' tts:textEmphasis='circle'>inline</span></p></div>"
      "<div region='q' tts:textEmphasis='auto'><p "
      "dur='1s'>division</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 3U);
  const auto& initial = parsed->text_cues[0].runs;
  ASSERT_EQ(initial.size(), 2U);
  EXPECT_EQ(initial[0].emphasis.symbol, player::TextEmphasisSymbol::kDot);
  EXPECT_EQ(initial[1].emphasis.style, player::TextEmphasisStyle::kNone);
  const auto& styled = parsed->text_cues[1].runs;
  ASSERT_EQ(styled.size(), 3U);
  EXPECT_EQ(styled[0].emphasis.style, player::TextEmphasisStyle::kOpen);
  EXPECT_EQ(styled[1].emphasis.symbol, player::TextEmphasisSymbol::kSesame);
  EXPECT_EQ(styled[2].emphasis.symbol, player::TextEmphasisSymbol::kCircle);
  EXPECT_EQ(parsed->text_cues[2].runs.front().emphasis.style,
            player::TextEmphasisStyle::kAuto);
}

TEST(TtmlParserTest, ScalesTheEmphasisColourByRegionOpacity) {
  const auto parsed = ParseTtml(Namespaced(
      "<layout><region xml:id='r' tts:opacity='0.5'/></layout>",
      "<div region='r'><p dur='1s' tts:textEmphasis='dot red'>x</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->text_cues.front().runs.front().emphasis.color_argb,
            0x80FF0000U);
}

TEST(TtmlParserTest, ResolvesAndClampsShear) {
  const auto parsed = ParseTtml(Namespaced(
      "<styling><style xml:id='s' tts:shear='20%'/></styling>"
      "<layout><region xml:id='r'/>"
      "<region xml:id='q' tts:shear='-12.5%'/></layout>",
      "<div region='r'><p dur='1s'>none</p>"
      "<p dur='1s' style='s'>referenced</p>"
      "<p dur='1s' style='s' tts:shear='250%'>over</p>"
      "<p dur='1s' tts:shear='-250%'>under</p>"
      "<p dur='1s'><span tts:shear='50%'>span</span></p></div>"
      "<div region='q'><p dur='1s'>region</p>"
      "<p dur='1s' tts:shear='0%'>off</p></div>"
      "<div region='r' tts:shear='+16.67%'><p dur='1s'>division</p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const std::array<double, 8> expected = {0.0, 20.0,  100.0, -100.0,
                                          0.0, -12.5, 0.0,   16.67};
  ASSERT_EQ(parsed->text_cues.size(), expected.size());
  for (std::size_t index = 0; index < expected.size(); ++index) {
    SCOPED_TRACE(index);
    EXPECT_DOUBLE_EQ(parsed->text_cues[index].shear_percent,
                     expected.at(index));
  }
}

TEST(TtmlParserTest, KeepsThePreviousShearWhenTheValueIsMalformed) {
  for (const std::string value :
       {"", "20", "20px", "2em", "%", "abc%", "nan%", "inf%", "20% 30%"}) {
    SCOPED_TRACE(value);
    const auto parsed = ParseTtml(Namespaced(
        "<styling><style xml:id='s' tts:shear='25%'/></styling>",
        "<div><p dur='1s' style='s' tts:shear='" + value + "'>x</p></div>"));
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    EXPECT_DOUBLE_EQ(parsed->text_cues.front().shear_percent, 25.0);
  }
}

TEST(TtmlParserTest, HalvesRubyTextAndDropsSpaceInsideRubyContainers) {
  const auto parsed = ParseTtml(Namespaced(
      "",
      "<div><p dur='1s' tts:fontSize='2c'><span tts:ruby='container'> "
      "<span tts:ruby='baseContainer'> <span tts:ruby='base'>a</span> </span> "
      "<span tts:ruby='textContainer'> <span tts:ruby='text'>b</span> </span> "
      "</span> <span tts:ruby='container'><span tts:ruby='base'>c</span> "
      "<span tts:ruby='text'>d</span></span> <span tts:ruby='container'>"
      "<span tts:ruby='base'>e</span><span tts:ruby='text' "
      "tts:fontSize='75%'>f</span></span></p></div>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const player::TextCue& cue = parsed->text_cues.front();
  std::string text;
  for (const auto& run : cue.runs) {
    text += run.text;
  }
  EXPECT_EQ(text, "ab cd ef");
  EXPECT_EQ(cue.ruby_annotation, "bdf");
  const double full = 2.0 * 100.0 / 15.0;
  for (const auto& run : cue.runs) {
    SCOPED_TRACE(run.text);
    if (run.text.starts_with('b') || run.text.starts_with('d')) {
      EXPECT_DOUBLE_EQ(run.font_size, full / 2.0);
    } else if (run.text.starts_with('f')) {
      EXPECT_DOUBLE_EQ(run.font_size, full * 0.75);
    } else {
      EXPECT_DOUBLE_EQ(run.font_size, full);
    }
  }
}

std::string SpanRegionDocument(std::string_view body,
                               std::string_view regions =
                                   "<region xml:id='low' "
                                   "tts:origin='10% 60%' "
                                   "tts:extent='80% 20%' "
                                   "tts:color='red' tts:fontSize='2c'/>"
                                   "<region xml:id='high' "
                                   "tts:origin='10% 20%' "
                                   "tts:extent='60% 20%' "
                                   "tts:color='blue' tts:fontSize='1c'/>") {
  return "<tt xmlns='http://www.w3.org/ns/ttml' "
         "xmlns:tts='http://www.w3.org/ns/ttml#styling'><head><layout>" +
         std::string(regions) + "</layout></head><body><div>" +
         std::string(body) + "</div></body></tt>";
}

std::string CueText(const player::TextCue& cue) {
  std::string text;
  for (const auto& run : cue.runs) {
    text += run.text;
  }
  return text;
}

std::vector<std::pair<std::string, std::string>> RegionTexts(
    const TtmlDocument& document) {
  std::vector<std::pair<std::string, std::string>> texts;
  texts.reserve(document.text_cues.size());
  for (const player::TextCue& cue : document.text_cues) {
    texts.emplace_back(cue.region, CueText(cue));
  }
  return texts;
}

using RegionText = std::vector<std::pair<std::string, std::string>>;

TEST(TtmlSpanRegionTest, LaysEachSpanOutInItsRegion) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p begin='1s' end='3s'>Dropped <span region='low'>Bottom<br/>line"
      "</span><br/> <span region='high'>Top</span></p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed),
            (RegionText{{"low", "Bottom\nline"}, {"high", "Top"}}));
  const player::TextCue& low = parsed->text_cues[0];
  const player::TextCue& high = parsed->text_cues[1];
  EXPECT_DOUBLE_EQ(low.position, 10.0);
  EXPECT_DOUBLE_EQ(low.line, 60.0);
  EXPECT_DOUBLE_EQ(low.size, 80.0);
  EXPECT_DOUBLE_EQ(high.line, 20.0);
  EXPECT_DOUBLE_EQ(high.size, 60.0);
  EXPECT_DOUBLE_EQ(low.start_time, 1.0);
  EXPECT_DOUBLE_EQ(high.end_time, 3.0);
  EXPECT_NE(low.id, high.id);
  EXPECT_EQ(low.runs.front().foreground_argb, 0xFFFF0000U);
  EXPECT_EQ(high.runs.front().foreground_argb, 0xFF0000FFU);
}

TEST(TtmlSpanRegionTest, ResolvesRelativeSizesAgainstEachSpanRegion) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p dur='1s' tts:fontSize='50%'><span region='low'>a</span>"
      "<span region='high'>b</span></p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  const double row = 100.0 / 15.0;
  EXPECT_NEAR(parsed->text_cues[0].runs.front().font_size, row, 0.000001);
  const double half_row = row / 2.0;
  EXPECT_NEAR(parsed->text_cues[1].runs.front().font_size, half_row, 0.000001);
}

TEST(TtmlSpanRegionTest, KeepsStylesOfEnclosingSpans) {
  const auto parsed = ParseTtml(
      SpanRegionDocument("<p dur='1s'><span tts:fontStyle='italic'>lost "
                         "<span region='low'>kept</span></span></p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed), (RegionText{{"low", "kept"}}));
  EXPECT_TRUE(parsed->text_cues.front().runs.front().italic);
}

TEST(TtmlSpanRegionTest, LeavesOutSpansThatLeaveTheParagraphRegion) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p dur='1s' region='low'>Stays <span region='high'>goes "
      "<span region='low'>too</span></span><span region='low'>here</span>"
      "</p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed), (RegionText{{"low", "Stays here"}}));
}

TEST(TtmlSpanRegionTest, LeavesOutUnknownRegionReferences) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p dur='1s'>Dropped <span region='nowhere'>unknown</span></p>"
      "<p begin='1s' dur='1s' region='low'>Kept <span region='nowhere'>"
      "unknown</span></p>"
      "<p begin='2s' dur='1s'><span region='nowhere'>unknown</span>"
      "<span region='high'>known</span></p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed),
            (RegionText{{"low", "Kept"}, {"high", "known"}}));
}

TEST(TtmlSpanRegionTest, KeepsTheParagraphWhenNoRegionIsDeclared) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p dur='1s'>Kept <span region='nowhere'>unknown</span></p>", ""));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed), (RegionText{{"", "Kept"}}));
}

TEST(TtmlSpanRegionTest, TimesAndEndsEachRegionByItsOwnSpans) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p><span region='low' begin='1s' end='2s'>first</span>"
      "<span region='high' begin='3s' end='5s'>second</span></p>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), 2U);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].start_time, 1.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[0].end_time, 2.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].start_time, 3.0);
  EXPECT_DOUBLE_EQ(parsed->text_cues[1].end_time, 5.0);
}

TEST(TtmlSpanRegionTest, SkipsAHiddenRegionThatHasNoEndOfItsOwn) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p><span region='low' begin='1s' end='2s'>shown</span>"
      "<span region='gone' begin='1s' end='2s'>hidden</span></p>",
      "<region xml:id='low'/><region xml:id='gone' tts:display='none'/>"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(RegionTexts(*parsed), (RegionText{{"low", "shown"}}));
}

TEST(TtmlSpanRegionTest, StillValidatesContentThatNoRegionShows) {
  const auto parsed = ParseTtml(SpanRegionDocument(
      "<p dur='1s'><span region='nowhere' style='missing'>x</span></p>"));
  EXPECT_FALSE(parsed.ok());
}

absl::StatusOr<TtmlDocument> ParseOneSpanPerRegion(int count) {
  std::string regions;
  std::string spans;
  for (int index = 0; index < count; ++index) {
    const std::string id = "r" + std::to_string(index);
    regions += "<region xml:id='" + id + "'/>";
    spans += "<span region='" + id + "'>x</span>";
  }
  return ParseTtml(
      SpanRegionDocument("<p dur='1s'>" + spans + "</p>", regions));
}

TEST(TtmlSpanRegionTest, BoundsTheRegionsTimesElements) {
  const auto within = ParseOneSpanPerRegion(600);
  ASSERT_TRUE(within.ok()) << within.status();
  EXPECT_EQ(within->text_cues.size(), 600U);
  EXPECT_FALSE(ParseOneSpanPerRegion(700).ok());
}

}
}
