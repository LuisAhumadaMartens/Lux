#include "umbra/theme/default_icons.h"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <ios>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::HasRule;
using testing_support::MinimalTheme;

std::string ReadFile(const char* path) {
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

TEST(DefaultIconsTest, TheEmbeddedCatalogueIsTheDesignCatalogue) {
  EXPECT_EQ(EmbeddedIconsJson(), ReadFile(LUX_ICON_CATALOGUE));
}

TEST(DefaultIconsTest, TheDefaultSetCoversEveryReplaceableIcon) {
  const Contract& contract = EmbeddedContract();
  std::set<std::string> names;
  for (const DefaultIcon& icon : EmbeddedIcons()) {
    names.insert(icon.name);
  }
  EXPECT_EQ(names.erase("replay"), 1U);
  EXPECT_EQ(names, contract.replaceable_icons);
}

TEST(DefaultIconsTest, EveryDefaultIconReadsAsSvgOnTheContractGrid) {
  for (const DefaultIcon& icon : EmbeddedIcons()) {
    const absl::StatusOr<SvgIcon> read = ReadSvgIcon(icon.svg);
    ASSERT_TRUE(read.ok()) << icon.name << ": " << read.status();
    EXPECT_EQ(read->view_box[2], 24) << icon.name;
    EXPECT_EQ(read->view_box[3], 24) << icon.name;
  }
}

TEST(DefaultIconsTest, NoDefaultIconIsARouteControl) {
  for (const std::string& route : EmbeddedContract().route_icons) {
    EXPECT_EQ(FindDefaultIcon(route), nullptr) << route;
  }
}

TEST(DefaultIconsTest, FindDefaultIconReturnsNullForUnknownNames) {
  EXPECT_NE(FindDefaultIcon("play"), nullptr);
  EXPECT_EQ(FindDefaultIcon("teleport"), nullptr);
  EXPECT_EQ(FindDefaultIcon(""), nullptr);
}

TEST(DefaultIconsTest, ParsingRejectsMalformedCatalogues) {
  EXPECT_FALSE(ParseDefaultIcons("").ok());
  EXPECT_FALSE(ParseDefaultIcons("[]").ok());
  EXPECT_FALSE(ParseDefaultIcons(R"({"icons":[]})").ok());
  EXPECT_FALSE(ParseDefaultIcons(R"({"icons":[{"name":"a"}]})").ok());
  EXPECT_FALSE(
      ParseDefaultIcons(R"({"icons":[{"name":"","path":"M 0 0 L 1 1 Z"}]})")
          .ok());
  EXPECT_FALSE(
      ParseDefaultIcons(R"({"icons":[{"name":"a","path":"M 0 0 L 1 1 Z"},)"
                        R"({"name":"a","path":"M 0 0 L 1 1 Z"}]})")
          .ok());
  EXPECT_FALSE(
      ParseDefaultIcons(R"({"icons":[{"name":"a","path":"M 0 0 ' onload"}]})")
          .ok());
  EXPECT_FALSE(
      ParseDefaultIcons(R"({"icons":[{"name":"a","path":"not path data"}]})")
          .ok());
}

TEST(DefaultIconsTest, ParsingAcceptsAMinimalCatalogue) {
  const auto icons = ParseDefaultIcons(
      R"({"icons":[{"name":"a","path":"M 0 0 L 4 0 L 4 4 Z"}]})");
  ASSERT_TRUE(icons.ok()) << icons.status();
  ASSERT_EQ(icons->size(), 1U);
  EXPECT_EQ((*icons)[0].name, "a");
}

TEST(ResolveIconsTest, AThemeWithOneIconResolvesEveryOtherFromTheDefaults) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("icons":{"play":"icons/play.svg"}})";
  const Contract& contract = EmbeddedContract();
  std::vector<Diagnostic> diagnostics;
  ValidateTheme(files, contract, diagnostics);
  size_t omitted = 0;
  for (const Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.rule == "theme.icon.omitted" &&
        diagnostic.severity == Severity::kWarning) {
      ++omitted;
    }
  }
  EXPECT_EQ(omitted, contract.replaceable_icons.size() -
                         contract.icon_introduction.size() - 1);

  const auto resolved = ResolveIcons(files, contract);
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  ASSERT_EQ(resolved->size(), contract.replaceable_icons.size());
  for (const auto& [name, icon] : *resolved) {
    EXPECT_EQ(icon.name, name);
    EXPECT_EQ(icon.from_theme, name == "play") << name;
    const DefaultIcon* fallback = FindDefaultIcon(name);
    ASSERT_NE(fallback, nullptr);
    if (name == "play") {
      EXPECT_EQ(icon.svg, files.at("icons/play.svg"));
    } else if (name == "stats") {
      EXPECT_FALSE(fallback->legacy_svg.empty());
      EXPECT_EQ(icon.svg, fallback->legacy_svg);
    } else {
      EXPECT_EQ(icon.svg, fallback->svg) << name;
    }
  }
}

TEST(ResolveIconsTest, AThemeWithoutAnIconsMemberUsesTheDefaultSet) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0"})";
  const auto resolved = ResolveIcons(files, EmbeddedContract());
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  EXPECT_EQ(resolved->size(), EmbeddedContract().replaceable_icons.size());
  for (const auto& [name, icon] : *resolved) {
    EXPECT_FALSE(icon.from_theme) << name;
  }
}

TEST(ResolveIconsTest, RouteIconsAreNeverResolved) {
  const ThemeFiles files = MinimalTheme();
  const auto resolved = ResolveIcons(files, EmbeddedContract());
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  for (const std::string& route : EmbeddedContract().route_icons) {
    EXPECT_FALSE(resolved->contains(route)) << route;
  }
}

TEST(ResolveIconsTest, AnAirplayIconFileIsRejectedByValidationAndNotResolved) {
  ThemeFiles files = MinimalTheme();
  files["icons/airplay.svg"] = R"(<svg viewBox="0 0 24 24"/>)";
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("icons":{"airplay":"icons/airplay.svg"}})";
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ValidateTheme(files, EmbeddedContract(), diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.icon.route"))
      << testing_support::Describe(diagnostics);
  const auto resolved = ResolveIcons(files, EmbeddedContract());
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  EXPECT_FALSE(resolved->contains("airplay"));
}

TEST(ResolveIconsTest, MissingOrBrokenManifestsAndFilesAreErrors) {
  ThemeFiles files = MinimalTheme();
  files.erase("theme.json");
  EXPECT_FALSE(ResolveIcons(files, EmbeddedContract()).ok());
  files["theme.json"] = "{";
  EXPECT_FALSE(ResolveIcons(files, EmbeddedContract()).ok());
  files["theme.json"] = "[]";
  EXPECT_FALSE(ResolveIcons(files, EmbeddedContract()).ok());
  files["theme.json"] = R"({"id":"a.b","name":"A","version":"1.0.0",)"
                        R"("icons":{"pause":"icons/pause.svg"}})";
  EXPECT_FALSE(ResolveIcons(files, EmbeddedContract()).ok());
}

TEST(ResolveIconsTest, AContractWithAnIconTheDefaultsLackFails) {
  Contract contract = EmbeddedContract();
  contract.replaceable_icons.insert("teleport");
  const auto resolved = ResolveIcons(MinimalTheme(), contract);
  ASSERT_FALSE(resolved.ok());
  EXPECT_EQ(resolved.status().code(), absl::StatusCode::kFailedPrecondition);
}

TEST(OfficialThemeTest, AnOfficialThemeMissingAnIconFailsTheStrictCheck) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("icons":{"play":"icons/play.svg"}})";
  const Contract& contract = EmbeddedContract();
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ValidateTheme(files, contract,
                             ValidationOptions{.official = true}, diagnostics));
  size_t required = 0;
  for (const Diagnostic& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.rule, "theme.icon.omitted");
    if (diagnostic.rule == "theme.icon.required" &&
        diagnostic.severity == Severity::kError) {
      ++required;
    }
  }
  EXPECT_EQ(required, contract.replaceable_icons.size() -
                          contract.icon_introduction.size() - 1);
}

TEST(OfficialThemeTest, ContractTwoRequiresItsIconsAndResolvesLaterDefaults) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("requires":{"contract":2},"icons":{"play":"icons/play.svg"}})";
  const Contract& contract = EmbeddedContract();
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ValidateTheme(files, contract,
                             ValidationOptions{.official = true}, diagnostics));
  size_t required = 0;
  for (const Diagnostic& diagnostic : diagnostics) {
    required += diagnostic.rule == "theme.icon.required" ? 1U : 0U;
  }
  const auto later =
      std::ranges::count_if(contract.icon_introduction,
                            [](const auto& entry) { return entry.second > 2; });
  EXPECT_EQ(required,
            contract.replaceable_icons.size() - static_cast<size_t>(later) - 1);
  const auto resolved = ResolveIcons(files, contract);
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  for (const auto& entry : contract.icon_introduction) {
    const std::string& name = entry.first;
    EXPECT_FALSE(resolved->at(name).from_theme);
    ASSERT_NE(FindDefaultIcon(name), nullptr);
    EXPECT_EQ(resolved->at(name).svg, FindDefaultIcon(name)->svg);
  }
}

TEST(OfficialThemeTest, ACommunityThemeMissingAnIconOnlyWarns) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("icons":{"play":"icons/play.svg"}})";
  std::vector<Diagnostic> diagnostics;
  ValidateTheme(files, EmbeddedContract(), ValidationOptions{.official = false},
                diagnostics);
  EXPECT_FALSE(HasRule(diagnostics, "theme.icon.required"));
  EXPECT_TRUE(HasRule(diagnostics, "theme.icon.omitted", Severity::kWarning));
}

TEST(OfficialThemeTest, AnOfficialThemeWithEveryIconRaisesNoIconDiagnostic) {
  ThemeFiles files = MinimalTheme();
  std::string icons;
  for (const std::string& name : EmbeddedContract().replaceable_icons) {
    const std::string path = absl::StrCat("icons/", name, ".svg");
    files[path] = R"(<svg viewBox="0 0 24 24"/>)";
    icons += icons.empty() ? "\"" : ",\"";
    icons += name;
    icons += "\":\"";
    icons += path;
    icons += "\"";
  }
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0",)"
      R"("icons":{)" +
      icons + "}}";
  std::vector<Diagnostic> diagnostics;
  ValidateTheme(files, EmbeddedContract(), ValidationOptions{.official = true},
                diagnostics);
  EXPECT_FALSE(HasRule(diagnostics, "theme.icon.required"))
      << testing_support::Describe(diagnostics);
  EXPECT_FALSE(HasRule(diagnostics, "theme.icon.omitted", Severity::kWarning));
}

}
}
