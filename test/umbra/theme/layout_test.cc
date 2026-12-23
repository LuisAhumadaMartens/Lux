#include "umbra/theme/layout.h"

#include <algorithm>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::Parse;
using manifest_testing::ReadText;

base::JsonValue Fixture(const std::string& name) {
  return Parse(ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/", name)));
}

LayoutSet Read(const base::JsonValue& manifest) {
  const auto* root = std::get_if<base::JsonValue::Object>(&manifest.value);
  EXPECT_NE(root, nullptr);
  return ReadLayouts(*root, EmbeddedContract());
}

LayoutSet ReadFixture(const std::string& name) { return Read(Fixture(name)); }

base::JsonValue::Object& Layouts(base::JsonValue& manifest) {
  auto& root = std::get<base::JsonValue::Object>(manifest.value);
  const auto found = std::ranges::find_if(
      root,
      [](const base::JsonMember& member) { return member.key == "layouts"; });
  return std::get<base::JsonValue::Object>(found->value.value);
}

std::vector<std::string> RegionNames(const ThemeLayout& layout) {
  std::vector<std::string> names;
  names.reserve(layout.regions.size());
  for (const LayoutRegion& region : layout.regions) {
    names.push_back(region.name);
  }
  return names;
}

TEST(ThemeLayoutReadTest, ReadsEveryLayoutOfTheHarbourExample) {
  const LayoutSet set = ReadFixture("harbour.theme.json");
  ASSERT_EQ(set.layouts.size(), 2U);
  const ThemeLayout* edge = set.Find("edge");
  const ThemeLayout* hybrid = set.Find("hybrid");
  ASSERT_NE(edge, nullptr);
  ASSERT_NE(hybrid, nullptr);
  EXPECT_EQ(edge->classes,
            (std::vector<std::string>{"desktop", "mobile", "tv"}));
  EXPECT_EQ(hybrid->classes, std::vector<std::string>{"mobile"});
  EXPECT_EQ(edge->rest, "trailing");
  EXPECT_EQ(hybrid->rest, "top_trailing");
  ASSERT_NE(edge->FindSlot("leading"), nullptr);
  EXPECT_EQ(edge->FindSlot("leading")->controls,
            (std::vector<std::string>{"play_pause", "mute", "volume", "live"}));
  EXPECT_EQ(edge->FindSlot("centre"), nullptr);
  EXPECT_EQ(set.defaults.at("desktop"), "edge");
  EXPECT_EQ(set.defaults.at("mobile"), "hybrid");
  EXPECT_EQ(set.defaults.at("tv"), "edge");
}

TEST(ThemeLayoutReadTest,
     ReadsRegionsInTheOrderOfTheContractWhateverTheKeyOrder) {
  const LayoutSet set = ReadFixture("harbour.theme.json");
  EXPECT_EQ(RegionNames(*set.Find("edge")),
            (std::vector<std::string>{"bottom", "edge"}));
  EXPECT_EQ(RegionNames(*set.Find("hybrid")),
            (std::vector<std::string>{"top", "centre", "bottom", "edge"}));
}

TEST(ThemeLayoutReadTest, ReadsRowsItemsGrowthAndSurfaces) {
  const LayoutSet set = ReadFixture("harbour.theme.json");
  const ThemeLayout& edge = *set.Find("edge");
  EXPECT_EQ(edge.regions[0].surface, "dock");
  ASSERT_EQ(edge.regions[0].rows.size(), 1U);
  const std::vector<LayoutItem>& items = edge.regions[0].rows[0].items;
  ASSERT_EQ(items.size(), 4U);
  EXPECT_EQ(items[0].kind, LayoutItemKind::kSlot);
  EXPECT_EQ(items[0].slot, "leading");
  EXPECT_FALSE(items[0].grow);
  EXPECT_EQ(items[1].kind, LayoutItemKind::kSpacer);
  EXPECT_TRUE(items[1].grow);
  EXPECT_EQ(items[2].kind, LayoutItemKind::kTimeSecondary);
  EXPECT_EQ(edge.regions[1].surface, "bare");
  EXPECT_EQ(edge.regions[1].rows[0].items[0].kind, LayoutItemKind::kProgress);
  EXPECT_TRUE(edge.regions[1].rows[0].items[0].grow);
}

TEST(ThemeLayoutReadTest, ReadsTheOtherExamples) {
  const LayoutSet slate = ReadFixture("slate.theme.json");
  EXPECT_NE(slate.Find("two_row"), nullptr);
  EXPECT_NE(slate.Find("two_row_tv"), nullptr);
  EXPECT_EQ(slate.defaults.at("tv"), "two_row_tv");
  const LayoutSet thread = ReadFixture("thread.theme.json");
  ASSERT_EQ(thread.layouts.size(), 1U);
  EXPECT_TRUE(thread.layouts[0].Serves("tv"));
}

TEST(ThemeLayoutReadTest, AManifestWithoutLayoutsHasNone) {
  const LayoutSet set = Read(Parse(R"({"id":"empty"})"));
  EXPECT_TRUE(set.layouts.empty());
  EXPECT_TRUE(set.defaults.empty());
}

TEST(LayoutSelectorTest, AnEmptyOverrideSelectsTheDefaultOfTheClass) {
  LayoutSelector selector(ReadFixture("harbour.theme.json"));
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("desktop", "", diagnostics));
  EXPECT_EQ(selector.Current()->name, "edge");
  ASSERT_TRUE(selector.Select("mobile", "", diagnostics));
  EXPECT_EQ(selector.Current()->name, "hybrid");
  EXPECT_TRUE(diagnostics.empty());
}

TEST(LayoutSelectorTest, HarbourMobileSelectsHybridWhateverTheKeyOrder) {
  base::JsonValue manifest = Fixture("harbour.theme.json");
  std::ranges::reverse(Layouts(manifest));
  const LayoutSet reversed = Read(manifest);
  ASSERT_EQ(reversed.layouts.size(), 2U);
  EXPECT_EQ(reversed.layouts[0].name, "hybrid");
  LayoutSelector selector(reversed);
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("mobile", "", diagnostics));
  EXPECT_EQ(selector.Current()->name, "hybrid");
  LayoutSelector forward(ReadFixture("harbour.theme.json"));
  ASSERT_TRUE(forward.Select("mobile", "", diagnostics));
  EXPECT_EQ(forward.Current()->name, "hybrid");
}

TEST(LayoutSelectorTest, ANamedOverrideMustServeTheClass) {
  LayoutSelector selector(ReadFixture("harbour.theme.json"));
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("mobile", "edge", diagnostics));
  EXPECT_EQ(selector.Current()->name, "edge");
}

TEST(LayoutSelectorTest, AnOverrideThatDoesNotServeTheClassKeepsThePrevious) {
  LayoutSelector selector(ReadFixture("harbour.theme.json"));
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("mobile", "", diagnostics));
  const std::shared_ptr<const ThemeLayout> before = selector.Current();
  EXPECT_FALSE(selector.Select("tv", "hybrid", diagnostics));
  ASSERT_EQ(diagnostics.size(), 1U);
  EXPECT_EQ(diagnostics[0].rule, "theme.layout.select");
  EXPECT_NE(diagnostics[0].message.find("hybrid"), std::string::npos);
  EXPECT_NE(diagnostics[0].message.find("tv"), std::string::npos);
  EXPECT_EQ(selector.Current(), before);
}

TEST(LayoutSelectorTest, AnUnknownLayoutOrClassFailsAndKeepsThePrevious) {
  LayoutSelector selector(ReadFixture("harbour.theme.json"));
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("desktop", "", diagnostics));
  const std::shared_ptr<const ThemeLayout> before = selector.Current();
  EXPECT_FALSE(selector.Select("desktop", "missing", diagnostics));
  EXPECT_FALSE(selector.Select("watch", "", diagnostics));
  EXPECT_EQ(diagnostics.size(), 2U);
  EXPECT_EQ(selector.Current(), before);
}

TEST(LayoutSelectorTest, ReselectingTheSameLayoutKeepsTheSameObject) {
  LayoutSelector selector(ReadFixture("harbour.theme.json"));
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(selector.Select("desktop", "", diagnostics));
  const std::shared_ptr<const ThemeLayout> first = selector.Current();
  ASSERT_TRUE(selector.Select("desktop", "edge", diagnostics));
  EXPECT_EQ(selector.Current(), first);
}

}
}
