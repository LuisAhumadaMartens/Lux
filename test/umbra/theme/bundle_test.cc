#include "umbra/theme/bundle.h"

#include <cstddef>
#include <string>
#include <vector>

#include "absl/strings/escaping.h"
#include "gtest/gtest.h"
#include "penumbra/interface/crypto_provider.h"
#include "theme_test_support.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::Describe;
using testing_support::HasRule;
using testing_support::MinimalTheme;
using testing_support::RecordingProvider;

std::string Pack(const ThemeFiles& files) {
  std::vector<Diagnostic> diagnostics;
  auto bundle = PackBundle(files, diagnostics);
  EXPECT_TRUE(bundle.has_value()) << Describe(diagnostics);
  return bundle.value_or(std::string());
}

TEST(BundleTest, PackingAndReadingBackGivesTheSameFilesAndBytes) {
  const ThemeFiles files = MinimalTheme();
  const std::string bundle = Pack(files);
  std::vector<Diagnostic> diagnostics;
  auto unpacked = UnpackBundle(bundle, diagnostics);
  ASSERT_TRUE(unpacked.has_value()) << Describe(diagnostics);
  EXPECT_TRUE(diagnostics.empty()) << Describe(diagnostics);
  EXPECT_EQ(*unpacked, files);
  EXPECT_EQ(Pack(*unpacked), bundle);
}

TEST(BundleTest, NormalisingRewritesEverySvgAndLeavesOtherFilesAlone) {
  ThemeFiles files = MinimalTheme();
  files["icons/play.svg"] =
      R"(<svg viewBox="0 0 24 24"><rect x="1" y="1" width="2" height="2"/></svg>)";
  files["preview.svg"] = R"(<svg viewBox="0 0 8 8"><path d="m1 1 h2"/></svg>)";
  const ThemeFiles before = files;
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(NormaliseSvgFiles(files, diagnostics)) << Describe(diagnostics);
  EXPECT_EQ(
      files["icons/play.svg"],
      R"(<svg viewBox="0 0 24 24"><path d="M1 1 L3 1 L3 3 L1 3 Z"/></svg>)");
  EXPECT_EQ(files["preview.svg"],
            R"(<svg viewBox="0 0 8 8"><path d="M1 1 L3 1"/></svg>)");
  EXPECT_EQ(files["theme.json"], before.at("theme.json"));
  EXPECT_EQ(files["LICENCE"], before.at("LICENCE"));
  const ThemeFiles once = files;
  ASSERT_TRUE(NormaliseSvgFiles(files, diagnostics)) << Describe(diagnostics);
  EXPECT_EQ(files, once);
}

TEST(BundleTest, NormalisingNamesTheSvgItCannotRead) {
  ThemeFiles files = MinimalTheme();
  files["icons/play.svg"] = "<svg viewBox=\"0 0 24 24\"><text/></svg>";
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(NormaliseSvgFiles(files, diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.svg.invalid"));
}

TEST(BundleTest, TheBundleIsOneCanonicalDocument) {
  EXPECT_EQ(Pack(ThemeFiles{{"theme.json", R"({"b":1,"a":2})"}}),
            R"({"bundle":1,"files":{"theme.json":{"a":2,"b":1}}})");
}

TEST(BundleTest, FoldersThatDifferInKeyOrderOrNumberSpellingPackAlike) {
  ThemeFiles first = MinimalTheme();
  ThemeFiles second = MinimalTheme();
  first["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0","scale":333333333.33333329,"n":1e0})";
  second["theme.json"] =
      R"({ "n": 1, "scale": 333333333.3333333, "version": "1.0.0", "name": "Dusk", "id": "cat.example.dusk" })";
  const std::string bundle = Pack(first);
  EXPECT_EQ(bundle, Pack(second));
  RecordingProvider provider;
  auto digest = BundleDigest(provider, bundle);
  ASSERT_TRUE(digest.ok());
  auto other = BundleDigest(provider, Pack(second));
  ASSERT_TRUE(other.ok());
  EXPECT_EQ(*digest, *other);
}

TEST(BundleTest, PackedFilesFitTheByteBudgetAfterNumberFormatting) {
  ThemeFiles files{{"theme.json", "[1e20]"},
                   {"LICENCE", std::string(kMaxTotalBytes - 23, 'x')}};
  std::vector<Diagnostic> diagnostics;
  const auto packed = PackBundle(files, diagnostics);
  ASSERT_TRUE(packed.has_value()) << Describe(diagnostics);
  EXPECT_TRUE(UnpackBundle(*packed, diagnostics).has_value());
  files["LICENCE"].push_back('x');
  EXPECT_FALSE(PackBundle(files, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.limit.size"));
}

TEST(BundleTest, TheDigestIsTheSha256HexOfTheBundleBytes) {
  RecordingProvider provider;
  const std::string bundle = Pack(MinimalTheme());
  auto digest = BundleDigest(provider, bundle);
  ASSERT_TRUE(digest.ok());
  EXPECT_EQ(provider.Algorithm(), penumbra::HashAlgorithm::kSha256);
  EXPECT_EQ(std::string(provider.input.begin(), provider.input.end()), bundle);
  EXPECT_EQ(digest->size(), 64U);
}

TEST(BundleTest, ThePortWithoutSha256GivesNoDigest) {
  RecordingProvider provider(false);
  EXPECT_FALSE(BundleDigest(provider, "{}").ok());
}

TEST(BundleTest, FontsTravelAsBase64) {
  ThemeFiles files = MinimalTheme();
  files["fonts/face.woff2"] = std::string("\x00\x01\xff\xfe wOF2", 9);
  files["fonts/face.txt"] = "Open Font Licence\n";
  const std::string bundle = Pack(files);
  EXPECT_NE(bundle.find("\"fonts/face.woff2\":\"" +
                        absl::Base64Escape(files["fonts/face.woff2"]) + "\""),
            std::string::npos)
      << bundle;
  std::vector<Diagnostic> diagnostics;
  auto unpacked = UnpackBundle(bundle, diagnostics);
  ASSERT_TRUE(unpacked.has_value()) << Describe(diagnostics);
  EXPECT_EQ(*unpacked, files);
}

TEST(BundleTest, PackingRefusesAThemeThatFailsTheChecks) {
  ThemeFiles files = MinimalTheme();
  files.erase("theme.json");
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(PackBundle(files, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.manifest.missing"));
}

TEST(BundleTest, AFullDiagnosticListPreservesTheValidationResult) {
  ThemeFiles files = MinimalTheme();
  std::vector<Diagnostic> diagnostics(kMaxDiagnostics);
  const auto valid = PackBundle(files, diagnostics);
  ASSERT_TRUE(valid.has_value());
  files["unknown.txt"] = "";
  EXPECT_FALSE(PackBundle(files, diagnostics).has_value());
  EXPECT_FALSE(
      UnpackBundle(R"({"bundle":1,"files":{}})", diagnostics).has_value());
  EXPECT_TRUE(UnpackBundle(*valid, diagnostics).has_value());
}

TEST(BundleTest, ABundleWithAnotherShapeIsRejected) {
  const std::string valid = Pack(MinimalTheme());
  struct Case {
    std::string bundle;
    std::string rule;
  };
  const std::vector<Case> cases = {
      {"", "theme.json.syntax"},
      {"[]", "theme.bundle.shape"},
      {R"({"bundle":1})", "theme.bundle.shape"},
      {R"({"bundle":2,"files":{}})", "theme.bundle.version"},
      {R"({"bundle":"1","files":{}})", "theme.bundle.version"},
      {R"({"bundle":1,"files":{},"extra":1})", "theme.bundle.member"},
      {R"({"bundle":1,"files":{"LICENCE":3}})", "theme.bundle.shape"},
      {R"({"bundle":1,"files":{"fonts/a.ttf":"not base64!"}})",
       "theme.bundle.base64"},
      {R"({"bundle":1,"files":{"fonts/a.ttf":"AAH"}})", "theme.bundle.base64"},
      {std::string((size_t{8} * 1024 * 1024) + 1, ' '), "theme.bundle.size"},
  };
  for (const Case& test : cases) {
    std::vector<Diagnostic> diagnostics;
    EXPECT_FALSE(UnpackBundle(test.bundle, diagnostics).has_value())
        << test.bundle.substr(0, 60);
    EXPECT_TRUE(HasRule(diagnostics, test.rule))
        << test.bundle.substr(0, 60) << "\n"
        << Describe(diagnostics);
  }
  std::vector<Diagnostic> diagnostics;
  EXPECT_TRUE(UnpackBundle(valid, diagnostics).has_value());
}

TEST(BundleTest, ABundleHoldingForbiddenContentIsRejectedOnUnpack) {
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(
      UnpackBundle(
          R"({"bundle":1,"files":{"theme.json":{"home":"https://x.example"}}})",
          diagnostics)
          .has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.json.address"));
  diagnostics.clear();
  EXPECT_FALSE(
      UnpackBundle(R"({"bundle":1,"files":{"theme.json":{},"app.js":"x"}})",
                   diagnostics)
          .has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.file.script"));
}

TEST(BundleTest, ChecksSvgOnBothPackingAndUnpacking) {
  ThemeFiles files = MinimalTheme();
  files["icons/play.svg"] = "<svg viewBox='0 0 24 24'><text/></svg>";
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(PackBundle(files, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.svg.invalid"))
      << Describe(diagnostics);
  diagnostics.clear();
  EXPECT_FALSE(
      UnpackBundle(
          R"({"bundle":1,"files":{"theme.json":{},"preview.svg":"<svg viewBox='0 0 24 24'><text/></svg>"}})",
          diagnostics)
          .has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.svg.invalid"))
      << Describe(diagnostics);
}

TEST(BundleTest, KeepsRouteArtworkOnThePlatform) {
  for (const char* path : {"icons/airplay.svg", "icons/cast.svg",
                           "decorations/airplay.svg", "decorations/cast.svg"}) {
    ThemeFiles files = MinimalTheme();
    files[path] = files.at("icons/play.svg");
    std::vector<Diagnostic> diagnostics;
    EXPECT_FALSE(PackBundle(files, diagnostics).has_value()) << path;
    EXPECT_NE(Describe(diagnostics).find(path), std::string::npos);
  }
}

TEST(BundleTest, ANonCanonicalBundleUnpacksWithAWarning) {
  std::vector<Diagnostic> diagnostics;
  auto unpacked = UnpackBundle(
      R"({ "files": {"theme.json": {"b": 1.0, "a": 2}}, "bundle": 1 })",
      diagnostics);
  ASSERT_TRUE(unpacked.has_value()) << Describe(diagnostics);
  EXPECT_TRUE(
      HasRule(diagnostics, "theme.bundle.canonical", Severity::kWarning));
  EXPECT_EQ(unpacked->at("theme.json"), R"({"a":2,"b":1})");
}

TEST(BundleTest, ANumberABundleCannotSpellIsReported) {
  std::vector<Diagnostic> diagnostics;
  ThemeFiles files = MinimalTheme();
  files["theme.json"] = R"({"x":1e999})";
  EXPECT_FALSE(PackBundle(files, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.json.number"));
}

}
}
