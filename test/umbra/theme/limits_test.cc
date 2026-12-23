#include <cstddef>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::Describe;
using testing_support::HasRule;
using testing_support::MinimalTheme;

std::vector<Diagnostic> Check(const ThemeFiles& files) {
  std::vector<Diagnostic> diagnostics;
  CheckFiles(files, diagnostics);
  return diagnostics;
}

void ExpectAccepted(const ThemeFiles& files) {
  const std::vector<Diagnostic> diagnostics = Check(files);
  EXPECT_FALSE(HasErrors(diagnostics)) << Describe(diagnostics);
}

void ExpectRejected(const ThemeFiles& files, const std::string& rule) {
  const std::vector<Diagnostic> diagnostics = Check(files);
  EXPECT_TRUE(HasRule(diagnostics, rule)) << Describe(diagnostics);
}

std::string NestedObjects(size_t depth) {
  std::string text;
  for (size_t level = 1; level < depth; ++level) {
    text += "{\"a\":";
  }
  text += "{}";
  text += std::string(depth - 1, '}');
  return text;
}

std::string Tokens(size_t count) {
  std::string text = "{";
  size_t emitted = 0;
  for (size_t group = 0; emitted < count; ++group) {
    if (group > 0) {
      text += ",";
    }
    text += absl::StrCat(R"("g)", group, R"(":{)");
    for (size_t index = 0; index < 64 && emitted < count; ++index, ++emitted) {
      if (index > 0) {
        text += ",";
      }
      text += absl::StrCat(R"("t)", index, R"(":{"$value":1})");
    }
    text += "}";
  }
  return text + "}";
}

std::string AliasChain(size_t hops) {
  std::string text = "{";
  for (size_t index = 0; index < hops; ++index) {
    text += absl::StrCat(R"("t)", index, R"(":{"$value":"{t)", index + 1,
                         R"(}"},)");
  }
  return text + absl::StrCat(R"("t)", hops, R"(":{"$value":1}})");
}

TEST(ThemeLimitsTest, TheMinimalThemeIsValid) {
  ExpectAccepted(MinimalTheme());
}

TEST(ThemeLimitsTest, FilesAreCappedAt512) {
  ThemeFiles files = MinimalTheme();
  for (size_t index = files.size(); index < kMaxFiles; ++index) {
    files["icons/i" + std::to_string(index) + ".svg"] =
        files.at("icons/play.svg");
  }
  ASSERT_EQ(files.size(), kMaxFiles);
  ExpectAccepted(files);
  files["icons/one-more.svg"] = files.at("icons/play.svg");
  ExpectRejected(files, "theme.limit.files");
}

TEST(ThemeLimitsTest, SizeIsCappedAtOneMebibyteApartFromFonts) {
  ThemeFiles files = MinimalTheme();
  size_t total = 0;
  for (const auto& [path, content] : files) {
    total += content.size();
  }
  files["LICENCE"].append(kMaxTotalBytes - total, 'x');
  ExpectAccepted(files);
  files["LICENCE"].push_back('x');
  ExpectRejected(files, "theme.limit.size");
}

TEST(ThemeLimitsTest, FontsHaveTheirOwnBudget) {
  ThemeFiles files = MinimalTheme();
  files["fonts/a.woff2"] = std::string(kMaxFontFaceBytes, 'x');
  files["fonts/b.woff2"] = std::string(kMaxFontFaceBytes, 'x');
  ExpectAccepted(files);
  files["fonts/c.woff2"] = "x";
  ExpectRejected(files, "theme.limit.fonts");
  files.erase("fonts/c.woff2");
  files["fonts/a.woff2"].push_back('x');
  ExpectRejected(files, "theme.limit.font");
}

TEST(ThemeLimitsTest, JsonNestingIsCappedAt32) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] = NestedObjects(kMaxJsonNesting);
  ExpectAccepted(files);
  files["theme.json"] = NestedObjects(kMaxJsonNesting + 1);
  ExpectRejected(files, "theme.json.limit");
}

TEST(ThemeLimitsTest, TokensAreCappedAt4096) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] = Tokens(kMaxTokens);
  ExpectAccepted(files);
  files["tokens/base.tokens.json"] = Tokens(kMaxTokens + 1);
  ExpectRejected(files, "theme.limit.tokens");
}

TEST(ThemeLimitsTest, TokensCountAcrossFiles) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] = Tokens(kMaxTokens - 1);
  files["tokens/scheme-dark.tokens.json"] = R"({"x":{"$value":1}})";
  ExpectAccepted(files);
  files["tokens/scheme-light.tokens.json"] = R"({"x":{"$value":1}})";
  ExpectRejected(files, "theme.limit.tokens");
}

TEST(ThemeLimitsTest, AliasChainsAreCappedAt16) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] = AliasChain(kMaxAliasChain);
  ExpectAccepted(files);
  files["tokens/base.tokens.json"] = AliasChain(kMaxAliasChain + 1);
  ExpectRejected(files, "theme.alias.chain");
}

TEST(ThemeLimitsTest, AliasCyclesAreRejected) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] =
      R"({"a":{"$value":"{b}"},"b":{"$value":"{c}"},"c":{"$value":"{a}"}})";
  ExpectRejected(files, "theme.alias.cycle");
  files["tokens/base.tokens.json"] = R"({"a":{"$value":"{a}"}})";
  ExpectRejected(files, "theme.alias.cycle");
}

TEST(ThemeLimitsTest, AnOverlayCanCloseACycleThroughTheBase) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] =
      R"({"a":{"$value":"{b}"},"b":{"$value":1}})";
  ExpectAccepted(files);
  files["tokens/scheme-dark.tokens.json"] = R"({"b":{"$value":"{a}"}})";
  ExpectRejected(files, "theme.alias.cycle");
}

TEST(ThemeLimitsTest, AliasesNestInGroupsByDottedPath) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] =
      R"({"color":{"accent":{"$value":"{color.base}"},"base":{"$value":"#fff"}}})";
  ExpectAccepted(files);
}

struct PathCase {
  const char* path;
  const char* rule;
};

TEST(ThemePathsTest, PathsThatLeaveTheFolderOrBreakTheNamingAreRejected) {
  for (const PathCase& test : {
           PathCase{.path = "../theme.json", .rule = "theme.path.parent"},
           PathCase{.path = "icons/../../x.svg", .rule = "theme.path.parent"},
           PathCase{.path = "/etc/passwd", .rule = "theme.path.absolute"},
           PathCase{.path = "c:/windows/x.svg", .rule = "theme.path.absolute"},
           PathCase{.path = "Icons/play.svg", .rule = "theme.path.case"},
           PathCase{.path = "icons/Play.svg", .rule = "theme.path.case"},
           PathCase{.path = "icons\\play.svg", .rule = "theme.path.backslash"},
           PathCase{.path = "icons//play.svg", .rule = "theme.path.segment"},
           PathCase{.path = "./icons/play.svg", .rule = "theme.path.segment"},
           PathCase{.path = "icons/", .rule = "theme.path.segment"},
           PathCase{.path = "", .rule = "theme.path.empty"},
           PathCase{.path = "icons/.hidden.svg", .rule = "theme.path.hidden"},
           PathCase{.path = "icons/play button.svg",
                    .rule = "theme.path.character"},
       }) {
    ThemeFiles files = MinimalTheme();
    files[test.path] = "x";
    ExpectRejected(files, test.rule);
  }
}

TEST(ThemePathsTest, TheLicenceKeepsItsConventionalName) {
  ThemeFiles files = MinimalTheme();
  ExpectAccepted(files);
  files.erase("LICENCE");
  files["licence"] = "x";
  ExpectRejected(files, "theme.file.unknown");
}

TEST(ThemeContentTest, RasterImagesMarkupScriptsAndShadersAreRejected) {
  for (const PathCase& test : {
           PathCase{.path = "icons/play.png", .rule = "theme.file.raster"},
           PathCase{.path = "preview.png", .rule = "theme.file.raster"},
           PathCase{.path = "decorations/photo.jpeg",
                    .rule = "theme.file.raster"},
           PathCase{.path = "index.html", .rule = "theme.file.markup"},
           PathCase{.path = "style.css", .rule = "theme.file.markup"},
           PathCase{.path = "app.js", .rule = "theme.file.script"},
           PathCase{.path = "icons/run.wasm", .rule = "theme.file.script"},
           PathCase{.path = "blur.glsl", .rule = "theme.file.shader"},
           PathCase{.path = "notes.md", .rule = "theme.file.unknown"},
           PathCase{.path = "icons/deep/play.svg",
                    .rule = "theme.file.unknown"},
           PathCase{.path = "tokens/base.json", .rule = "theme.file.unknown"},
       }) {
    ThemeFiles files = MinimalTheme();
    files[test.path] = "x";
    ExpectRejected(files, test.rule);
  }
}

TEST(ThemeContentTest, AddressesInAnyMemberAreRejectedAndNamed) {
  for (const char* address :
       {"https://example.com/a", "HTTP://example.com", "//cdn.example/a.css",
        "data:image/png;base64,AAAA", "javascript:alert(1)",
        "file:///etc/hosts", "ftp://example.com"}) {
    ThemeFiles files = MinimalTheme();
    files["theme.json"] =
        std::string(R"({"id":"a.b.c","nested":{"list":[")") + address + "\"]}}";
    const std::vector<Diagnostic> diagnostics = Check(files);
    ASSERT_TRUE(HasRule(diagnostics, "theme.json.address"))
        << address << "\n"
        << Describe(diagnostics);
    EXPECT_EQ(diagnostics.front().member, "/nested/list/0") << address;
    EXPECT_EQ(diagnostics.front().file, "theme.json");
  }
}

TEST(ThemeContentTest, ProseAndRatiosAreNotAddresses) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"id":"a.b.c","note":"Colon: not a scheme","ratio":"16:9"})";
  ExpectAccepted(files);
}

TEST(ThemeContentTest, TheRootSchemaMemberOfAJsonFileIsNotAnAddress) {
  ThemeFiles files = MinimalTheme();
  files["theme.json"] =
      R"({"$schema":"https://lux.cat/schemas/theme/1/theme.schema.json",)"
      R"("id":"cat.example.dusk","name":"Dusk","version":"1.0.0"})";
  files["tokens/base.tokens.json"] =
      R"({"$schema":"https://www.designtokens.org/schemas/2025.10/format.json",)"
      R"("color":{"accent":{"$type":"color","$value":"{color.base}"},)"
      R"("base":{"$type":"color","$value":"#112233"}}})";
  ExpectAccepted(files);
}

TEST(ThemeContentTest, OnlyAnHttpsSchemaAtTheRootIsExempt) {
  for (const char* member :
       {R"("nested":{"$schema":"https://example.com/s.json"})",
        R"x("$schema":"javascript:alert(1)")x",
        R"("$schema":"http://example.com/s.json")"}) {
    ThemeFiles files = MinimalTheme();
    files["theme.json"] = std::string(R"({"id":"a.b.c",)") + member + "}";
    ExpectRejected(files, "theme.json.address");
  }
}

TEST(ThemeContentTest, TokenFilesAreScannedForAddressesToo) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] =
      R"({"a":{"$value":"x","$description":"see https://example.com"}})";
  ExpectRejected(files, "theme.json.address");
}

TEST(ThemeContentTest, JsonThatDoesNotParseNamesTheFile) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] = "{";
  const std::vector<Diagnostic> diagnostics = Check(files);
  ASSERT_TRUE(HasRule(diagnostics, "theme.json.syntax"));
  EXPECT_EQ(diagnostics.front().file, "tokens/base.tokens.json");
}

TEST(ThemeContentTest, TextFilesMustBeUtf8) {
  ThemeFiles files = MinimalTheme();
  files["icons/play.svg"] = "\xc3\x28";
  ExpectRejected(files, "theme.file.encoding");
  files["icons/play.svg"] = std::string("a\0b", 3);
  ExpectRejected(files, "theme.file.encoding");
}

TEST(ThemeContentTest, ATokenFileIsAnObject) {
  ThemeFiles files = MinimalTheme();
  files["tokens/base.tokens.json"] = "[]";
  ExpectRejected(files, "theme.tokens.shape");
}

TEST(ThemeContentTest, ATokenFileThatFailsToParseStillAllowsLaterChecks) {
  ThemeFiles files = MinimalTheme();
  files.erase("theme.json");
  files["tokens/base.tokens.json"] = "{";
  const std::vector<Diagnostic> diagnostics = Check(files);
  EXPECT_TRUE(HasRule(diagnostics, "theme.manifest.missing"));
  EXPECT_TRUE(HasRule(diagnostics, "theme.json.syntax"));
}

TEST(ThemeContentTest, DiagnosticsAreCappedWithANotice) {
  ThemeFiles files = MinimalTheme();
  for (size_t index = 0; index < kMaxDiagnostics + 20; ++index) {
    files["icons/i" + std::to_string(index) + ".png"] = "x";
  }
  const std::vector<Diagnostic> diagnostics = Check(files);
  EXPECT_EQ(diagnostics.size(), kMaxDiagnostics + 1);
  EXPECT_TRUE(
      HasRule(diagnostics, "theme.diagnostics.truncated", Severity::kWarning));
}

TEST(ThemeContentTest, AnErrorTakesTheLastWarningsPlaceInAFullList) {
  std::vector<Diagnostic> diagnostics;
  for (size_t index = 0; index < kMaxDiagnostics + 1; ++index) {
    Report(diagnostics, Severity::kWarning, "theme.test.warning", "", "", "");
  }
  Report(diagnostics, Severity::kError, "theme.test.first", "", "", "");
  Report(diagnostics, Severity::kError, "theme.test.second", "", "", "");
  ASSERT_EQ(diagnostics.size(), kMaxDiagnostics + 1);
  EXPECT_EQ(diagnostics[kMaxDiagnostics - 2].rule, "theme.test.first");
  EXPECT_EQ(diagnostics[kMaxDiagnostics - 1].rule, "theme.test.second");
  EXPECT_EQ(diagnostics[kMaxDiagnostics].rule, "theme.diagnostics.truncated");
}

TEST(ThemeContentTest, AListFullOfErrorsKeepsTheEarliest) {
  std::vector<Diagnostic> diagnostics;
  for (size_t index = 0; index < kMaxDiagnostics; ++index) {
    Report(diagnostics, Severity::kError, "theme.test.early", "", "", "");
  }
  Report(diagnostics, Severity::kError, "theme.test.late", "", "", "");
  ASSERT_EQ(diagnostics.size(), kMaxDiagnostics + 1);
  EXPECT_FALSE(HasRule(diagnostics, "theme.test.late"));
  EXPECT_EQ(diagnostics[kMaxDiagnostics].rule, "theme.diagnostics.truncated");
}

}
}
