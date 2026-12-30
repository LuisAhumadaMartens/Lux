#include <algorithm>
#include <cstddef>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "umbra/base/json.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

std::string Normalise(std::string_view source) {
  const absl::StatusOr<SvgIcon> icon = ReadSvgIcon(source);
  EXPECT_TRUE(icon.ok()) << icon.status() << " for " << source;
  if (!icon.ok()) {
    return {};
  }
  const absl::StatusOr<std::string> text = WriteSvgIcon(*icon);
  EXPECT_TRUE(text.ok()) << text.status();
  return text.ok() ? *text : std::string();
}

std::string Icon(std::string_view children) {
  return absl::StrCat("<svg viewBox='0 0 24 24'>", children, "</svg>");
}

void ExpectSameCommands(const SvgIcon& first, const SvgIcon& second) {
  ASSERT_EQ(first.nodes.size(), second.nodes.size());
  for (size_t index = 0; index < first.nodes.size(); ++index) {
    const auto& left = first.nodes[index].commands;
    const auto& right = second.nodes[index].commands;
    ASSERT_EQ(left.size(), right.size()) << index;
    for (size_t command = 0; command < left.size(); ++command) {
      EXPECT_EQ(left[command].op, right[command].op);
      EXPECT_EQ(left[command].end.x, right[command].end.x);
      EXPECT_EQ(left[command].end.y, right[command].end.y);
      if (left[command].op == SvgOp::kCubic) {
        EXPECT_EQ(left[command].control1.x, right[command].control1.x);
        EXPECT_EQ(left[command].control1.y, right[command].control1.y);
        EXPECT_EQ(left[command].control2.x, right[command].control2.x);
        EXPECT_EQ(left[command].control2.y, right[command].control2.y);
      }
    }
  }
}

TEST(SvgWriterTest, WritesAbsoluteCommandsWithTheShortestExactNumbers) {
  EXPECT_EQ(Normalise(Icon("<path d='m 1.50 2 l 3 4 h 2 v -1 z'/>")),
            "<svg viewBox=\"0 0 24 24\"><path d=\"M1.5 2 L4.5 6 L6.5 6 L6.5 5 "
            "Z\"/></svg>");
}

TEST(SvgWriterTest, WritesEveryBasicShapeAsAPath) {
  const std::string text =
      Normalise(Icon("<rect x='1' y='2' width='4' height='3'/>"
                     "<circle cx='5' cy='5' r='2'/>"
                     "<line x1='0' y1='0' x2='3' y2='3' stroke='currentColor'/>"
                     "<polygon points='0,0 4,0 4,4'/>"));
  EXPECT_EQ(text.find("<rect"), std::string::npos) << text;
  EXPECT_EQ(text.find("<circle"), std::string::npos) << text;
  EXPECT_EQ(text.find("<line"), std::string::npos) << text;
  EXPECT_EQ(text.find("<polygon"), std::string::npos) << text;
  EXPECT_EQ(text.find(" cx="), std::string::npos) << text;
  EXPECT_NE(text.find("<path d=\"M1 2 L5 2 L5 5 L1 5 Z\"/>"), std::string::npos)
      << text;
  EXPECT_NE(text.find("stroke=\"currentColor\""), std::string::npos) << text;
}

TEST(SvgWriterTest, SortsAttributesAndKeepsNestingAndParts) {
  EXPECT_EQ(
      Normalise("<svg viewBox='0 0 24 24' xmlns='http://www.w3.org/2000/svg'>"
                "<defs><linearGradient id='g' x2='100%' x1='0'>"
                "<stop offset='0' stop-color='currentColor'/>"
                "<stop offset='1.0' stop-color='currentColor'/>"
                "</linearGradient></defs>"
                "<g opacity='0.50'><path id='part' fill='url(#g)' "
                "data-token='color.accent' d='M0 0L1 1'/></g></svg>"),
      "<svg viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\">"
      "<defs><linearGradient id=\"g\" x1=\"0\" x2=\"100%\">"
      "<stop offset=\"0\" stop-color=\"currentColor\"/>"
      "<stop offset=\"1\" stop-color=\"currentColor\"/>"
      "</linearGradient></defs>"
      "<g opacity=\"0.5\"><path d=\"M0 0 L1 1\" data-token=\"color.accent\" "
      "fill=\"url(#g)\" id=\"part\"/></g></svg>");
}

TEST(SvgWriterTest, NormalisesNumbersInPresentationAttributes) {
  const std::string text = Normalise(
      Icon("<path d='M0 0L1 1' stroke='currentColor' stroke-width='2.0' "
           "stroke-dasharray='1 2,3' stroke-dashoffset='+.50'/>"));
  EXPECT_NE(text.find("stroke-width=\"2\""), std::string::npos) << text;
  EXPECT_NE(text.find("stroke-dasharray=\"1,2,3\""), std::string::npos) << text;
  EXPECT_NE(text.find("stroke-dashoffset=\"0.5\""), std::string::npos) << text;
}

TEST(SvgWriterTest, DropsPathsWithoutGeometryAndKeepsTheirPaint) {
  EXPECT_EQ(Normalise(Icon("<path fill='none'/>")),
            "<svg viewBox=\"0 0 24 24\"><path fill=\"none\"/></svg>");
}

TEST(SvgWriterTest, WritesLargeAndTinyNumbersThatReadBackExactly) {
  const std::string text = Normalise(
      Icon("<path d='M1e-7 123456789012345678 L0.1 0.30000000000000004'/>"));
  const absl::StatusOr<SvgIcon> reread = ReadSvgIcon(text);
  const absl::StatusOr<SvgIcon> source = ReadSvgIcon(
      Icon("<path d='M1e-7 123456789012345678 L0.1 0.30000000000000004'/>"));
  ASSERT_TRUE(reread.ok()) << reread.status() << text;
  ASSERT_TRUE(source.ok());
  ExpectSameCommands(*source, *reread);
}

TEST(SvgWriterTest, ArcsAreRoundedSoThatEveryPlatformWritesTheSame) {
  const std::string text =
      Normalise(Icon("<circle cx='12' cy='12' r='4'/>"
                     "<path d='M7 3a3.3 2.1 20 0 1 4.7 1.9'/>"));
  size_t longest = 0;
  size_t decimals = 0;
  bool fraction = false;
  for (const char letter : text) {
    const bool digit = letter >= '0' && letter <= '9';
    decimals = fraction && digit ? decimals + 1 : 0;
    fraction = letter == '.' || (fraction && digit);
    longest = std::max(longest, decimals);
  }
  EXPECT_EQ(longest, 9U) << text;
}

TEST(SvgWriterTest, NormalisingTwiceChangesNothing) {
  const std::string once =
      Normalise(Icon("<path d='M2 2 a3 3 0 1 1 6 0 q1 1 2 2 t3 3 s1 2 4 4 z'/>"
                     "<ellipse cx='3' cy='3' rx='2' ry='1.5'/>"));
  EXPECT_EQ(Normalise(once), once);
  const absl::StatusOr<SvgIcon> first = ReadSvgIcon(once);
  const absl::StatusOr<SvgIcon> second = ReadSvgIcon(Normalise(once));
  ASSERT_TRUE(first.ok() && second.ok());
  ExpectSameCommands(*first, *second);
}

TEST(SvgWriterTest, EveryDesignIconSurvivesNormalisation) {
  std::ifstream file(LUX_ICON_CATALOGUE, std::ios::binary);
  const std::string catalogue_text{std::istreambuf_iterator<char>(file),
                                   std::istreambuf_iterator<char>()};
  const auto catalogue = base::ParseJson(catalogue_text, {});
  ASSERT_TRUE(catalogue.ok()) << catalogue.status();
  const auto* icons = catalogue->Find("icons");
  ASSERT_NE(icons, nullptr);
  const auto* entries = std::get_if<base::JsonValue::Array>(&icons->value);
  ASSERT_NE(entries, nullptr);
  ASSERT_FALSE(entries->empty());
  for (const auto& entry : *entries) {
    const auto* data = std::get_if<std::string>(&entry.Find("path")->value);
    ASSERT_NE(data, nullptr);
    const std::string source = Icon(absl::StrCat("<path d='", *data, "'/>"));
    const absl::StatusOr<SvgIcon> original = ReadSvgIcon(source);
    ASSERT_TRUE(original.ok()) << original.status();
    const std::string text = Normalise(source);
    const absl::StatusOr<SvgIcon> reread = ReadSvgIcon(text);
    ASSERT_TRUE(reread.ok()) << reread.status() << text;
    ExpectSameCommands(*original, *reread);
    EXPECT_EQ(Normalise(text), text);
  }
}

TEST(SvgWriterTest, RefusesAnIconWithoutNodes) {
  EXPECT_FALSE(WriteSvgIcon(SvgIcon{}).ok());
}

}
}
