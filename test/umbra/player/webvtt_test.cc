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

std::string Box(std::string_view type, std::string_view body) {
  const auto size = static_cast<uint32_t>(body.size() + 8);
  std::string box(4, '\0');
  box[0] = static_cast<char>(size >> 24);
  box[1] = static_cast<char>(size >> 16);
  box[2] = static_cast<char>(size >> 8);
  box[3] = static_cast<char>(size);
  box.append(type);
  box.append(body);
  return box;
}

TEST(WebVttTest, ParsesCueAndSettings) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\nX-TIMESTAMP-MAP=LOCAL:00:00.000,MPEGTS:0\n\n"
      "chapter\n00:01.000 --> 00:02.500 position:25% size:80% line:4 "
      "align:start\n"
      "<b>Hello &amp; goodbye</b>\n");
  ASSERT_EQ(result.cues.size(), 1);
  EXPECT_EQ(result.cues[0].start_time, 1.0);
  EXPECT_EQ(result.cues[0].end_time, 2.5);
  EXPECT_EQ(result.cues[0].position, 25.0);
  EXPECT_EQ(result.cues[0].size, 80.0);
  EXPECT_EQ(result.header_metadata.size(), 1);
  ASSERT_EQ(result.cues[0].runs.size(), 1);
  EXPECT_EQ(result.cues[0].runs[0].text, "Hello & goodbye");
  EXPECT_TRUE(result.cues[0].runs[0].bold);
}

TEST(WebVttTest, FindsTheFirstStrongCharacterInDecodedCueText) {
  struct Case {
    std::string_view text;
    bool right_to_left;
  };
  constexpr auto kCases = std::to_array<Case>({
      {.text = "<v Alice>123 <b>שלום</b> hello", .right_to_left = true},
      {.text = "123 مرحبا", .right_to_left = true},
      {.text = "123 世界 שלום", .right_to_left = false},
      {.text = "&rlm;hello", .right_to_left = true},
      {.text = "&lrm;שלום", .right_to_left = false},
      {.text = "<ruby>123<rt>hello</rt></ruby> שלום", .right_to_left = true},
      {.text = "&#x2067;<i>שלום</i>&#x2069;hello", .right_to_left = false},
      {.text = "&#x2066;<b>hello</b>&#x2069;שלום", .right_to_left = true},
      {.text = "&#x2066;hello\nשלום", .right_to_left = true},
      {.text = "\xE2<b>שלום</b>", .right_to_left = true},
      {.text = "123 !?", .right_to_left = false},
  });
  for (const Case& test : kCases) {
    SCOPED_TRACE(test.text);
    const std::string document =
        "WEBVTT\n\n00:00.000 --> 00:01.000\n" + std::string(test.text) + "\n";
    const WebVttResult result = WebVttParser::Parse(document);
    ASSERT_EQ(result.cues.size(), 1U);
    EXPECT_EQ(result.cues[0].right_to_left, test.right_to_left);
  }
}

TEST(WebVttTest, DetectsRightToLeftTextInMp4CueSamples) {
  const WebVttResult result = WebVttParser::ParseWvttSample(
      Box("vttc", Box("sttg", "align:start") + Box("payl", "123 שלום")), 0.0,
      1.0);
  ASSERT_EQ(result.cues.size(), 1U);
  EXPECT_TRUE(result.cues[0].right_to_left);
}

TEST(WebVttTest, RetainsAuthoredSizeForSnappedAndPercentageLines) {
  for (const std::string_view line : {"line:2", "line:40%"}) {
    for (const std::string_view size : {"", " size:75%"}) {
      const std::string settings =
          "align:start " + std::string(line) + std::string(size);
      SCOPED_TRACE(settings);
      const auto result = WebVttParser::Parse(
          "WEBVTT\n\n00:00.000 --> 00:01.000 " + settings + "\nLatin\n");
      const auto sample = WebVttParser::ParseWvttSample(
          Box("vttc", Box("sttg", settings) + Box("payl", "Latin")), 0.0, 1.0);
      for (const auto* parsed : {&result, &sample}) {
        ASSERT_EQ(parsed->cues.size(), 1U);
        EXPECT_DOUBLE_EQ(parsed->cues[0].size, size.empty() ? 100.0 : 75.0);
        EXPECT_TRUE(parsed->cues[0].constrain_size_to_anchor);
      }
    }
  }
}

TEST(WebVttTest, LineIsAutomaticUntilACueSetsIt) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:01.000\nauto\n\n"
      "00:01.000 --> 00:02.000 line:0\nzero\n\n"
      "00:02.000 --> 00:03.000 line:50%\npercent\n\n"
      "00:03.000 --> 00:04.000 line:bad\nrejected\n");
  ASSERT_EQ(result.cues.size(), 4U);
  EXPECT_TRUE(result.cues[0].line_auto);
  EXPECT_FALSE(result.cues[1].line_auto);
  EXPECT_EQ(result.cues[1].line, 0.0);
  EXPECT_TRUE(result.cues[1].snap_to_lines);
  EXPECT_FALSE(result.cues[2].line_auto);
  EXPECT_FALSE(result.cues[2].snap_to_lines);
  EXPECT_TRUE(result.cues[3].line_auto);
}

TEST(WebVttTest, ArbitrarySplitsMatchSingleBuffer) {
  const std::string input = "WEBVTT\n\n00:00.000 --> 00:01.000\nA cue\n";
  const WebVttResult expected = WebVttParser::Parse(input);
  for (size_t split = 0; split <= input.size(); ++split) {
    WebVttParser parser;
    std::vector<TextCue> cues;
    const auto callback = [&cues](TextCue cue) {
      cues.push_back(std::move(cue));
    };
    parser.Feed(std::string_view(input).substr(0, split), callback);
    parser.Feed(std::string_view(input).substr(split), callback);
    const WebVttResult actual = parser.Finish();
    ASSERT_EQ(cues.size(), expected.cues.size());
    EXPECT_EQ(cues[0].runs[0].text, expected.cues[0].runs[0].text);
    EXPECT_EQ(cues[0].start_time, expected.cues[0].start_time);
  }
}

TEST(WebVttTest, MalformedCuesProduceWarnings) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> bad\ninvalid\n\n00:01.000 --> 00:02.000\nok\n");
  EXPECT_EQ(result.cues.size(), 1);
  EXPECT_FALSE(result.warnings.empty());
}

TEST(WebVttRegionTest, ParsesPercentageAnchorsAndWidth) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\nwidth:40%\nlines:2\n"
      "regionanchor:0%,100%\nviewportanchor:10%,90%\nscroll:up\n\n"
      "00:01.000 --> 00:02.000\nx\n");
  ASSERT_EQ(result.regions.size(), 1U);
  const WebVttRegion& region = result.regions[0];
  EXPECT_EQ(region.width, 40.0);
  EXPECT_EQ(region.lines, 2U);
  EXPECT_EQ(region.region_anchor_x, 0.0);
  EXPECT_EQ(region.region_anchor_y, 100.0);
  EXPECT_EQ(region.viewport_anchor_x, 10.0);
  EXPECT_EQ(region.viewport_anchor_y, 90.0);
  EXPECT_TRUE(region.scroll_up);
}

TEST(WebVttRegionTest, RejectsRegionPercentagesOutsideTheValidRange) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\nwidth:140%\nregionanchor:120%,5%\n"
      "viewportanchor:10,20\n");
  ASSERT_EQ(result.regions.size(), 1U);
  EXPECT_EQ(result.regions[0].width, 100.0);
  EXPECT_EQ(result.regions[0].region_anchor_x, 0.0);
  EXPECT_EQ(result.regions[0].viewport_anchor_y, 100.0);
}

TEST(WebVttRegionTest, ResolvesTheRegionBoxFromTheAnchorsAndLineCount) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\nwidth:40%\nlines:3\n"
      "regionanchor:50%,100%\nviewportanchor:50%,90%\nscroll:up\n\n"
      "00:01.000 --> 00:02.000 region:area\nin region\n");
  ASSERT_EQ(result.cues.size(), 1U);
  const TextCue& cue = result.cues[0];
  EXPECT_EQ(cue.region, "area");
  EXPECT_TRUE(cue.has_region_box);
  EXPECT_EQ(cue.region_mode, CueRegionMode::kScrollUp);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 40.0);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 18.0);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 30.0);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 72.0);
  EXPECT_FALSE(cue.has_region_background);
}

TEST(WebVttRegionTest, StaticRegionStacksWithoutScrolling) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\n\n00:01.000 --> 00:02.000 region:area\nx\n");
  ASSERT_EQ(result.cues.size(), 1U);
  EXPECT_EQ(result.cues[0].region_mode, CueRegionMode::kStacked);
  EXPECT_DOUBLE_EQ(result.cues[0].region_height_percent, 18.0);
}

TEST(WebVttRegionTest, LastRegionWithTheSameIdentifierWins) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\nwidth:30%\n\nREGION\nid:area\n"
      "width:60%\n\n00:01.000 --> 00:02.000 region:area\nx\n");
  ASSERT_EQ(result.cues.size(), 1U);
  EXPECT_DOUBLE_EQ(result.cues[0].region_width_percent, 60.0);
}

TEST(WebVttRegionTest, CuesThatCannotJoinARegionKeepTheirOwnPlacement) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\nREGION\nid:area\n\n"
      "00:01.000 --> 00:02.000 region:area line:2\nline\n\n"
      "00:01.000 --> 00:02.000 region:area size:50%\nsize\n\n"
      "00:01.000 --> 00:02.000 region:area vertical:rl\nvertical\n\n"
      "00:01.000 --> 00:02.000 region:other\nundefined\n");
  ASSERT_EQ(result.cues.size(), 4U);
  for (const TextCue& cue : result.cues) {
    EXPECT_FALSE(cue.has_region_box);
    EXPECT_EQ(cue.region_mode, CueRegionMode::kPlaced);
  }
}

TEST(WebVttTest, DecodesWvttCueSample) {
  std::string children = Box("iden", "sample-id");
  children += Box("sttg", "position:20%");
  children += Box("payl", "caption");
  const std::string sample = Box("vttc", children);
  const WebVttResult result = WebVttParser::ParseWvttSample(sample, 1.0, 2.0);
  ASSERT_EQ(result.cues.size(), 1);
  EXPECT_EQ(result.cues[0].start_time, 1.0);
  EXPECT_EQ(result.cues[0].end_time, 2.0);
  EXPECT_EQ(result.cues[0].position, 20.0);
  ASSERT_EQ(result.cues[0].runs.size(), 1);
  EXPECT_EQ(result.cues[0].runs[0].text, "caption");
}

TEST(WebVttTest, EmptyWvttSampleProducesNoCue) {
  const std::string sample = Box("vtte", "");
  const WebVttResult result = WebVttParser::ParseWvttSample(sample, 1.0, 2.0);
  EXPECT_TRUE(result.cues.empty());
  EXPECT_TRUE(result.warnings.empty());
}

}
}
