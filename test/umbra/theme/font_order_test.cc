#include "umbra/theme/font_order.h"

#include <set>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

using List = std::vector<std::string>;

const std::set<std::string> kNone;
const std::set<std::string> kLux = {"lux"};

FontChoice Bundled(const std::string& key) {
  return FontChoice{.source = FontSource::kBundled, .key = key};
}

FontChoice Inherited() {
  return FontChoice{.source = FontSource::kInherited, .key = ""};
}

FontChoice System() {
  return FontChoice{.source = FontSource::kSystem, .key = ""};
}

TEST(FontOrderTest, TheContractDefaultIsInheritedThenSystem) {
  const std::vector<std::string> family = {"inherit", "system"};
  EXPECT_EQ(ResolveFontOrder(family, kNone),
            (std::vector<FontChoice>{Inherited(), System()}));
  EXPECT_FALSE(FontFamilyListProblem(family, kNone).has_value());
}

TEST(FontOrderTest, AnAcceptedBundledFontComesFirstWhenTheTokenListsItFirst) {
  const std::vector<std::string> family = {"lux", "inherit", "system"};
  EXPECT_EQ(ResolveFontOrder(family, kLux),
            (std::vector<FontChoice>{Bundled("lux"), Inherited(), System()}));
}

TEST(FontOrderTest, ARejectedBundledFontIsDroppedAndTheOrderContinues) {
  const std::vector<std::string> family = {"lux", "inherit", "system"};
  EXPECT_EQ(ResolveFontOrder(family, kNone),
            (std::vector<FontChoice>{Inherited(), System()}));
}

TEST(FontOrderTest, TheSystemFontIsAlwaysLastAndEntriesAreNotRepeated) {
  const std::vector<std::string> family = {"system", "inherit", "inherit"};
  EXPECT_EQ(ResolveFontOrder(family, kNone),
            (std::vector<FontChoice>{Inherited(), System()}));
  EXPECT_EQ(ResolveFontOrder(List{}, kNone),
            (std::vector<FontChoice>{System()}));
}

TEST(FontOrderTest, ANamedInstalledFontIsRejected) {
  EXPECT_TRUE(
      FontFamilyListProblem(List{"Helvetica", "system"}, kLux).has_value());
  EXPECT_TRUE(
      FontFamilyListProblem(List{"inherit", "Arial"}, kLux).has_value());
  EXPECT_TRUE(FontFamilyListProblem(List{"lux", "system"}, kNone).has_value());
}

TEST(FontOrderTest, AListThatDoesNotEndWithSystemIsRejected) {
  EXPECT_TRUE(FontFamilyListProblem(List{"inherit"}, kLux).has_value());
  EXPECT_TRUE(FontFamilyListProblem(List{"system", "lux"}, kLux).has_value());
  EXPECT_TRUE(FontFamilyListProblem(List{}, kLux).has_value());
  EXPECT_FALSE(FontFamilyListProblem(List{"lux", "system"}, kLux).has_value());
}

}
}
