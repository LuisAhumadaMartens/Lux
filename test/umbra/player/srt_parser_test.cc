#include "umbra/player/srt_parser.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include "gtest/gtest.h"
#include "umbra/player/text_track.h"

namespace umbra::player::internal {
namespace {

std::string EncodeUtf16(std::string_view input, bool little_endian) {
  std::string output;
  output.push_back(static_cast<char>(little_endian ? 0xff : 0xfe));
  output.push_back(static_cast<char>(little_endian ? 0xfe : 0xff));
  for (const unsigned char byte : input) {
    if (little_endian) {
      output.push_back(static_cast<char>(byte));
      output.push_back('\0');
    } else {
      output.push_back('\0');
      output.push_back(static_cast<char>(byte));
    }
  }
  return output;
}

TEST(SrtParserTest, ParsesOptionalIndicesLineEndingsAndOverlappingCues) {
  const SrtParseResult result = ParseSubRip(
      "SRT preamble\r\n\r\n"
      "00:00:02.000 --> 00:00:04,000\r"
      "later cue\r\n\r\n"
      "9\n00:00:01,000 --> 00:00:03.000\nfirst cue\n\n"
      "garbage after cues");
  ASSERT_EQ(result.cues.size(), 2U);
  EXPECT_DOUBLE_EQ(result.cues[0].start_time, 1.0);
  EXPECT_DOUBLE_EQ(result.cues[1].start_time, 2.0);
  EXPECT_EQ(result.cues[0].runs.front().text, "first cue");
  EXPECT_EQ(result.cues[1].runs.front().text, "later cue");
}

TEST(SrtParserTest, ParsesStyledRunsEntitiesFontTagsAndAlignment) {
  const SrtParseResult result = ParseSubRip(
      "1\n00:00:00,000 --> 00:00:02,000\n"
      "{\\an7}<i>one <b>two</b></i> <u>three</u> &amp; "
      "<font color=\"red\">four</font>");
  ASSERT_EQ(result.cues.size(), 1U);
  const SrtCue& cue = result.cues.front();
  std::string all_text;
  for (const SrtStyledTextRun& run : cue.runs) {
    all_text += run.text;
  }
  EXPECT_TRUE(std::ranges::any_of(cue.runs, [](const SrtStyledTextRun& run) {
    return run.italic && !run.bold && run.text.find("one") != std::string::npos;
  }));
  EXPECT_TRUE(std::ranges::any_of(cue.runs, [](const SrtStyledTextRun& run) {
    return run.italic && run.bold && run.text.find("two") != std::string::npos;
  }));
  EXPECT_TRUE(std::ranges::any_of(cue.runs, [](const SrtStyledTextRun& run) {
    return run.underline && run.text.find("three") != std::string::npos;
  }));
  EXPECT_NE(all_text.find("& four"), std::string::npos);
  EXPECT_TRUE(std::ranges::any_of(cue.runs, [](const SrtStyledTextRun& run) {
    return run.color == "red" && run.text == "four";
  }));
  EXPECT_EQ(all_text.find("{\\an"), std::string::npos);
  EXPECT_EQ(cue.line, 0.0);
  EXPECT_EQ(cue.position, 0.0);
}

TEST(SrtParserTest, RestoresNestedFontColourAcrossSupportedEncodings) {
  constexpr std::string_view kPrefix =
      "00:00:00,000 --> 00:00:02,000\r\n<font color='red'>";
  constexpr std::string_view kSuffix =
      "<font color=blue>inner</font><font face=serif> outer</font> still red"
      "</font> plain";
  const std::string legacy =
      std::string(kPrefix) + "\xe9" + std::string(kSuffix);
  struct Fixture {
    std::string bytes;
    std::string_view fallback;
    std::string_view encoding;
  };
  const std::array fixtures{
      Fixture{.bytes = std::string(kPrefix) + "\xc3\xa9" + std::string(kSuffix),
              .fallback = "windows-1252",
              .encoding = "utf-8"},
      Fixture{.bytes = legacy,
              .fallback = "windows-1252",
              .encoding = "windows-1252"},
      Fixture{
          .bytes = legacy, .fallback = "iso-8859-1", .encoding = "iso-8859-1"},
      Fixture{.bytes = EncodeUtf16(legacy, true),
              .fallback = "windows-1252",
              .encoding = "utf-16le"},
      Fixture{.bytes = EncodeUtf16(legacy, false),
              .fallback = "windows-1252",
              .encoding = "utf-16be"},
  };
  for (const Fixture& fixture : fixtures) {
    SCOPED_TRACE(fixture.encoding);
    SrtParseOptions options;
    options.fallback_encoding = fixture.fallback;
    const SrtParseResult result = ParseSubRip(fixture.bytes, options);
    EXPECT_EQ(result.detected_encoding, fixture.encoding);
    ASSERT_EQ(result.cues.size(), 1U);
    const auto& runs = result.cues.front().runs;
    ASSERT_EQ(runs.size(), 4U);
    EXPECT_EQ(runs[0].text, "\xc3\xa9");
    EXPECT_EQ(runs[0].color, "red");
    EXPECT_EQ(runs[1].text, "inner");
    EXPECT_EQ(runs[1].color, "blue");
    EXPECT_EQ(runs[2].text, " outer still red");
    EXPECT_EQ(runs[2].color, "red");
    EXPECT_EQ(runs[3].text, " plain");
    EXPECT_TRUE(runs[3].color.empty());
  }
}

TEST(SrtParserTest, RetainsNestedEmphasisAcrossLinesAndResetsAtCueBoundary) {
  const SrtParseResult result = ParseSubRip(
      "00:00:00,000 --> 00:00:02,000\n"
      "</b></i></u><B><i><u>one <b><I><U>two</b></i></u>\n"
      "three</u></i></b> plain<font color=red><b> red\n\n"
      "00:00:02,000 --> 00:00:03,000\n"
      "next");
  ASSERT_EQ(result.cues.size(), 2U);
  const auto& runs = result.cues[0].runs;
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_EQ(runs[0].text, "one two\nthree");
  EXPECT_TRUE(runs[0].bold);
  EXPECT_TRUE(runs[0].italic);
  EXPECT_TRUE(runs[0].underline);
  EXPECT_EQ(runs[1].text, " plain");
  EXPECT_FALSE(runs[1].bold);
  EXPECT_FALSE(runs[1].italic);
  EXPECT_FALSE(runs[1].underline);
  EXPECT_EQ(runs[2].text, " red");
  EXPECT_EQ(runs[2].color, "red");
  EXPECT_TRUE(runs[2].bold);
  ASSERT_EQ(result.cues[1].runs.size(), 1U);
  EXPECT_EQ(result.cues[1].runs.front().text, "next");
  EXPECT_FALSE(result.cues[1].runs.front().bold);
  EXPECT_TRUE(result.cues[1].runs.front().color.empty());
}

TEST(SrtParserTest, DecodesUtf8AndUtf16ByteOrderMarks) {
  const std::string utf8 =
      "\xef\xbb\xbf"
      "1\n00:00:00,000 --> 00:00:01,000\n\xc3\xa9";
  const SrtParseResult utf8_result = ParseSubRip(utf8);
  ASSERT_EQ(utf8_result.cues.size(), 1U);
  EXPECT_EQ(utf8_result.detected_encoding, "utf-8");
  EXPECT_DOUBLE_EQ(utf8_result.encoding_confidence, 1.0);
  EXPECT_EQ(utf8_result.cues.front().runs.front().text, "\xc3\xa9");

  const std::string srt = "1\n00:00:00,000 --> 00:00:01,000\ncaption";
  const SrtParseResult le_result = ParseSubRip(EncodeUtf16(srt, true));
  ASSERT_EQ(le_result.cues.size(), 1U);
  EXPECT_EQ(le_result.detected_encoding, "utf-16le");

  const SrtParseResult be_result = ParseSubRip(EncodeUtf16(srt, false));
  ASSERT_EQ(be_result.cues.size(), 1U);
  EXPECT_EQ(be_result.detected_encoding, "utf-16be");
}

TEST(SrtParserTest, UsesFallbackEncodingAndSupportsPerParseOverride) {
  const std::string input = "1\n00:00:00,000 --> 00:00:01,000\n\xe9";
  SrtParseOptions options;
  options.fallback_encoding = "iso-8859-1";
  const SrtParseResult fallback = ParseSubRip(input, options);
  ASSERT_EQ(fallback.cues.size(), 1U);
  EXPECT_EQ(fallback.detected_encoding, "iso-8859-1");
  EXPECT_EQ(fallback.cues.front().runs.front().text, "\xc3\xa9");

  options.encoding_override = "windows-1252";
  const SrtParseResult overridden = ParseSubRip(input, options);
  EXPECT_EQ(overridden.detected_encoding, "windows-1252");
  EXPECT_EQ(overridden.encoding_confidence, 1.0);
}

TEST(SrtParserTest, DetectsLegacySingleByteEncodingsWhenAutoDetectIsOn) {
  const std::string header = "1\n00:00:00,000 --> 00:00:01,000\n";
  const std::string polish_1250 =
      header +
      "Za\xbf\xf3\xb3\xe6 g\xea\x9cl\xb9 ja\x9f\xf1. Chcia\xb3"
      "bym zobaczy\xe6 ten film.";
  SrtParseOptions options;
  options.fallback_encoding = "windows-1252";
  options.auto_detect = true;
  const SrtParseResult detected = ParseSubRip(polish_1250, options);
  ASSERT_EQ(detected.cues.size(), 1U);
  EXPECT_EQ(detected.detected_encoding, "windows-1250");
  EXPECT_GT(detected.encoding_confidence, 0.0);
  EXPECT_LT(detected.encoding_confidence, 1.0);
  EXPECT_EQ(detected.cues.front().runs.front().text,
            "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g\xc4\x99\xc5\x9bl\xc4\x85 "
            "ja\xc5\xba\xc5\x84. "
            "Chcia\xc5\x82"
            "bym zobaczy\xc4\x87 ten film.");

  options.auto_detect = false;
  const SrtParseResult fallback = ParseSubRip(polish_1250, options);
  EXPECT_EQ(fallback.detected_encoding, "windows-1252");
  EXPECT_DOUBLE_EQ(fallback.encoding_confidence, 1.0);

  options.auto_detect = true;
  options.encoding_override = "ISO_8859-2";
  const SrtParseResult overridden = ParseSubRip(polish_1250, options);
  EXPECT_EQ(overridden.detected_encoding, "iso-8859-2");
  EXPECT_DOUBLE_EQ(overridden.encoding_confidence, 1.0);
}

TEST(SrtParserTest, AUtf16FallbackSkipsSingleByteDetection) {
  const std::string head = "1\n00:00:00,000 --> 00:00:01,000\n";
  SrtParseOptions options;
  options.auto_detect = true;
  for (const bool little_endian : {true, false}) {
    SCOPED_TRACE(little_endian);
    options.fallback_encoding = little_endian ? "utf-16le" : "utf-16be";
    std::string bare = EncodeUtf16(head, little_endian);
    bare.erase(0, 2U);
    for (int index = 0; index < 6; ++index) {
      bare += little_endian ? "\x9e\x8a" : "\x8a\x9e";
    }
    const SrtParseResult result = ParseSubRip(bare, options);
    ASSERT_EQ(result.cues.size(), 1U);
    EXPECT_EQ(result.detected_encoding, options.fallback_encoding);
  }
}

TEST(SrtParserTest,
     DetectsCyrillicSubtitlesAndKeepsTheFallbackForUnclearBytes) {
  const std::string header = "1\n00:00:00,000 --> 00:00:01,000\n";
  const std::string russian_1251 =
      header +
      "\xcf\xf0\xe8\xe2\xe5\xf2, \xea\xe0\xea \xe4\xe5\xeb\xe0? "
      "\xd1\xe5\xe3\xee\xe4\xed\xff \xf5\xee\xf0\xee\xf8\xe0\xff "
      "\xef\xee\xe3\xee\xe4\xe0.";
  SrtParseOptions options;
  options.fallback_encoding = "windows-1252";
  options.auto_detect = true;
  const SrtParseResult detected = ParseSubRip(russian_1251, options);
  ASSERT_EQ(detected.cues.size(), 1U);
  EXPECT_EQ(detected.detected_encoding, "windows-1251");
  EXPECT_GT(detected.encoding_confidence, 0.0);

  const SrtParseResult unclear = ParseSubRip(header + "\x80", options);
  ASSERT_EQ(unclear.cues.size(), 1U);
  EXPECT_EQ(unclear.detected_encoding, "windows-1252");
  EXPECT_DOUBLE_EQ(unclear.encoding_confidence, 0.0);
}

TEST(SrtParserTest, FeedsIncrementallyAndRejectsUnsupportedEncoding) {
  SrtParser parser;
  EXPECT_TRUE(parser.Feed("1\n00:00:00,000 --> "));
  EXPECT_TRUE(parser.Feed("00:00:01,000\ncaption"));
  EXPECT_EQ(parser.Finish().cues.size(), 1U);

  SrtParseOptions options;
  options.encoding_override = "shift_jis";
  EXPECT_TRUE(ParseSubRip("text", options).cues.empty());
}

TEST(SrtParserTest, TextTrackOverrideReDecodesRetainedSubRipBytes) {
  const std::string input = "1\n00:00:00,000 --> 00:00:01,000\n\x80";
  TextTrack track(TextTrackKind::kSubtitles, "", "", 4096);
  ASSERT_TRUE(track.LoadSubRip(input, "windows-1252", true));
  ASSERT_EQ(track.cues().size(), 1U);
  EXPECT_EQ(track.TextEncoding(), "windows-1252");
  EXPECT_EQ(track.cues().front().runs.front().text, "\xe2\x82\xac");
  ASSERT_TRUE(track.SetEncodingOverride("ISO_8859-1"));
  EXPECT_EQ(track.TextEncoding(), "iso-8859-1");
  EXPECT_EQ(track.cues().front().runs.front().text, "\xc2\x80");
  EXPECT_FALSE(track.SetEncodingOverride("shift_jis"));
  EXPECT_EQ(track.TextEncoding(), "iso-8859-1");
}

}
}
