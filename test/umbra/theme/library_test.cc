#include "umbra/theme/library.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

std::vector<std::uint8_t> ReadCompiled() {
  std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/classic.luxc",
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

class ThemeLibraryTest : public testing::Test {
 protected:
  ThemeLibraryTest() : compiled_(ReadCompiled()) {}

  [[nodiscard]] std::vector<EmbeddedTheme> Embedded(
      std::string_view first, std::string_view second) const {
    std::vector<EmbeddedTheme> themes;
    themes.push_back(EmbeddedTheme{.id = first, .compiled = compiled_});
    if (!second.empty()) {
      themes.push_back(EmbeddedTheme{.id = second, .compiled = compiled_});
    }
    return themes;
  }

  [[nodiscard]] std::unique_ptr<ThemeFeed> OpenDefault(
      std::string_view id, const std::vector<std::string>& options = {},
      Palette palette = Palette::kSrgb) {
    return library_.Open(id, options, palette, diagnostics_);
  }

  std::vector<std::uint8_t> compiled_;
  ThemeLibrary library_;
  std::vector<Diagnostic> diagnostics_;
};

TEST_F(ThemeLibraryTest, TheCommittedCompiledThemeIsPresent) {
  EXPECT_FALSE(compiled_.empty());
}

TEST_F(ThemeLibraryTest, AnEmptyLibraryHasNoDefaultAndOpensNothing) {
  EXPECT_TRUE(library_.Themes().empty());
  EXPECT_TRUE(library_.DefaultId().empty());
  EXPECT_EQ(OpenDefault(""), nullptr);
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
  EXPECT_EQ(listed[0].publisher.state, PublisherState::kEmbedded);
  EXPECT_EQ(listed[1].publisher.state, PublisherState::kEmbedded);
  EXPECT_EQ(library_.DefaultId(), "cat.lux.theme.classic");
}

TEST_F(ThemeLibraryTest, AnEmptyIdentifierOpensTheDefault) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  const std::unique_ptr<ThemeFeed> feed = OpenDefault("");
  ASSERT_NE(feed, nullptr) << diagnostics_.size();
  EXPECT_NE(feed->Bodies()[0].find("\"theme\":\"cat.lux.theme.classic\""),
            std::string::npos);
}

TEST_F(ThemeLibraryTest, AnIdentifierThatIsNotEmbeddedFails) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(OpenDefault("cat.example.missing"), nullptr);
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

TEST_F(ThemeLibraryTest, AnEntryWithoutAnIdentifierOrDataIsRejected) {
  std::vector<EmbeddedTheme> themes;
  themes.push_back(EmbeddedTheme{.id = "", .compiled = compiled_});
  themes.push_back(EmbeddedTheme{.id = "cat.example.empty", .compiled = {}});
  EXPECT_FALSE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(diagnostics_.size(), 2U);
  EXPECT_TRUE(library_.Themes().empty());
}

TEST_F(ThemeLibraryTest, ACorruptCompiledThemeFailsWhenItIsOpened) {
  const std::vector<std::uint8_t> corrupt = {'{', 'x'};
  std::vector<EmbeddedTheme> themes;
  themes.push_back(
      EmbeddedTheme{.id = "cat.example.corrupt", .compiled = corrupt});
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(OpenDefault("cat.example.corrupt"), nullptr);
  EXPECT_TRUE(HasErrors(diagnostics_));
}

TEST_F(ThemeLibraryTest, AnEntryNamingAnotherThemeIsRefused) {
  const std::vector<EmbeddedTheme> themes = Embedded("cat.example.other", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(OpenDefault(""), nullptr);
  ASSERT_EQ(diagnostics_.size(), 1U);
  EXPECT_EQ(diagnostics_[0].rule, "theme.library.compiled");
}

TEST_F(ThemeLibraryTest, AMalformedOptionEntryRefusesTheTheme) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  EXPECT_EQ(OpenDefault("", {"nonsense"}), nullptr);
  EXPECT_TRUE(std::ranges::any_of(diagnostics_, [](const Diagnostic& found) {
    return found.rule == "theme.option.entry";
  }));
}

TEST_F(ThemeLibraryTest, ThePaletteReachesTheFeed) {
  const std::vector<EmbeddedTheme> themes =
      Embedded("cat.lux.theme.classic", "");
  ASSERT_TRUE(library_.AddEmbedded(themes, diagnostics_));
  const std::unique_ptr<ThemeFeed> feed =
      OpenDefault("", {}, Palette::kDisplayP3);
  ASSERT_NE(feed, nullptr);
  EXPECT_NE(feed->Bodies()[0].find("\"palette\":\"display-p3\""),
            std::string::npos);
}

}
}
