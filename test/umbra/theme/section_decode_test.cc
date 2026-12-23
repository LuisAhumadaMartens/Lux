#include "umbra/theme/section_decode.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

TEST(SectionDecodeTest, ReadsTheTokensOfEachType) {
  const auto tokens = DecodeTokensSection(
      R"({"palette":"srgb","tokens":{)"
      R"("a":{"type":"color","value":{"space":"srgb","red":0.5,"green":0,)"
      R"("blue":1,"alpha":0.25}},)"
      R"("b":{"type":"dimension","value":12},)"
      R"("c":{"type":"shadow","value":[{"color":{"space":"srgb","red":0,)"
      R"("green":0,"blue":0,"alpha":1}}]}}})");
  ASSERT_TRUE(tokens.ok()) << tokens.status();
  ASSERT_EQ(tokens->size(), 3U);
  ASSERT_EQ(tokens->at("a").colours.size(), 1U);
  EXPECT_DOUBLE_EQ(tokens->at("a").colours.front().red, 0.5);
  EXPECT_DOUBLE_EQ(tokens->at("a").colours.front().alpha, 0.25);
  EXPECT_EQ(tokens->at("b").type, "dimension");
  EXPECT_TRUE(tokens->at("b").colours.empty());
  EXPECT_EQ(tokens->at("c").colours.size(), 1U);
}

TEST(SectionDecodeTest, ReadsAnIconWithItsCommands) {
  const auto icons = DecodeIconsSection(
      R"({"icons":{"play":{"view_box":[0,0,24,24],"nodes":[)"
      R"({"element":"svg","parent":null,"attributes":{},"commands":[]},)"
      R"({"element":"path","parent":0,"attributes":{"fill":"currentColor"},)"
      R"("commands":[["M",1,2],["L",3,4],["C",1,2,3,4,5,6],["Z"]]}]}}})");
  ASSERT_TRUE(icons.ok()) << icons.status();
  const SvgIcon& play = icons->at("play");
  ASSERT_EQ(play.nodes.size(), 2U);
  EXPECT_EQ(play.nodes[1].parent, 0U);
  EXPECT_EQ(play.nodes[1].attributes.at("fill"), "currentColor");
  ASSERT_EQ(play.nodes[1].commands.size(), 4U);
  EXPECT_EQ(play.nodes[1].commands[2].op, SvgOp::kCubic);
  EXPECT_DOUBLE_EQ(play.nodes[1].commands[2].control2.y, 4);
  EXPECT_DOUBLE_EQ(play.nodes[1].commands[2].end.x, 5);
}

TEST(SectionDecodeTest, ReadsTheThemeIdentifier) {
  const auto id = DecodeThemeId(R"({"theme":"cat.example"})");
  ASSERT_TRUE(id.ok()) << id.status();
  EXPECT_EQ(*id, "cat.example");
}

TEST(SectionDecodeTest, RefusesMalformedSections) {
  for (const std::string_view body :
       {std::string_view(""), std::string_view("[]"), std::string_view("{}"),
        std::string_view(R"({"tokens":{"a":1}})"),
        std::string_view(R"({"tokens":{"a":{"type":"color"}}})"),
        std::string_view(
            R"({"tokens":{"a":{"type":"shadow","value":[1]}}})")}) {
    EXPECT_FALSE(DecodeTokensSection(body).ok()) << body;
    EXPECT_FALSE(DecodeThemeId(body).ok()) << body;
  }
  const std::string node = R"({"icons":{"a":{"view_box":[0,0,1,1],"nodes":[)";
  for (const std::string_view bad :
       {std::string_view(
            R"({"element":"svg","parent":0,"attributes":{},"commands":[]})"),
        std::string_view(R"({"element":"svg","parent":null,"attributes":{},)"
                         R"("commands":[["M",1]]})"),
        std::string_view(R"({"element":"svg","parent":null,"attributes":{},)"
                         R"("commands":[["Q",1,2]]})"),
        std::string_view(R"({"element":"svg","parent":null,)"
                         R"("attributes":{"fill":1},"commands":[]})")}) {
    EXPECT_FALSE(DecodeIconsSection(node + std::string(bad) + "]}}}").ok())
        << bad;
  }
  EXPECT_FALSE(
      DecodeIconsSection(R"({"icons":{"a":{"view_box":[0,0,1],"nodes":[]}}})")
          .ok());
}

TEST(SectionDecodeTest, EveryOfficialThemeDecodesInEveryContext) {
  for (const std::string name : {"classic", "edge", "inline"}) {
    std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/" + name + ".luxc",
                       std::ios::binary);
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>());
    std::optional<CompiledTheme> compiled = ReadCompiledTheme(bytes);
    ASSERT_TRUE(compiled.has_value()) << name;
    const std::string expected(compiled->id);
    std::vector<Diagnostic> diagnostics;
    const std::unique_ptr<ThemeFeed> feed = OpenCompiledTheme(
        *std::move(compiled), {}, Palette::kSrgb, diagnostics);
    ASSERT_NE(feed, nullptr) << name;
    const auto body = [&feed](ThemeSection section) -> const std::string& {
      return feed->Bodies().at(static_cast<size_t>(section));
    };
    for (const bool high : {false, true}) {
      Contexts contexts = feed->DefaultContexts();
      contexts.high_contrast = high;
      contexts.reduced_motion = high;
      ASSERT_TRUE(feed->Select(Palette::kSrgb, contexts, diagnostics));
      const auto tokens = DecodeTokensSection(body(ThemeSection::kTokens));
      ASSERT_TRUE(tokens.ok()) << name << " " << tokens.status();
      EXPECT_FALSE(tokens->empty());
      const auto icons = DecodeIconsSection(body(ThemeSection::kIcons));
      ASSERT_TRUE(icons.ok()) << name << " " << icons.status();
      EXPECT_FALSE(icons->empty());
      const auto id = DecodeThemeId(body(ThemeSection::kPalette));
      ASSERT_TRUE(id.ok()) << id.status();
      EXPECT_EQ(*id, expected);
    }
  }
}

}
}
