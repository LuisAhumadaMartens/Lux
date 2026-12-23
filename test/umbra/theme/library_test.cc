#include "umbra/theme/library.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

std::vector<std::uint8_t> ReadBundle() {
  std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/classic.luxtheme",
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

class ThemeLibraryTest : public testing::Test {
 protected:
  ThemeLibraryTest() : bundle_(ReadBundle()), library_(EmbeddedContract()) {}

  [[nodiscard]] std::vector<EmbeddedTheme> Embedded(
      const std::string& first, const std::string& second) const {
    std::vector<EmbeddedTheme> themes;
    themes.push_back(EmbeddedTheme{.id = first, .bundle = bundle_});
    if (!second.empty()) {
      themes.push_back(EmbeddedTheme{.id = second, .bundle = bundle_});
    }
    return themes;
  }

  std::vector<std::uint8_t> bundle_;
  ThemeLibrary library_;
  std::vector<Diagnostic> diagnostics_;
};

TEST_F(ThemeLibraryTest, TheCommittedBundleIsPresent) {
  EXPECT_FALSE(bundle_.empty());
}

TEST_F(ThemeLibraryTest, AnEmptyLibraryHasNoDefaultAndOpensNothing) {
  EXPECT_TRUE(library_.Themes().empty());
  EXPECT_TRUE(library_.DefaultId().empty());
  EXPECT_EQ(library_.Open("", Selection{}, diagnostics_), nullptr);
  EXPECT_TRUE(HasErrors(diagnostics_));
}

TEST_F(ThemeLibraryTest, TheFirstEmbeddedThemeIsTheDefault) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "cat.lux.theme.second");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  const std::vector<ThemeInfo> listed = library_.Themes();
  ASSERT_EQ(listed.size(), 2U);
  EXPECT_EQ(listed[0].id, "cat.lux.theme.classic");
  EXPECT_EQ(listed[1].id, "cat.lux.theme.second");
  EXPECT_EQ(listed[0].publisher, PublisherState::kEmbedded);
  EXPECT_EQ(listed[1].publisher, PublisherState::kEmbedded);
  EXPECT_EQ(library_.DefaultId(), "cat.lux.theme.classic");
}

TEST_F(ThemeLibraryTest, AnEmptyIdentifierOpensTheDefault) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  const std::unique_ptr<ThemeFeed> feed =
      library_.Open("", Selection{}, diagnostics_);
  ASSERT_NE(feed, nullptr) << diagnostics_.size();
  EXPECT_NE(feed->Bodies()[0].find("\"theme\":\"cat.lux.theme.classic\""),
            std::string::npos);
}

TEST_F(ThemeLibraryTest, AnIdentifierThatIsNotEmbeddedFails) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(library_.Open("cat.example.missing", Selection{}, diagnostics_),
            nullptr);
  ASSERT_EQ(diagnostics_.size(), 1U);
  EXPECT_EQ(diagnostics_[0].rule, "theme.library.unknown");
}

TEST_F(ThemeLibraryTest, ADuplicateIdentifierIsRejectedAndTheFirstKept) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "cat.lux.theme.classic");
  EXPECT_FALSE(library_.AddEmbedded(themes, diagnostics_));
  ASSERT_EQ(diagnostics_.size(), 1U);
  EXPECT_EQ(diagnostics_[0].rule, "theme.library.embedded");
  EXPECT_EQ(library_.Themes().size(), 1U);
}

TEST_F(ThemeLibraryTest, AnEntryWithoutAnIdentifierOrBundleIsRejected) {
  std::vector<EmbeddedTheme> themes;
  themes.push_back(EmbeddedTheme{.id = "", .bundle = bundle_});
  themes.push_back(EmbeddedTheme{.id = "cat.example.empty", .bundle = {}});
  EXPECT_FALSE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(diagnostics_.size(), 2U);
  EXPECT_TRUE(library_.Themes().empty());
}

TEST_F(ThemeLibraryTest, ACorruptBundleFailsWhenItIsOpened) {
  const std::vector<std::uint8_t> corrupt = {'{', 'x'};
  std::vector<EmbeddedTheme> themes;
  themes.push_back(
      EmbeddedTheme{.id = "cat.example.corrupt", .bundle = corrupt});
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(library_.Open("cat.example.corrupt", Selection{}, diagnostics_),
            nullptr);
  EXPECT_TRUE(HasErrors(diagnostics_));
}

TEST_F(ThemeLibraryTest, AMalformedOptionEntryRefusesTheTheme) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  Selection selection;
  selection.options.emplace_back("nonsense");
  EXPECT_EQ(library_.Open("", std::move(selection), diagnostics_), nullptr);
  EXPECT_TRUE(std::ranges::any_of(diagnostics_, [](const Diagnostic& found) {
    return found.rule == "theme.option.entry";
  }));
}

TEST_F(ThemeLibraryTest, TheSelectionOptionsAndPaletteReachTheFeed) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  Selection selection;
  selection.palette = Palette::kDisplayP3;
  const std::unique_ptr<ThemeFeed> feed =
      library_.Open("", std::move(selection), diagnostics_);
  ASSERT_NE(feed, nullptr);
  EXPECT_NE(feed->Bodies()[0].find("\"palette\":\"display-p3\""),
            std::string::npos);
}

}
}
