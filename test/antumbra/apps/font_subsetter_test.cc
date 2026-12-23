#include "font_subsetter.h"

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "subset_font_support.h"
#include "umbra/theme/theme_fonts.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;
using subset_testing::OpenFont;
using subset_testing::SubsetFontSpec;

theme::FontSubsetRequest Request(std::vector<theme::CodepointRange> ranges,
                                 std::vector<std::string> features) {
  return theme::FontSubsetRequest{.ranges = std::move(ranges),
                                  .features = std::move(features),
                                  .licence_text = {}};
}

theme::FontSubsetOutcome Subset(const SubsetFontSpec& spec,
                                const theme::FontSubsetRequest& request) {
  return SubsetFont(subset_testing::SubsetFont(spec), request);
}

TEST(FontSubsetterTest, TheFixtureFontHoldsEveryCodepointBeforeSubsetting) {
  const OpenFont font(subset_testing::SubsetFont(SubsetFontSpec{}));
  EXPECT_EQ(font.Unicodes(),
            (std::set<uint32_t>{0x41, 0x42, 0xE9, 0x416, 0x4E2D}));
  EXPECT_EQ(font.Features(), (std::set<std::string>{"smcp", "tnum"}));
}

TEST(FontSubsetterTest, TheDefaultRangesKeepExactlyTheLatinCodepoints) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{}, Request(theme::DefaultSubsetRanges(), {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  const OpenFont subset(outcome.bytes);
  EXPECT_EQ(subset.Unicodes(), (std::set<uint32_t>{0x41, 0x42, 0xE9}));
}

TEST(FontSubsetterTest, DeclaredRangesKeepExactlyTheCodepointsTheyCover) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{},
             Request({theme::CodepointRange{.first = 0x0416, .last = 0x0416},
                      theme::CodepointRange{.first = 0x4E00, .last = 0x4FFF}},
                     {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  const OpenFont subset(outcome.bytes);
  EXPECT_EQ(subset.Unicodes(), (std::set<uint32_t>{0x416, 0x4E2D}));
}

TEST(FontSubsetterTest, TnumSurvivesAndUnlistedFeaturesAreDropped) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{}, Request(theme::DefaultSubsetRanges(), {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_EQ(OpenFont(outcome.bytes).Features(),
            (std::set<std::string>{"tnum"}));
}

TEST(FontSubsetterTest, ListedFeaturesAreKeptBesideTnum) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{},
             Request(theme::DefaultSubsetRanges(), {"smcp", "tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_EQ(OpenFont(outcome.bytes).Features(),
            (std::set<std::string>{"smcp", "tnum"}));
}

TEST(FontSubsetterTest, SubsettingTwiceGivesByteIdenticalFonts) {
  const std::string font = subset_testing::SubsetFont(SubsetFontSpec{});
  const theme::FontSubsetRequest request =
      Request(theme::DefaultSubsetRanges(), {"tnum"});
  const theme::FontSubsetOutcome first = SubsetFont(font, request);
  const theme::FontSubsetOutcome second = SubsetFont(font, request);
  ASSERT_TRUE(first.ok) << first.message;
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_EQ(first.bytes, second.bytes);
  EXPECT_LT(first.bytes.size(), font.size());
}

TEST(FontSubsetterTest, ABytesStringThatIsNotAFontFails) {
  const theme::FontSubsetOutcome outcome =
      SubsetFont("not a font", Request(theme::DefaultSubsetRanges(), {}));
  EXPECT_FALSE(outcome.ok);
  EXPECT_FALSE(outcome.message.empty());
}

TEST(FontSubsetterTest, AReservedFontNameStillInUseIsReported) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{.copyright =
                                "Copyright 2026 Example. All Rights Reserved. "
                                "With Reserved Font Name \"Example Sans\".",
                            .family = "Example Sans",
                            .padding_glyphs = 0,
                            .padding_points = 0},
             Request(theme::DefaultSubsetRanges(), {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_EQ(outcome.reserved_names, (std::vector<std::string>{"Example Sans"}));
}

TEST(FontSubsetterTest, ARenamedFontReportsNothing) {
  const theme::FontSubsetOutcome outcome = Subset(
      SubsetFontSpec{.copyright =
                         "Copyright 2026 Example. With Reserved Font Name "
                         "\"Example Sans\".",
                     .family = "Lux Theme Sans",
                     .padding_glyphs = 0,
                     .padding_points = 0},
      Request(theme::DefaultSubsetRanges(), {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_TRUE(outcome.reserved_names.empty());
}

TEST(FontSubsetterTest, AFontWithoutAReservedNameReportsNothing) {
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{}, Request(theme::DefaultSubsetRanges(), {"tnum"}));
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_TRUE(outcome.reserved_names.empty());
}

TEST(FontSubsetterTest, ReservedFontNamesAreReadFromEveryQuotingStyle) {
  EXPECT_EQ(ReservedFontNames("Reserved Font Name \"Foo\" and 'Bar'."),
            (std::vector<std::string>{"Foo", "Bar"}));
  EXPECT_EQ(ReservedFontNames("reserved font names \xE2\x80\x9C"
                              "Foo Sans\xE2\x80\x9D"),
            (std::vector<std::string>{"Foo Sans"}));
  EXPECT_TRUE(
      ReservedFontNames("Copyright 2026. All rights reserved.").empty());
  EXPECT_TRUE(ReservedFontNames("Reserved Font Name \"unterminated").empty());
  EXPECT_TRUE(
      ReservedFontNames("with Reserved Font Name \"unterminated").empty());
}

TEST(FontSubsetterTest, AnUnquotedDeclarationIsReadUpToItsSentenceEnd) {
  EXPECT_EQ(ReservedFontNames("Copyright 2026 A, with Reserved Font Name Foo."),
            (std::vector<std::string>{"Foo"}));
  EXPECT_EQ(ReservedFontNames(
                "with Reserved Font Names Foo Sans and Bar (http://a.example)"),
            (std::vector<std::string>{"Foo Sans", "Bar"}));
  EXPECT_EQ(ReservedFontNames("with\nReserved Font Name: 'Foo', 'Bar'."),
            (std::vector<std::string>{"Foo", "Bar"}));
}

TEST(FontSubsetterTest, ALabelledDeclarationNeedsNoLeadingWith) {
  EXPECT_EQ(ReservedFontNames("Reserved Font Name: Example Sans."),
            (std::vector<std::string>{"Example Sans"}));
}

TEST(FontSubsetterTest, TheLicenceTermsDeclareNoName) {
  EXPECT_TRUE(
      ReservedFontNames(
          "\"Reserved Font Name\" refers to any names specified as such after "
          "the copyright statement(s). \"Original Version\" refers to the "
          "collection of Font Software components.\n3) No Modified Version of "
          "the Font Software may use the Reserved Font Name(s) unless explicit "
          "written permission is granted.")
          .empty());
  EXPECT_TRUE(ReservedFontNames("with Reserved Font Name <Reserved Font Name>.")
                  .empty());
  EXPECT_TRUE(ReservedFontNames("with no Reserved Font Name.").empty());
}

TEST(FontSubsetterTest, AReservedNameDeclaredOnlyInTheLicenceFileIsReported) {
  theme::FontSubsetRequest request =
      Request(theme::DefaultSubsetRanges(), {"tnum"});
  request.licence_text =
      "Copyright 2026 Example, with Reserved Font Name Example.";
  const theme::FontSubsetOutcome outcome =
      Subset(SubsetFontSpec{.copyright = "Copyright 2026 Example.",
                            .family = "Example Sans",
                            .padding_glyphs = 0,
                            .padding_points = 0},
             request);
  ASSERT_TRUE(outcome.ok) << outcome.message;
  EXPECT_EQ(outcome.reserved_names, (std::vector<std::string>{"Example"}));
}

}
}
