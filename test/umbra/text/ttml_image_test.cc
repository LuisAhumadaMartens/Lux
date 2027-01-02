#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "umbra/player/text_track.h"
#include "umbra/text/png_decoder.h"
#include "umbra/text/ttml_parser.h"

namespace umbra::text {
namespace {

constexpr std::string_view kPalette1Base64 =
    "iVBORw0KGgoAAAANSUhEUgAAABAAAAAEAQMAAAC9ei2vAAAABlBMVEUKFB7I0tyCjXXdAAAACk"
    "lE"
    "QVR42mMIDWVcxcC01fiXDwAAAApJREFUejVzgzYAE6EDXD/oTCgAAAAASUVORK5CYII=";

std::string ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_PNG_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::string EmbeddedDocument(
    std::string_view div_attributes,
    std::string_view image_attributes = "imageType='PNG' encoding='Base64'") {
  return "<tt xmlns='http://www.w3.org/ns/ttml' "
         "xmlns:smpte='http://www.smpte-ra.org/schemas/2052-1/2010/smpte-tt' "
         "xmlns:tts='http://www.w3.org/ns/ttml#styling' "
         "tts:extent='320px 240px'><head><metadata>"
         "<smpte:image xml:id='img1' " +
         std::string(image_attributes) + ">\n  " +
         std::string(kPalette1Base64) +
         "\n</smpte:image></metadata><layout>"
         "<region xml:id='r1' tts:origin='80px 60px' "
         "tts:extent='160px 120px'/></layout></head><body><div " +
         std::string(div_attributes) + "/></body></tt>";
}

absl::StatusOr<PngImage> TwoPixelDecoder(std::span<const std::uint8_t> data) {
  if (data.empty()) {
    return absl::InvalidArgumentError("empty");
  }
  PngImage image;
  image.width = 2;
  image.height = 1;
  image.rgba = {1, 2, 3, 4, 5, 6, 7, 8};
  return image;
}

TEST(TtmlImageTest, UsesTheDecoderFromTheOptions) {
  TtmlParserOptions options;
  options.png_decoder = &TwoPixelDecoder;
  const auto parsed = ParseTtml(
      EmbeddedDocument("dur='2s' smpte:backgroundImage='#img1'"), options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  EXPECT_EQ(parsed->bitmap_cues.front().width, 2U);
  EXPECT_EQ(parsed->bitmap_cues.front().rgba.size(), 8U);
}

TEST(TtmlImageTest, EmitsEmbeddedImageIntoItsRegion) {
  const auto parsed = ParseTtml(EmbeddedDocument(
      "begin='1s' end='4s' region='r1' smpte:backgroundImage='#img1'"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->text_cues.empty());
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  EXPECT_FALSE(parsed->undecodable_image);
  const player::BitmapCue& cue = parsed->bitmap_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 1.0);
  EXPECT_DOUBLE_EQ(cue.end_time, 4.0);
  EXPECT_EQ(cue.width, 16U);
  EXPECT_EQ(cue.height, 4U);
  const std::string expected = ReadFixture("palette1.rgba");
  EXPECT_EQ(std::string(cue.rgba.begin(), cue.rgba.end()), expected);
  EXPECT_TRUE(cue.has_region);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 25.0);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 25.0);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 50.0);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 50.0);
}

TEST(TtmlImageTest, UsesTheFullRootWhenNoRegionApplies) {
  const auto parsed =
      ParseTtml(EmbeddedDocument("dur='2s' smpte:backgroundImage='#img1'"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  const player::BitmapCue& cue = parsed->bitmap_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 0.0);
  EXPECT_DOUBLE_EQ(cue.end_time, 2.0);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 0.0);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 0.0);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 100.0);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 100.0);
}

double RootAspectRatioOf(std::string_view root_attributes) {
  std::string document =
      EmbeddedDocument("dur='2s' smpte:backgroundImage='#img1'");
  const std::string marker = "tts:extent='320px 240px'";
  document.replace(document.find(marker), marker.size(),
                   marker + " " + std::string(root_attributes));
  const auto parsed = ParseTtml(document);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  if (!parsed.ok() || parsed->bitmap_cues.size() != 1) {
    return -1;
  }
  return parsed->bitmap_cues.front().root_aspect_ratio;
}

TEST(TtmlImageTest, CarriesTheRootAspectRatio) {
  constexpr std::string_view kParameters =
      "xmlns:ittp='http://www.w3.org/ns/ttml/profile/imsc1#parameter' "
      "xmlns:ttp='http://www.w3.org/ns/ttml#parameter' ";
  EXPECT_DOUBLE_EQ(RootAspectRatioOf(""), 0);
  EXPECT_DOUBLE_EQ(
      RootAspectRatioOf(std::string(kParameters) + "ittp:aspectRatio='4 3'"),
      4.0 / 3.0);
  EXPECT_DOUBLE_EQ(RootAspectRatioOf(std::string(kParameters) +
                                     "ttp:displayAspectRatio=' 16  9 '"),
                   16.0 / 9.0);
  EXPECT_DOUBLE_EQ(
      RootAspectRatioOf(std::string(kParameters) +
                        "ttp:displayAspectRatio='16 9' ittp:aspectRatio='4 3'"),
      16.0 / 9.0);
  for (const std::string_view malformed :
       {"4", "0 3", "4 0", "4 3 2", "-4 3", "4.5 3", "43", "4 3x"}) {
    EXPECT_DOUBLE_EQ(
        RootAspectRatioOf(std::string(kParameters) + "ittp:aspectRatio='" +
                          std::string(malformed) + "'"),
        0)
        << malformed;
  }
}

TEST(TtmlImageTest, ResolvesExternalReferencesFromTheOptions) {
  const std::string document =
      "<tt xmlns='http://www.w3.org/ns/ttml' "
      "xmlns:smpte='http://www.smpte-ra.org/schemas/2052-1/2010/smpte-tt' "
      "xmlns:tts='http://www.w3.org/ns/ttml#styling' "
      "tts:extent='320px 240px'><head><layout>"
      "<region xml:id='area1' tts:origin='80px 60px' "
      "tts:extent='160px 120px'/></layout></head><body>"
      "<div begin='1s' end='9s' region='area1' "
      "smpte:backgroundImage='altText1-img.png'/></body></tt>";
  TtmlParserOptions options;
  options.images["altText1-img.png"] = ReadFixture("w3c_altText1.png");
  const auto parsed = ParseTtml(document, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  const player::BitmapCue& cue = parsed->bitmap_cues.front();
  EXPECT_EQ(cue.width, 160U);
  EXPECT_EQ(cue.height, 120U);
  const std::string expected = ReadFixture("w3c_altText1.rgba");
  EXPECT_EQ(std::string(cue.rgba.begin(), cue.rgba.end()), expected);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 25.0);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 50.0);

  const auto unresolved = ParseTtml(document);
  ASSERT_TRUE(unresolved.ok()) << unresolved.status();
  EXPECT_TRUE(unresolved->bitmap_cues.empty());
}

TEST(TtmlImageTest, SkipsImagesThatCannotBeUsed) {
  for (const std::string_view image_attributes :
       {"imageType='JPEG' encoding='Base64'", "imageType='PNG' encoding='Hex'",
        "encoding='Base64'"}) {
    const auto parsed = ParseTtml(EmbeddedDocument(
        "dur='2s' smpte:backgroundImage='#img1'", image_attributes));
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    EXPECT_TRUE(parsed->bitmap_cues.empty()) << image_attributes;
    EXPECT_TRUE(parsed->undecodable_image) << image_attributes;
  }
  const auto missing =
      ParseTtml(EmbeddedDocument("dur='2s' smpte:backgroundImage='#other'"));
  ASSERT_TRUE(missing.ok()) << missing.status();
  EXPECT_TRUE(missing->bitmap_cues.empty());
  EXPECT_TRUE(missing->undecodable_image);

  std::string corrupt =
      EmbeddedDocument("dur='2s' smpte:backgroundImage='#img1'");
  corrupt.replace(corrupt.find("iVBOR"), 5, "iVBOx");
  const auto damaged = ParseTtml(corrupt);
  ASSERT_TRUE(damaged.ok()) << damaged.status();
  EXPECT_TRUE(damaged->bitmap_cues.empty());
  EXPECT_TRUE(damaged->undecodable_image);
}

TEST(TtmlImageTest, KeepsTextCuesBesideImages) {
  std::string document = EmbeddedDocument(
      "begin='1s' end='3s' region='r1' smpte:backgroundImage='#img1'");
  document.replace(document.find("</body>"), 7,
                   "<div><p begin='0s' end='2s'>Hello</p></div></body>");
  const auto parsed = ParseTtml(document);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->text_cues.size(), 1U);
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  EXPECT_NE(parsed->bitmap_cues.front().id, parsed->text_cues.front().id);
}

TEST(TtmlImageTest, HonoursHiddenContentEmptyIntervalsAndOffsets) {
  const auto hidden = ParseTtml(EmbeddedDocument(
      "dur='2s' tts:display='none' smpte:backgroundImage='#img1'"));
  ASSERT_TRUE(hidden.ok()) << hidden.status();
  EXPECT_TRUE(hidden->bitmap_cues.empty());

  const auto empty =
      ParseTtml(EmbeddedDocument("begin='2s' smpte:backgroundImage='#img1'"));
  ASSERT_TRUE(empty.ok()) << empty.status();
  EXPECT_TRUE(empty->bitmap_cues.empty());

  TtmlParserOptions options;
  options.sample_time_offset = 10.0;
  const auto shifted = ParseTtml(
      EmbeddedDocument("begin='1s' end='6s' smpte:backgroundImage='#img1'"),
      options);
  ASSERT_TRUE(shifted.ok()) << shifted.status();
  ASSERT_EQ(shifted->bitmap_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(shifted->bitmap_cues.front().start_time, 11.0);
  EXPECT_DOUBLE_EQ(shifted->bitmap_cues.front().end_time, 16.0);
}

TEST(TtmlImageTest, BoundsCueCountAndBitmapBytes) {
  std::string document =
      EmbeddedDocument("dur='1s' smpte:backgroundImage='#img1'");
  document.replace(document.find("</body>"), 7,
                   "<div dur='1s' smpte:backgroundImage='#img1'/>"
                   "<div dur='1s' smpte:backgroundImage='#img1'/></body>");
  TtmlParserOptions count_limit;
  count_limit.max_cues = 2;
  EXPECT_FALSE(ParseTtml(document, count_limit).ok());
  count_limit.max_cues = 3;
  const auto counted = ParseTtml(document, count_limit);
  ASSERT_TRUE(counted.ok()) << counted.status();
  EXPECT_EQ(counted->bitmap_cues.size(), 3U);

  TtmlParserOptions byte_limit;
  byte_limit.max_bitmap_bytes = std::size_t{16} * 4 * 4 * 2;
  EXPECT_FALSE(ParseTtml(document, byte_limit).ok());
  byte_limit.max_bitmap_bytes = std::size_t{16} * 4 * 4 * 3;
  EXPECT_TRUE(ParseTtml(document, byte_limit).ok());
}

std::string ElementDocument(std::string_view div_attributes,
                            std::string_view image_attributes,
                            std::string_view layout_attributes = "") {
  return "<tt xmlns='http://www.w3.org/ns/ttml' "
         "xmlns:tts='http://www.w3.org/ns/ttml#styling' "
         "tts:extent='320px 240px'><head><layout>"
         "<region xml:id='r1' tts:origin='80px 60px' "
         "tts:extent='160px 120px' " +
         std::string(layout_attributes) + "/></layout></head><body><div " +
         std::string(div_attributes) + "><image " +
         std::string(image_attributes) + "/></div></body></tt>";
}

TtmlParserOptions OptionsWithSidecar() {
  TtmlParserOptions options;
  options.png_decoder = &TwoPixelDecoder;
  options.images["picture.png"] = "pixels";
  return options;
}

TEST(TtmlImageElementTest, EmitsTheImageIntoItsRegionWithTheDivisionTiming) {
  const auto parsed =
      ParseTtml(ElementDocument("begin='1s' end='4s' region='r1'",
                                "src='picture.png' type='image/png'"),
                OptionsWithSidecar());
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->text_cues.empty());
  EXPECT_FALSE(parsed->undecodable_image);
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  const player::BitmapCue& cue = parsed->bitmap_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 1.0);
  EXPECT_DOUBLE_EQ(cue.end_time, 4.0);
  EXPECT_EQ(cue.width, 2U);
  EXPECT_TRUE(cue.has_region);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 25.0);
  EXPECT_DOUBLE_EQ(cue.region_y_percent, 25.0);
  EXPECT_DOUBLE_EQ(cue.region_width_percent, 50.0);
  EXPECT_DOUBLE_EQ(cue.region_height_percent, 50.0);
}

TEST(TtmlImageElementTest, ResolvesItsOwnTimingAndRegion) {
  const auto parsed = ParseTtml(
      ElementDocument("begin='1s' end='9s'",
                      "src='picture.png' begin='1s' dur='2s' region='r1'"),
      OptionsWithSidecar());
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  const player::BitmapCue& cue = parsed->bitmap_cues.front();
  EXPECT_DOUBLE_EQ(cue.start_time, 2.0);
  EXPECT_DOUBLE_EQ(cue.end_time, 4.0);
  EXPECT_DOUBLE_EQ(cue.region_x_percent, 25.0);
}

TEST(TtmlImageElementTest, EndsWithTheSampleWhenNothingElseEndsIt) {
  TtmlParserOptions options = OptionsWithSidecar();
  const std::string document =
      ElementDocument("begin='1s'", "src='picture.png'");
  EXPECT_FALSE(ParseTtml(document, options).ok());
  options.implicit_end = 5.0;
  const auto parsed = ParseTtml(document, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  EXPECT_DOUBLE_EQ(parsed->bitmap_cues.front().start_time, 1.0);
  EXPECT_DOUBLE_EQ(parsed->bitmap_cues.front().end_time, 5.0);
}

TEST(TtmlImageElementTest, TakesAnEmbeddedImageByReference) {
  std::string document = EmbeddedDocument("dur='2s' region='r1'");
  document.replace(document.find("region='r1'/>"), 13,
                   "region='r1'><image src='#img1'/></div>");
  const auto parsed = ParseTtml(document);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  EXPECT_EQ(parsed->bitmap_cues.front().width, 16U);
}

TEST(TtmlImageElementTest, WarnsAboutMissingAndUnsupportedImages) {
  for (const std::string_view image_attributes :
       {std::string_view("src='missing.png'"),
        std::string_view("src='#missing'"),
        std::string_view("src='picture.png' type='image/jpeg'")}) {
    const auto parsed =
        ParseTtml(ElementDocument("dur='2s' region='r1'", image_attributes),
                  OptionsWithSidecar());
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    EXPECT_TRUE(parsed->bitmap_cues.empty()) << image_attributes;
    EXPECT_TRUE(parsed->undecodable_image) << image_attributes;
  }
}

TEST(TtmlImageElementTest, IgnoresHiddenAndSourcelessImages) {
  for (const std::string& document :
       {ElementDocument("dur='2s' region='r1'",
                        "src='picture.png' tts:display='none'"),
        ElementDocument("dur='2s' region='r1' tts:display='none'",
                        "src='picture.png'"),
        ElementDocument("dur='2s' region='r1'", "src='picture.png'",
                        "tts:display='none'"),
        ElementDocument("dur='2s' region='r1'", "type='image/png'")}) {
    const auto parsed = ParseTtml(document, OptionsWithSidecar());
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    EXPECT_TRUE(parsed->bitmap_cues.empty()) << document;
    EXPECT_FALSE(parsed->undecodable_image) << document;
  }
}

TEST(TtmlImageElementTest, CountsAgainstTheCueAndBitmapLimits) {
  TtmlParserOptions options = OptionsWithSidecar();
  const std::string document =
      ElementDocument("dur='2s' region='r1'", "src='picture.png'");
  options.max_bitmap_bytes = 7;
  EXPECT_FALSE(ParseTtml(document, options).ok());
  options.max_bitmap_bytes = 8;
  EXPECT_TRUE(ParseTtml(document, options).ok());
}

}
}
