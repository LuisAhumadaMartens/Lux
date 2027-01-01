#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/style.h"
#include "umbra/theme/feed.h"

namespace lux::desktop_ui {
namespace {

constexpr std::array<std::string_view, 17> kOfficialThemes = {
    "aurora",  "beam",     "comet", "dawn",     "daylight", "eclipse",
    "firefly", "glimmer",  "haze",  "horizon",  "lantern",  "laser",
    "lumen",   "meridian", "opal",  "spectrum", "twilight"};

TEST(ThemeFontOrderTest, TheOfficialThemesDrawTheSystemFontAndNotTheAppFont) {
  for (const std::string_view theme : kOfficialThemes) {
    SCOPED_TRACE(theme);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = absl::StrCat("cat.lux.theme.", theme),
                     .options = {},
                     .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    const absl::StatusOr<Style> style = StyleOf(*opened->feed);
    ASSERT_TRUE(style.ok()) << style.status();
    EXPECT_EQ(style->font_families, std::vector<std::string>{"system"});
    const absl::StatusOr<ThemeFontStack> stack = ReadThemeFontStack(
        opened->feed->Bodies().at(
            static_cast<std::size_t>(umbra::theme::ThemeSection::kFonts)),
        style->font_families);
    ASSERT_TRUE(stack.ok()) << stack.status();
    EXPECT_TRUE(stack->empty());
  }
}

TEST(ThemeFontOrderTest, AThemeThatStartsWithTheInheritedFontStillTakesIt) {
  const absl::StatusOr<ThemeFontStack> stack =
      ReadThemeFontStack("{}", std::vector<std::string>{"inherit", "system"});
  ASSERT_TRUE(stack.ok());
  ASSERT_EQ(stack->size(), 1U);
  EXPECT_EQ(stack->front(), nullptr);
}

}
}
