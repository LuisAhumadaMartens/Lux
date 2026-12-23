#include "umbra/theme/embedded_themes.h"

#include <cstddef>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/library.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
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
  EXPECT_EQ(themes[0].id, "cat.lux.theme.classic");
  EXPECT_EQ(themes[1].id, "cat.lux.theme.second");
  EXPECT_FALSE(themes[0].bundle.empty());
  EXPECT_FALSE(themes[1].bundle.empty());
}

TEST(EmbeddedThemesTest, TheFirstThemeIsTheDefaultAndTheSecondIsSelectable) {
  ThemeLibrary library(EmbeddedContract());
  std::vector<Diagnostic> diagnostics;
  ASSERT_TRUE(library.AddEmbedded(EmbeddedThemes(), diagnostics));
  EXPECT_EQ(library.DefaultId(), "cat.lux.theme.classic");
  const std::unique_ptr<ThemeFeed> first =
      library.Open("", Selection{}, diagnostics);
  const std::unique_ptr<ThemeFeed> second =
      library.Open("cat.lux.theme.second", Selection{}, diagnostics);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->Bodies()[0].find("\"theme\":\"cat.lux.theme.classic\""),
            std::string::npos);
  EXPECT_NE(second->Bodies()[0].find("\"theme\":\"cat.lux.theme.second\""),
            std::string::npos);
}

TEST(EmbeddedThemesTest, AnEmbeddedThemeResolvesLikeTheSameBundleAtRunTime) {
  const std::string bundle =
      ReadFile(std::string(LUX_OFFICIAL_THEMES) + "/classic.luxtheme");
  ASSERT_FALSE(bundle.empty());
  std::vector<Diagnostic> diagnostics;
  std::optional<ThemeFiles> files = UnpackBundle(bundle, diagnostics);
  ASSERT_TRUE(files.has_value());
  std::unique_ptr<ThemeResolver> resolver =
      ThemeResolver::Create(*std::move(files), EmbeddedContract(), diagnostics);
  const std::unique_ptr<ThemeFeed> registered =
      MakeThemeFeed(std::move(resolver), Selection{}, diagnostics);
  ASSERT_NE(registered, nullptr);

  ThemeLibrary library(EmbeddedContract());
  ASSERT_TRUE(library.AddEmbedded(EmbeddedThemes(), diagnostics));
  const std::unique_ptr<ThemeFeed> embedded =
      library.Open("cat.lux.theme.classic", Selection{}, diagnostics);
  ASSERT_NE(embedded, nullptr);
  for (std::size_t section = 0; section < kThemeSectionCount; ++section) {
    EXPECT_EQ(embedded->Bodies().at(section), registered->Bodies().at(section))
        << section;
  }
}

TEST(EmbeddedThemesTest, TheEmbeddedBytesAreTheCommittedBundle) {
  const std::string bundle =
      ReadFile(std::string(LUX_OFFICIAL_THEMES) + "/classic.luxtheme");
  const std::span<const EmbeddedTheme> themes = EmbeddedThemes();
  ASSERT_FALSE(themes.empty());
  EXPECT_EQ(
      std::string_view(reinterpret_cast<const char*>(themes[0].bundle.data()),
                       themes[0].bundle.size()),
      bundle);
}

}
}
