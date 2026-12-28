#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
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

TEST(WebVttTest, GivesEveryWvttCueBoxItsOwnStableId) {
  const std::string plain = Box("vttc", Box("payl", "plain"));
  const std::string named =
      Box("vttc", Box("iden", "shared") + Box("payl", "one"));
  const std::string namesake =
      Box("vttc", Box("iden", "shared") + Box("payl", "two"));
  const std::string sample = named + namesake + plain + plain;
  const WebVttResult first = WebVttParser::ParseWvttSample(sample, 1.0, 2.0);
  const WebVttResult again = WebVttParser::ParseWvttSample(sample, 1.0, 2.0);
  ASSERT_EQ(first.cues.size(), 4U);
  ASSERT_EQ(again.cues.size(), 4U);
  std::set<uint64_t> ids;
  for (size_t index = 0; index < first.cues.size(); ++index) {
    EXPECT_EQ(first.cues[index].id, again.cues[index].id);
    ids.insert(first.cues[index].id);
  }
  EXPECT_EQ(ids.size(), 4U);
  const WebVttResult later = WebVttParser::ParseWvttSample(plain, 2.0, 3.0);
  ASSERT_EQ(later.cues.size(), 1U);
  EXPECT_FALSE(ids.contains(later.cues.front().id));
}

TEST(WebVttTest, AppliesTheLineLimitToWvttPayload) {
  WebVttOptions options;
  options.max_line_bytes = 64;
  const std::string line(64, 'a');
  const auto allowed = WebVttParser::ParseWvttSample(
      Box("vttc", Box("payl", line + "\r\n" + line)), 1.0, 2.0, options);
  EXPECT_EQ(allowed.cues.size(), 1U);
  EXPECT_TRUE(allowed.warnings.empty());
  const auto rejected = WebVttParser::ParseWvttSample(
      Box("vttc", Box("payl", line + 'a')), 1.0, 2.0, options);
  EXPECT_TRUE(rejected.cues.empty());
  ASSERT_EQ(rejected.warnings.size(), 1U);
  EXPECT_EQ(rejected.warnings.front().message, "line exceeds configured limit");
}

TEST(WebVttTest, EmptyWvttSampleProducesNoCue) {
  const std::string sample = Box("vtte", "");
  const WebVttResult result = WebVttParser::ParseWvttSample(sample, 1.0, 2.0);
  EXPECT_TRUE(result.cues.empty());
  EXPECT_TRUE(result.warnings.empty());
}

void ExpectSameCue(const TextCue& actual, const TextCue& expected) {
  EXPECT_DOUBLE_EQ(actual.start_time, expected.start_time);
  EXPECT_DOUBLE_EQ(actual.end_time, expected.end_time);
  EXPECT_EQ(actual.line, expected.line);
  EXPECT_EQ(actual.line_auto, expected.line_auto);
  EXPECT_EQ(actual.snap_to_lines, expected.snap_to_lines);
  EXPECT_EQ(actual.position, expected.position);
  EXPECT_EQ(actual.position_alignment, expected.position_alignment);
  EXPECT_EQ(actual.size, expected.size);
  EXPECT_EQ(actual.alignment, expected.alignment);
  EXPECT_EQ(actual.region, expected.region);
  EXPECT_EQ(actual.has_region_box, expected.has_region_box);
  EXPECT_EQ(actual.region_width_percent, expected.region_width_percent);
  EXPECT_EQ(actual.right_to_left, expected.right_to_left);
  ASSERT_EQ(actual.runs.size(), expected.runs.size());
  for (size_t index = 0; index < actual.runs.size(); ++index) {
    EXPECT_EQ(actual.runs[index].text, expected.runs[index].text);
    EXPECT_EQ(actual.runs[index].italic, expected.runs[index].italic);
    EXPECT_EQ(actual.runs[index].bold, expected.runs[index].bold);
    EXPECT_EQ(actual.runs[index].voice, expected.runs[index].voice);
    EXPECT_EQ(actual.runs[index].foreground_argb,
              expected.runs[index].foreground_argb);
  }
}

constexpr std::string_view kMatroskaHeader =
    "WEBVTT\n\nSTYLE\n::cue { color: lime; }\n\n"
    "REGION\nid:low width:40%\n";

TEST(WebVttTest, MatroskaBlockMatchesTheSameCueInAFile) {
  const std::string file = std::string(kMatroskaHeader) +
                           "\nintro\n00:00:01.400 --> 00:00:02.900 "
                           "region:low align:start position:20%\n"
                           "<v Ana><i>One</i> &amp; <b>two</b></v>\nthree\n";
  const WebVttResult expected = WebVttParser::Parse(file);
  ASSERT_EQ(expected.cues.size(), 1U);

  const WebVttResult actual = WebVttParser::ParseMatroskaBlock(
      kMatroskaHeader,
      "intro\nregion:low align:start position:20%\n"
      "<v Ana><i>One</i> &amp; <b>two</b></v>\nthree",
      1.4, 2.9);

  ASSERT_EQ(actual.cues.size(), 1U);
  EXPECT_TRUE(actual.cues.front().has_region_box);
  ExpectSameCue(actual.cues.front(), expected.cues.front());
}

TEST(WebVttTest, WarningsNameTheFirstLineOfTheRejectedBlock) {
  for (const std::string_view document :
       {"WEBVTT\n\nbad --> timing\ntext\n\n",
        "WEBVTT\n\nbad --> timing\ntext\n00:01.000 --> 00:02.000\nkept\n",
        "WEBVTT\n\nbad --> timing\ntext", "WEBVTT\n\nbad --> timing\n"}) {
    const WebVttResult result = WebVttParser::Parse(document);

    ASSERT_EQ(result.warnings.size(), 1U) << document;
    EXPECT_EQ(result.warnings.front().line, 3U) << document;
  }
}

TEST(WebVttTest, LimitWarningsNameTheOffendingLine) {
  WebVttOptions options;
  options.max_cue_text_bytes = 8;
  options.max_line_bytes = 40;

  const WebVttResult header = WebVttParser::Parse(
      "WEBVTT\nheader metadata\n\n00:01.000 --> 00:02.000\nkept\n", options);
  const WebVttResult block = WebVttParser::Parse(
      "WEBVTT\n\n00:01.000 --> 00:02.000\n"
      "a line of thirty characters...\n",
      options);

  ASSERT_EQ(header.warnings.size(), 1U);
  EXPECT_EQ(header.warnings.front().reason, "header metadata limit exceeded");
  EXPECT_EQ(header.warnings.front().line, 2U);
  ASSERT_FALSE(block.warnings.empty());
  EXPECT_EQ(block.warnings.front().reason, "block exceeds configured limit");
  EXPECT_EQ(block.warnings.front().line, 4U);
}

TEST(WebVttTest, MatroskaBlockAcceptsEveryLineTerminator) {
  for (const std::string_view block :
       {"id\nline:0\na\nb", "id\r\nline:0\r\na\r\nb\r\n",
        "id\rline:0\ra\rb\r"}) {
    const WebVttResult result =
        WebVttParser::ParseMatroskaBlock({}, block, 0.0, 1.0);

    ASSERT_EQ(result.cues.size(), 1U);
    EXPECT_TRUE(result.warnings.empty());
    EXPECT_FALSE(result.cues.front().line_auto);
    ASSERT_EQ(result.cues.front().runs.size(), 1U);
    EXPECT_EQ(result.cues.front().runs.front().text, "a\nb");
  }
}

TEST(WebVttTest, MatroskaBlockIdentifiesCuesByContent) {
  const auto id = [](std::string_view block, double start) {
    const WebVttResult result =
        WebVttParser::ParseMatroskaBlock({}, block, start, start + 1.0);
    return result.cues.empty() ? 0 : result.cues.front().id;
  };

  EXPECT_EQ(id("\n\none", 1.0), id("\n\none", 1.0));
  EXPECT_NE(id("\n\none", 1.0), id("\n\ntwo", 1.0));
  EXPECT_NE(id("\n\none", 1.0), id("\n\none", 2.0));
  EXPECT_NE(id("\n\none", 1.0), id("\nline:0\none", 1.0));
}

TEST(WebVttTest, MatroskaBlockKeepsMetadataTextUnparsed) {
  WebVttOptions options;
  options.parse_cue_text = false;
  const WebVttResult result = WebVttParser::ParseMatroskaBlock(
      {}, "\n\n{\"html\": \"<b>&amp;</b>\"}", 0.0, 1.0, options);

  ASSERT_EQ(result.cues.size(), 1U);
  ASSERT_EQ(result.cues.front().runs.size(), 1U);
  EXPECT_EQ(result.cues.front().runs.front().text,
            "{\"html\": \"<b>&amp;</b>\"}");
}

TEST(WebVttTest, MatroskaBlockHonoursDisabledStyleBlocks) {
  WebVttOptions options;
  options.enable_style_blocks = false;
  const WebVttResult styled =
      WebVttParser::ParseMatroskaBlock(kMatroskaHeader, "\n\ntext", 0.0, 1.0);
  const WebVttResult plain = WebVttParser::ParseMatroskaBlock(
      kMatroskaHeader, "\n\ntext", 0.0, 1.0, options);

  ASSERT_EQ(styled.cues.size(), 1U);
  ASSERT_EQ(plain.cues.size(), 1U);
  EXPECT_NE(styled.cues.front().runs.front().foreground_argb,
            plain.cues.front().runs.front().foreground_argb);
}

TEST(WebVttTest, MatroskaBlockRejectsMalformedAndOversizedInput) {
  const std::string oversized = "\n\n" + std::string(70000, 'x');
  for (const std::string_view block :
       {std::string_view(), std::string_view("text"),
        std::string_view("id\ntext"), std::string_view(oversized)}) {
    const WebVttResult result =
        WebVttParser::ParseMatroskaBlock({}, block, 0.0, 1.0);

    EXPECT_TRUE(result.cues.empty());
    EXPECT_FALSE(result.warnings.empty());
  }
  EXPECT_TRUE(
      WebVttParser::ParseMatroskaBlock({}, "\n\ntext", 2.0, 1.0).cues.empty());
  EXPECT_TRUE(
      WebVttParser::ParseMatroskaBlock({}, "\n\ntext", -1.0, 1.0).cues.empty());
}

TEST(WebVttTest, MatroskaBlockReplacesNullCharacters) {
  const WebVttResult result = WebVttParser::ParseMatroskaBlock(
      {}, std::string_view("\n\na\0b", 5), 0.0, 1.0);

  ASSERT_EQ(result.cues.size(), 1U);
  EXPECT_EQ(result.cues.front().runs.front().text,
            "a\xEF\xBF\xBD"
            "b");
}

std::vector<StyledTextRun> CueRuns(std::string_view cue_text) {
  const WebVttResult result = WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:01.000\n" + std::string(cue_text) + "\n");
  EXPECT_EQ(result.cues.size(), 1U);
  return result.cues.empty() ? std::vector<StyledTextRun>()
                             : result.cues.front().runs;
}

std::string PlainText(std::string_view cue_text) {
  std::string text;
  for (const StyledTextRun& run : CueRuns(cue_text)) {
    text += run.text;
  }
  return text;
}

TEST(WebVttCueTextTest, TagsSeparateClassesFromAnnotations) {
  const auto voice = CueRuns("<v.loud.first  Mary &amp;\t\nJane >hello");
  ASSERT_EQ(voice.size(), 1U);
  EXPECT_EQ(voice[0].voice, "Mary & Jane");
  EXPECT_EQ(voice[0].classes, (std::vector<std::string>{"loud", "first"}));

  const auto language = CueRuns("<lang.quiet\ten-GB>colour</lang>");
  ASSERT_EQ(language.size(), 1U);
  EXPECT_EQ(language[0].language, "en-GB");
  EXPECT_EQ(language[0].classes, (std::vector<std::string>{"quiet"}));
}

TEST(WebVttCueTextTest, EndTagsCloseOnlyTheInnermostTag) {
  const auto runs = CueRuns("<b><i>one</b></>two</i>three</b>four");
  ASSERT_EQ(runs.size(), 4U);
  EXPECT_TRUE(runs[1].bold);
  EXPECT_TRUE(runs[1].italic);
  EXPECT_TRUE(runs[2].bold);
  EXPECT_FALSE(runs[2].italic);
  EXPECT_FALSE(runs[3].bold);
}

TEST(WebVttCueTextTest, TimestampsApplyPastTheTagThatHeldThem) {
  const auto runs = CueRuns("<00:00.100><c>a <00:00.500>b</c> c");
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_EQ(runs[0].timestamp, 0.1);
  EXPECT_EQ(runs[1].timestamp, 0.5);
  EXPECT_EQ(runs[2].timestamp, 0.5);
  EXPECT_TRUE(runs[2].has_timestamp);
}

TEST(WebVttCueTextTest, AnUnterminatedTagTakesTheRestOfTheCue) {
  EXPECT_EQ(PlainText("a < b"), "a ");
  EXPECT_EQ(PlainText("a &lt; b"), "a < b");
  EXPECT_EQ(PlainText("tail<"), "tail");
}

TEST(WebVttCueTextTest, NamedReferencesFollowTheCarriedHtmlSet) {
  EXPECT_EQ(PlainText("&copy 2026 &eacute; &yuml; &REG;"),
            "\xC2\xA9 2026 \xC3\xA9 \xC3\xBF \xC2\xAE");
  EXPECT_EQ(PlainText("&nbsp;&times;&divide;"), "\xC2\xA0\xC3\x97\xC3\xB7");
  EXPECT_EQ(PlainText("&ampersand &quot"), "&ersand \"");
  EXPECT_EQ(PlainText("&ltimes; &hearts; &lrm &Amp; &#; &#x; &"),
            "&ltimes; &hearts; &lrm &Amp; &#; &#x; &");
}

}
}
