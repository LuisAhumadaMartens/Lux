#include "umbra/theme/embedded_themes.h"

#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

std::string ReadFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

TEST(EmbeddedThemesTest, TheBuildListsTheThemesInOrder) {
  const std::span<const EmbeddedTheme> themes = EmbeddedThemes();
  ASSERT_EQ(themes.size(), 2U);
  EXPECT_EQ(themes[0].id, "cat.lux.theme.daylight");
  EXPECT_EQ(themes[1].id, "cat.lux.theme.second");
  EXPECT_FALSE(themes[0].compiled.empty());
  EXPECT_FALSE(themes[1].compiled.empty());
}

TEST(EmbeddedThemesTest, TheFirstThemeIsTheDefaultAndTheSecondIsSelectable) {
  ThemeLibrary library;
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(library.AddEmbedded(EmbeddedThemes(), diagnostics));
  EXPECT_EQ(library.DefaultId(), "cat.lux.theme.daylight");
  const std::unique_ptr<ThemeFeed> first =
      library.Open("", {}, Palette::kSrgb, diagnostics);
  const std::unique_ptr<ThemeFeed> second =
      library.Open("cat.lux.theme.second", {}, Palette::kSrgb, diagnostics);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->Bodies()[0].find("\"theme\":\"cat.lux.theme.daylight\""),
            std::string::npos);
  EXPECT_NE(second->Bodies()[0].find("\"theme\":\"cat.lux.theme.second\""),
            std::string::npos);
}

TEST(EmbeddedThemesTest, AnEmbeddedThemeMatchesTheSameBundleLoadedAtRunTime) {
  const std::string bundle =
      ReadFile(std::string(LUX_OFFICIAL_THEMES) + "/daylight.lux");
  ASSERT_FALSE(bundle.empty());
  std::vector<Diagnostic> diagnostics;
  ThemeLibrary library;
  ASSERT_TRUE(library.AddEmbedded(EmbeddedThemes(), diagnostics));
  for (const Palette palette : kPalettes) {
    Selection selection;
    selection.palette = palette;
    const std::unique_ptr<ThemeFeed> loaded = LoadThemeBundle(
        bundle, EmbeddedContract(), std::move(selection), diagnostics);
    const std::unique_ptr<ThemeFeed> embedded =
        library.Open("cat.lux.theme.daylight", {}, palette, diagnostics);
    ASSERT_NE(loaded, nullptr);
    ASSERT_NE(embedded, nullptr);
    EXPECT_EQ(embedded->Bodies(), loaded->Bodies())
        << PaletteIdentifier(palette);
  }
}

TEST(EmbeddedThemesTest, ACorruptBundleIsNotLoadedAtRunTime) {
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(LoadThemeBundle("{x", EmbeddedContract(), Selection{}, diagnostics),
            nullptr);
  EXPECT_TRUE(HasErrors(diagnostics));
}

TEST(EmbeddedThemesTest, TheEmbeddedThemeReadsAsTheCommittedCompiledTheme) {
  const std::string compiled =
      ReadFile(std::string(LUX_OFFICIAL_THEMES) + "/daylight.luxc");
  const std::span<const EmbeddedTheme> themes = EmbeddedThemes();
  ASSERT_FALSE(themes.empty());
  const std::optional<CompiledTheme> committed = ReadCompiledTheme(std::span(
      reinterpret_cast<const std::uint8_t*>(compiled.data()), compiled.size()));
  const std::optional<CompiledTheme> embedded =
      ReadCompiledTheme(themes[0].compiled, themes[0].shared);
  ASSERT_TRUE(committed.has_value());
  ASSERT_TRUE(embedded.has_value());
  EXPECT_EQ(embedded->id, committed->id);
  EXPECT_EQ(embedded->settings, committed->settings);
  EXPECT_EQ(embedded->fragments, committed->fragments);
  EXPECT_EQ(embedded->chunks, committed->chunks);
  EXPECT_EQ(embedded->bodies, committed->bodies);
  EXPECT_EQ(embedded->variants, committed->variants);
  EXPECT_EQ(embedded->fonts, committed->fonts);
}

TEST(EmbeddedThemesTest, DataThatTwoThemesHaveInCommonIsStoredOnce) {
  const std::span<const EmbeddedTheme> themes = EmbeddedThemes();
  ASSERT_EQ(themes.size(), 2U);
  const SharedThemeData& first = themes[0].shared;
  const SharedThemeData& second = themes[1].shared;
  EXPECT_FALSE(first.fragment_ends.empty());
  EXPECT_EQ(first.fragments.data(), second.fragments.data());
  EXPECT_EQ(first.structure.data(), second.structure.data());
  EXPECT_LT(themes[0].compiled.size(), first.fragments.size() / 4);
  EXPECT_LT(themes[1].compiled.size(), first.fragments.size() / 4);
}

}
}
