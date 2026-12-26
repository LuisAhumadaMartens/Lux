#include "umbra/theme/theme_fonts.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::HasRule;

constexpr std::string_view kManifest =
    R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0","fonts":{)"
    R"("text":{"family":"Example","licence":"OFL-1.1",)"
    R"("licenceFile":"fonts/ofl.txt","faces":[)"
    R"({"file":"fonts/regular.ttf","weight":400},)"
    R"({"file":"fonts/bold.woff2","weight":[600,800],"style":"italic"}]},)"
    R"("mono":{"family":"Mono","licence":"MIT",)"
    R"("licenceFile":"fonts/ofl.txt","faces":[{"file":"fonts/mono.otf"}]}}})";

ThemeFiles Files() {
  return ThemeFiles{{"theme.json", std::string(kManifest)},
                    {"fonts/ofl.txt", "licence"},
                    {"fonts/regular.ttf", "regular"},
                    {"fonts/bold.woff2", "bold"},
                    {"fonts/mono.otf", "mono"}};
}

class FakeSanitiser final : public FontSanitiser {
 public:
  FontOutcome Sanitise(std::string_view stored, FontMode mode) const override {
    ++calls;
    last_mode = mode;
    if (stored == "mono") {
      return FontOutcome{.ok = false,
                         .bytes = {},
                         .rule = "theme.font.glyphs",
                         .message = "too many glyphs"};
    }
    return FontOutcome{.ok = true,
                       .bytes = "clean:" + std::string(stored),
                       .rule = {},
                       .message = {}};
  }

  mutable int calls = 0;
  mutable FontMode last_mode = FontMode::kPack;
};

TEST(ThemeFontsTest, TheTextStackReceivesTheSanitisedBytes) {
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  const ThemeFonts fonts = LoadThemeFonts(Files(), &sanitiser, diagnostics);
  ASSERT_EQ(fonts.families.size(), 1U);
  const ThemeFontFamily& family = fonts.families.front();
  EXPECT_EQ(family.key, "text");
  EXPECT_EQ(family.family, "Example");
  EXPECT_EQ(family.licence, "OFL-1.1");
  ASSERT_EQ(family.faces.size(), 2U);
  EXPECT_EQ(family.faces[0].bytes, "clean:regular");
  EXPECT_EQ(family.faces[0].weight_low, 400);
  EXPECT_EQ(family.faces[0].weight_high, 400);
  EXPECT_FALSE(family.faces[0].italic);
  EXPECT_EQ(family.faces[1].bytes, "clean:bold");
  EXPECT_EQ(family.faces[1].weight_low, 600);
  EXPECT_EQ(family.faces[1].weight_high, 800);
  EXPECT_TRUE(family.faces[1].italic);
  EXPECT_EQ(sanitiser.last_mode, FontMode::kRuntime);
  EXPECT_EQ(fonts.Keys(), (std::set<std::string>{"text"}));
}

TEST(ThemeFontsTest, AFailingFontIsDroppedWithAWarningAndTheThemeLoads) {
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  const ThemeFonts fonts = LoadThemeFonts(Files(), &sanitiser, diagnostics);
  EXPECT_FALSE(HasErrors(diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.glyphs", Severity::kWarning));
  EXPECT_FALSE(fonts.Keys().contains("mono"));
}

TEST(ThemeFontsTest, AnEmbeddedThemeKeepsItsFontsAsStored) {
  ThemeFiles files = Files();
  files.erase("fonts/mono.otf");
  const ThemeFonts fonts = StoredThemeFonts(files);
  ASSERT_EQ(fonts.families.size(), 2U);
  EXPECT_EQ(fonts.families[0].key, "text");
  ASSERT_EQ(fonts.families[0].faces.size(), 2U);
  EXPECT_EQ(fonts.families[0].faces[0].bytes, "regular");
  EXPECT_EQ(fonts.families[0].faces[1].bytes, "bold");
  EXPECT_TRUE(fonts.families[0].faces[1].italic);
  EXPECT_EQ(fonts.families[1].key, "mono");
  EXPECT_TRUE(fonts.families[1].faces.empty());
}

TEST(ThemeFontsTest, ABuildWithoutTheSanitiserSkipsEveryRuntimeFont) {
  std::vector<Diagnostic> diagnostics;
  const ThemeFonts fonts = LoadThemeFonts(Files(), nullptr, diagnostics);
  EXPECT_TRUE(fonts.families.empty());
  EXPECT_FALSE(HasErrors(diagnostics));
  int skipped = 0;
  for (const Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.rule == "font_sanitiser_unavailable" &&
        diagnostic.severity == Severity::kWarning) {
      ++skipped;
    }
  }
  EXPECT_EQ(skipped, 2);
}

TEST(ThemeFontsTest, AMissingFaceFileDropsTheFamily) {
  ThemeFiles files = Files();
  files.erase("fonts/bold.woff2");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  const ThemeFonts fonts = LoadThemeFonts(files, &sanitiser, diagnostics);
  EXPECT_TRUE(fonts.families.empty());
  EXPECT_TRUE(HasRule(diagnostics, "theme.file.missing", Severity::kWarning));
}

TEST(ThemeFontsTest, AThemeWithoutFontsLoadsNone) {
  const ThemeFiles files{{"theme.json", R"({"id":"cat.example.dusk"})"}};
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  EXPECT_TRUE(LoadThemeFonts(files, &sanitiser, diagnostics).families.empty());
  EXPECT_EQ(sanitiser.calls, 0);
  EXPECT_TRUE(diagnostics.empty());
  EXPECT_TRUE(LoadThemeFonts({}, &sanitiser, diagnostics).families.empty());
}

TEST(ThemeFontsTest, PackingStoresTheRewrittenFonts) {
  ThemeFiles files = Files();
  files.erase("fonts/mono.otf");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  const bool packed = RewriteThemeFonts(
      files, sanitiser, FontMode::kPack,
      [](std::string_view sfnt) {
        return std::optional<std::string>("woff2:" + std::string(sfnt));
      },
      FontSubsetter{}, diagnostics);
  EXPECT_TRUE(packed);
  EXPECT_EQ(files.at("fonts/regular.ttf"), "clean:regular");
  EXPECT_EQ(files.at("fonts/bold.woff2"), "woff2:clean:bold");
  EXPECT_EQ(sanitiser.last_mode, FontMode::kPack);
}

TEST(ThemeFontsTest, PackingReportsEveryFailingFontAsAnError) {
  ThemeFiles files = Files();
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(RewriteThemeFonts(
      files, sanitiser, FontMode::kPack,
      [](std::string_view) { return std::nullopt; }, FontSubsetter{},
      diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.glyphs"));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.encode"));
  EXPECT_EQ(files.at("fonts/regular.ttf"), "clean:regular");
  EXPECT_EQ(files.at("fonts/bold.woff2"), "bold");
}

TEST(ThemeFontsTest, PackingRejectsAFaceOverTheStoredLimit) {
  ThemeFiles files = Files();
  files.erase("fonts/mono.otf");
  files["fonts/regular.ttf"] = std::string(kMaxFontFaceBytes, 'x');
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(RewriteThemeFonts(
      files, sanitiser, FontMode::kPack,
      [](std::string_view sfnt) {
        return std::optional<std::string>(std::string(sfnt));
      },
      FontSubsetter{}, diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.size"));
}

struct SubsetCall {
  FontSubsetRequest request;
  std::string input;
};

FontSubsetter Recording(std::vector<SubsetCall>& calls,
                        std::vector<std::string> reserved = {}) {
  return [&calls, reserved = std::move(reserved)](
             std::string_view sfnt, const FontSubsetRequest& request) {
    calls.push_back(SubsetCall{.request = request, .input = std::string(sfnt)});
    return FontSubsetOutcome{.ok = true,
                             .bytes = "subset:" + std::string(sfnt),
                             .message = {},
                             .reserved_names = reserved};
  };
}

Woff2Encoder Identity() {
  return [](std::string_view sfnt) {
    return std::optional<std::string>(std::string(sfnt));
  };
}

ThemeFiles DeclaredFiles(std::string_view family_extra) {
  const std::string manifest = absl::StrCat(
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0","fonts":{)"
      R"("text":{"family":"Example","licence":"OFL-1.1",)"
      R"("licenceFile":"fonts/ofl.txt",)",
      family_extra, R"("faces":[{"file":"fonts/regular.ttf"}]}}})");
  return ThemeFiles{{"theme.json", manifest},
                    {"fonts/ofl.txt", "licence"},
                    {"fonts/regular.ttf", "regular"}};
}

TEST(ThemeFontsTest, PackingSubsetsToTheDefaultRangesAndAlwaysKeepsTnum) {
  ThemeFiles files = DeclaredFiles("");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                Recording(calls), diagnostics));
  ASSERT_EQ(calls.size(), 1U);
  EXPECT_EQ(calls[0].input, "clean:regular");
  ASSERT_EQ(calls[0].request.ranges.size(), 3U);
  EXPECT_EQ(calls[0].request.ranges[0].first, 0x0000U);
  EXPECT_EQ(calls[0].request.ranges[0].last, 0x007FU);
  EXPECT_EQ(calls[0].request.ranges[1].first, 0x0080U);
  EXPECT_EQ(calls[0].request.ranges[1].last, 0x00FFU);
  EXPECT_EQ(calls[0].request.ranges[2].first, 0x2000U);
  EXPECT_EQ(calls[0].request.ranges[2].last, 0x206FU);
  EXPECT_EQ(calls[0].request.features, (std::vector<std::string>{"tnum"}));
  EXPECT_EQ(files.at("fonts/regular.ttf"), "clean:subset:clean:regular");
}

TEST(ThemeFontsTest, PackingSubsetsToTheRangesAndFeaturesTheManifestDeclares) {
  ThemeFiles files = DeclaredFiles(
      R"("unicodeRanges":["U+0041-005A","U+20AC"],"features":["liga","kern"],)");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                Recording(calls), diagnostics));
  ASSERT_EQ(calls.size(), 1U);
  ASSERT_EQ(calls[0].request.ranges.size(), 2U);
  EXPECT_EQ(calls[0].request.ranges[0].first, 0x41U);
  EXPECT_EQ(calls[0].request.ranges[0].last, 0x5AU);
  EXPECT_EQ(calls[0].request.ranges[1].first, 0x20ACU);
  EXPECT_EQ(calls[0].request.ranges[1].last, 0x20ACU);
  EXPECT_EQ(calls[0].request.features,
            (std::vector<std::string>{"kern", "liga", "tnum"}));
}

TEST(ThemeFontsTest, TheSubsetRequestCarriesTheLicenceFile) {
  ThemeFiles files = DeclaredFiles("");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                Recording(calls), diagnostics));
  ASSERT_EQ(calls.size(), 1U);
  EXPECT_EQ(calls[0].request.licence_text, "licence");
}

TEST(ThemeFontsTest, AFaceSharedByTwoFamiliesKeepsTheRangesOfBoth) {
  ThemeFiles files = DeclaredFiles("");
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0","fonts":{)"
      R"("text":{"family":"Example","licence":"OFL-1.1",)"
      R"("licenceFile":"fonts/ofl.txt","unicodeRanges":["U+0041-005A"],)"
      R"("faces":[{"file":"fonts/regular.ttf"}]},)"
      R"("mono":{"family":"Mono","licence":"OFL-1.1",)"
      R"("licenceFile":"fonts/ofl.txt","unicodeRanges":["U+0030-0039"],)"
      R"("features":["zero"],"faces":[{"file":"fonts/regular.ttf"}]}}})";
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                Recording(calls), diagnostics));
  ASSERT_EQ(calls.size(), 1U);
  EXPECT_EQ(calls[0].request.ranges.size(), 2U);
  EXPECT_EQ(calls[0].request.features,
            (std::vector<std::string>{"tnum", "zero"}));
  EXPECT_EQ(calls[0].request.licence_text, "licence");
}

TEST(ThemeFontsTest, ASubsetWoff2FaceIsEncodedBeforeItIsChecked) {
  ThemeFiles files = DeclaredFiles("");
  files["theme.json"] =
      R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0","fonts":{)"
      R"("text":{"family":"Example","licence":"OFL-1.1",)"
      R"("licenceFile":"fonts/ofl.txt",)"
      R"("faces":[{"file":"fonts/regular.woff2"}]}}})";
  files["fonts/regular.woff2"] = "regular";
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(
      files, sanitiser, FontMode::kPack,
      [](std::string_view sfnt) {
        return std::optional<std::string>("woff2:" + std::string(sfnt));
      },
      Recording(calls), diagnostics));
  EXPECT_EQ(files.at("fonts/regular.woff2"),
            "woff2:clean:woff2:subset:clean:regular");
}

TEST(ThemeFontsTest, ARangeThatEndsBeforeItStartsIsAnError) {
  ThemeFiles files = DeclaredFiles(R"("unicodeRanges":["U+005A-0041"],)");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  EXPECT_FALSE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                 Recording(calls), diagnostics));
  EXPECT_TRUE(calls.empty());
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.ranges"));
  EXPECT_EQ(files.at("fonts/regular.ttf"), "regular");
}

TEST(ThemeFontsTest, ARuntimeRewriteNeverSubsets) {
  ThemeFiles files = DeclaredFiles("");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kRuntime,
                                Identity(), Recording(calls), diagnostics));
  EXPECT_TRUE(calls.empty());
  EXPECT_EQ(files.at("fonts/regular.ttf"), "clean:regular");
}

TEST(ThemeFontsTest, AFailedSubsetIsAnErrorAndLeavesTheFaceUntouched) {
  ThemeFiles files = DeclaredFiles("");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  const FontSubsetter failing = [](std::string_view, const FontSubsetRequest&) {
    return FontSubsetOutcome{
        .ok = false, .bytes = {}, .message = "no glyphs", .reserved_names = {}};
  };
  EXPECT_FALSE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                 failing, diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.subset"));
  EXPECT_EQ(files.at("fonts/regular.ttf"), "regular");
}

TEST(ThemeFontsTest, AReservedFontNameInTheSubsetIsReportedAsAWarning) {
  ThemeFiles files = DeclaredFiles("");
  const FakeSanitiser sanitiser;
  std::vector<Diagnostic> diagnostics;
  std::vector<SubsetCall> calls;
  ASSERT_TRUE(RewriteThemeFonts(files, sanitiser, FontMode::kPack, Identity(),
                                Recording(calls, {"Example Sans"}),
                                diagnostics));
  EXPECT_TRUE(
      HasRule(diagnostics, "theme.font.reserved_name", Severity::kWarning));
}

}
}
