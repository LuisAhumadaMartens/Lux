#include "umbra/theme/theme_fonts.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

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
      diagnostics);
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
      [](std::string_view) { return std::nullopt; }, diagnostics));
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
      diagnostics));
  EXPECT_TRUE(HasRule(diagnostics, "theme.font.size"));
}

}
}
