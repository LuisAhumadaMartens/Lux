#include <map>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::Edit;
using manifest_testing::FilesFor;
using manifest_testing::Parse;
using manifest_testing::ReadText;
using manifest_testing::Serialise;
using testing_support::Describe;
using testing_support::HasRule;

struct Step {
  std::string operation;
  std::string pointer;
  std::string value;
};

std::vector<Diagnostic> ValidateHarbour(
    const std::vector<Step>& steps, const ThemeFiles& extra = {},
    const std::vector<std::string>& drop = {}) {
  base::JsonValue manifest =
      Parse(ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/harbour.theme.json")));
  for (const Step& step : steps) {
    Edit(manifest, step.operation, step.pointer, Parse(step.value));
  }
  const Contract& contract = EmbeddedContract();
  ThemeFiles files = FilesFor(Serialise(manifest), contract);
  for (const auto& [path, content] : extra) {
    files[path] = content;
  }
  for (const std::string& path : drop) {
    files.erase(path);
  }
  std::vector<Diagnostic> diagnostics;
  ValidateTheme(files, contract, diagnostics);
  return diagnostics;
}

TEST(ManifestFontsTest, TheExampleFontsValidate) {
  const std::vector<Diagnostic> diagnostics = ValidateHarbour({});
  EXPECT_FALSE(HasErrors(diagnostics)) << Describe(diagnostics);
}

TEST(ManifestFontsTest, ALicenceFileIsRequiredAndMustHaveText) {
  EXPECT_TRUE(HasRule(ValidateHarbour({}, {}, {"fonts/ofl.txt"}),
                      "theme.font.licence_file"));
  EXPECT_TRUE(HasRule(ValidateHarbour({}, {{"fonts/ofl.txt", ""}}),
                      "theme.font.licence_file"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/licenceFile",
                                        R"("fonts/ofl.pdf")"}}),
                      "theme.font.licence_file"));
  EXPECT_TRUE(
      HasRule(ValidateHarbour({{"remove", "/fonts/text/licenceFile", "null"}}),
              "theme.font.licence_file"));
}

TEST(ManifestFontsTest, TheLicenceIsAnSpdxExpression) {
  EXPECT_FALSE(HasErrors(ValidateHarbour(
      {{"set", "/fonts/text/licence", R"("OFL-1.1 OR MIT")"}})));
  EXPECT_TRUE(HasRule(
      ValidateHarbour({{"set", "/fonts/text/licence", R"("free to use")"}}),
      "theme.font.licence"));
  EXPECT_TRUE(
      HasRule(ValidateHarbour({{"remove", "/fonts/text/licence", "null"}}),
              "theme.font.licence"));
}

TEST(ManifestFontsTest, AFaceNamesAFontFileTheThemeContains) {
  EXPECT_TRUE(
      HasRule(ValidateHarbour({}, {}, {"fonts/example-sans-variable.woff2"}),
              "theme.file.missing"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/faces/0/file",
                                        R"("fonts/a.woff")"}}),
                      "theme.font.face"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/faces/0/file",
                                        R"("icons/a.ttf")"}}),
                      "theme.font.face"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/faces", "[]"}}),
                      "theme.font.faces"));
}

TEST(ManifestFontsTest, WeightsAndStylesAreChecked) {
  EXPECT_FALSE(HasErrors(
      ValidateHarbour({{"set", "/fonts/text/faces/0/weight", "700"},
                       {"set", "/fonts/text/faces/0/style", R"("italic")"}})));
  for (const char* weight :
       {"0", "1001", "[700,400]", "[400]", R"("bold")", "[400,700,900]"}) {
    EXPECT_TRUE(HasRule(
        ValidateHarbour({{"set", "/fonts/text/faces/0/weight", weight}}),
        "theme.font.weight"))
        << weight;
  }
  EXPECT_TRUE(HasRule(
      ValidateHarbour({{"set", "/fonts/text/faces/0/style", R"("oblique")"}}),
      "theme.font.style"));
}

TEST(ManifestFontsTest, ALimitOfTwoFamiliesAndFourFacesApplies) {
  const std::string second =
      R"({"family":"Other","licence":"OFL-1.1","licenceFile":"fonts/ofl.txt",)"
      R"("faces":[{"file":"fonts/example-sans-variable.woff2"}]})";
  EXPECT_FALSE(HasErrors(ValidateHarbour({{"set", "/fonts/second", second}})));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/second", second},
                                       {"set", "/fonts/third", second}}),
                      "theme.font.limit"));
  const std::string five_faces =
      R"([{"file":"fonts/example-sans-variable.woff2"},)"
      R"({"file":"fonts/example-sans-variable.woff2"},)"
      R"({"file":"fonts/example-sans-variable.woff2"},)"
      R"({"file":"fonts/example-sans-variable.woff2"},)"
      R"({"file":"fonts/example-sans-variable.woff2"}])";
  EXPECT_TRUE(
      HasRule(ValidateHarbour({{"set", "/fonts/text/faces", five_faces}}),
              "theme.font.limit"));
}

TEST(ManifestFontsTest, KeysAreNamesAndNeverTheFontKeywords) {
  const std::string body =
      R"({"family":"X","licence":"OFL-1.1","licenceFile":"fonts/ofl.txt",)"
      R"("faces":[{"file":"fonts/example-sans-variable.woff2"}]})";
  for (const char* key : {"inherit", "system", "Upper"}) {
    EXPECT_TRUE(
        HasRule(ValidateHarbour({{"set", absl::StrCat("/fonts/", key), body}}),
                "theme.font.name"))
        << key;
  }
}

TEST(ManifestFontsTest, AnEmptyFeatureListIsAccepted) {
  EXPECT_FALSE(
      HasErrors(ValidateHarbour({{"set", "/fonts/text/features", "[]"}})));
}

TEST(ManifestFontsTest, TheFamilyNameLimitCountsCharactersNotBytes) {
  std::string longest;
  for (int index = 0; index < 64; ++index) {
    longest += "\u5b57";
  }
  EXPECT_FALSE(HasErrors(ValidateHarbour(
      {{"set", "/fonts/text/family", absl::StrCat("\"", longest, "\"")}})));
  EXPECT_TRUE(
      HasRule(ValidateHarbour({{"set", "/fonts/text/family",
                                absl::StrCat("\"", longest, "\u5b57\"")}}),
              "theme.font.family"));
}

TEST(ManifestFontsTest, RangesFeaturesAndMembersAreChecked) {
  EXPECT_FALSE(HasErrors(ValidateHarbour(
      {{"set", "/fonts/text/unicodeRanges", R"(["U+0041","U+1F600-1F64F"])"},
       {"set", "/fonts/text/features", R"(["kern","tnum","ss01"])"}})));
  for (const char* ranges : {R"(["0041"])", R"(["U+41"])", R"(["U+007F-0000"])",
                             R"(["U+10000-FFFF"])", R"(["U+0041","U+0041"])",
                             "[]", R"(["U+00zz"])"}) {
    EXPECT_TRUE(
        HasRule(ValidateHarbour({{"set", "/fonts/text/unicodeRanges", ranges}}),
                "theme.font.ranges"))
        << ranges;
  }
  EXPECT_TRUE(
      HasRule(ValidateHarbour({{"set", "/fonts/text/features", R"(["KERN"])"}}),
              "theme.font.features"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/hinting", "true"}}),
                      "theme.font.member"));
  EXPECT_TRUE(HasRule(
      ValidateHarbour({{"set", "/fonts/text/faces/0/format", R"("ttf")"}}),
      "theme.font.member"));
}

TEST(ManifestFontsTest, FontsMustBeAnObjectOfObjects) {
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts", "[]"}}),
                      "theme.manifest.type"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text", "1"}}),
                      "theme.manifest.type"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/faces/0", "1"}}),
                      "theme.manifest.type"));
  EXPECT_TRUE(HasRule(ValidateHarbour({{"set", "/fonts/text/family", R"("")"}}),
                      "theme.font.family"));
}

}
}
