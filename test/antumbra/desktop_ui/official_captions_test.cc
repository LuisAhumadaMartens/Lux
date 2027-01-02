#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "committed_theme.h"
#include "lux/desktop_ui/caption_look.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "penumbra/interface/port_types.h"
#include "theme_caption_appearance.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui {
namespace {

constexpr std::array<std::string_view, 17> kOfficialThemes = {
    "aurora",  "beam",     "comet", "dawn",     "daylight", "eclipse",
    "firefly", "glimmer",  "haze",  "horizon",  "lantern",  "laser",
    "lumen",   "meridian", "opal",  "spectrum", "twilight"};
constexpr std::array<std::string_view, 6> kTwoRowThemes = {
    "aurora", "dawn", "daylight", "eclipse", "spectrum", "twilight"};

std::string SettingsOf(std::string_view name) {
  const std::optional<DesktopTheme> theme =
      testing::CommittedTheme(std::string(name));
  EXPECT_TRUE(theme.has_value()) << name;
  return theme.has_value() ? std::string(theme->feed->Settings())
                           : std::string();
}

CaptionLook SoftLook(const penumbra::CaptionPreferences& preferences = {}) {
  return CaptionLookFor(testing::ThemeCaptionAppearance(SettingsOf("dawn")),
                        preferences);
}

TEST(OfficialCaptionsTest, EveryOfficialThemeSuggestsTheSoftStyle) {
  for (const std::string_view name : kOfficialThemes) {
    SCOPED_TRACE(name);
    const umbra::text::CaptionAppearance appearance =
        testing::ThemeCaptionAppearance(SettingsOf(name));
    EXPECT_EQ(appearance.style_id, umbra::text::kSoftCaptionStyleId);
    EXPECT_EQ(appearance.background.alpha, 0);
    EXPECT_EQ(appearance.shadows.size(), 3U);
  }
}

TEST(OfficialCaptionsTest, TheTwoRowThemesPutCaptions78PixelsUp) {
  for (const std::string_view name : kTwoRowThemes) {
    SCOPED_TRACE(name);
    EXPECT_NE(SettingsOf(name).find(R"("ui.controls.spacing.captions_px":78)"),
              std::string::npos);
  }
}

TEST(OfficialCaptionsTest, TheSoftLookIsWhiteTextWithThreeBlurredShadows) {
  const CaptionLook look = SoftLook();
  EXPECT_EQ(look.text, (Rgba{1, 1, 1, 1}));
  EXPECT_EQ(look.box.alpha, 0);
  EXPECT_FLOAT_EQ(look.padding_em, 0);
  EXPECT_TRUE(look.styled_edge);
  EXPECT_FALSE(look.outline.has_value());
  ASSERT_EQ(look.shadows.size(), 3U);
  const std::array<float, 3> blur{2, 4, 12};
  const std::array<float, 3> opacity{0.85F, 0.75F, 0.5F};
  for (std::size_t index = 0; index < look.shadows.size(); ++index) {
    const auto& shadow = look.shadows[index];
    EXPECT_TRUE(shadow.in_pixels);
    EXPECT_FLOAT_EQ(shadow.x, 0);
    EXPECT_FLOAT_EQ(shadow.y, static_cast<float>(index));
    EXPECT_FLOAT_EQ(shadow.blur, blur[index]);
    EXPECT_FLOAT_EQ(shadow.colour.alpha, opacity[index]);
  }
}

TEST(OfficialCaptionsTest, ARequiredEdgeReplacesTheSoftShadows) {
  penumbra::CaptionPreferences preferences;
  preferences.edge_style = penumbra::CaptionEdgeStyle::kUniform;
  const CaptionLook look = SoftLook(preferences);
  EXPECT_EQ(look.edge_style, penumbra::CaptionEdgeStyle::kUniform);
  EXPECT_TRUE(look.shadows.empty());
  EXPECT_FALSE(look.styled_edge);
  EXPECT_EQ(look.text, (Rgba{1, 1, 1, 1}));
}

TEST(OfficialCaptionsTest, ARequiredSizeIsKeptBesideTheSoftLook) {
  penumbra::CaptionPreferences preferences;
  preferences.font_size_scale = 1.5;
  const CaptionLook look = SoftLook(preferences);
  EXPECT_EQ(look.font_size_scale, 1.5);
  EXPECT_EQ(look.shadows.size(), 3U);
}

TEST(OfficialCaptionsTest, WithoutAnOfficialThemeTheBundledBoxStays) {
  const CaptionLook look = CaptionLookFor(std::nullopt, {});
  EXPECT_GT(look.box.alpha, 0);
  EXPECT_TRUE(look.shadows.empty());
}

}
}
