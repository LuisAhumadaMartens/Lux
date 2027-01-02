#include "penumbra/android/caption_settings.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#include "penumbra/interface/port_types.h"

namespace penumbra::android {
namespace {

int32_t Bits(float value) { return std::bit_cast<int32_t>(value); }

int32_t Argb(uint32_t value) { return static_cast<int32_t>(value); }

void ExpectColor(const std::optional<CaptionColor>& color, int red, int green,
                 int blue) {
  ASSERT_TRUE(color.has_value());
  EXPECT_EQ(color->red, red);
  EXPECT_EQ(color->green, green);
  EXPECT_EQ(color->blue, blue);
}

void ExpectNoPreference(const CaptionPreferences& preferences) {
  EXPECT_FALSE(preferences.enabled.has_value());
  EXPECT_FALSE(preferences.font_family.has_value());
  EXPECT_FALSE(preferences.font_size_scale.has_value());
  EXPECT_FALSE(preferences.text_color.has_value());
  EXPECT_FALSE(preferences.text_opacity.has_value());
  EXPECT_FALSE(preferences.background_color.has_value());
  EXPECT_FALSE(preferences.background_opacity.has_value());
  EXPECT_FALSE(preferences.window_color.has_value());
  EXPECT_FALSE(preferences.window_opacity.has_value());
  EXPECT_FALSE(preferences.edge_style.has_value());
  EXPECT_FALSE(preferences.position_offset_percent.has_value());
}

TEST(AndroidCaptionSettingsTest, ParsesEveryReportedField) {
  const std::array<int32_t, 8> report = {1,
                                         Bits(1.5F),
                                         15,
                                         Argb(0xFFFF8000U),
                                         Argb(0x80000000U),
                                         Argb(0x000000FFU),
                                         2,
                                         6};
  const auto settings = ParseCaptionReport(report);
  ASSERT_TRUE(settings.ok()) << settings.status();
  EXPECT_TRUE(settings->enabled);
  EXPECT_EQ(settings->font_scale, 1.5F);
  EXPECT_EQ(settings->foreground_argb, 0xFFFF8000U);
  EXPECT_EQ(settings->background_argb, 0x80000000U);
  EXPECT_EQ(settings->window_argb, 0x000000FFU);
  EXPECT_EQ(settings->edge_type, 2);
  EXPECT_EQ(settings->font_family, CaptionFontFamily::kCursive);
}

TEST(AndroidCaptionSettingsTest, LeavesAbsentStyleFieldsUnset) {
  const std::array<int32_t, 8> report = {0, Bits(1.0F), 0, -1, -1, -1, 1, 0};
  const auto settings = ParseCaptionReport(report);
  ASSERT_TRUE(settings.ok()) << settings.status();
  EXPECT_FALSE(settings->enabled);
  EXPECT_FALSE(settings->foreground_argb.has_value());
  EXPECT_FALSE(settings->background_argb.has_value());
  EXPECT_FALSE(settings->window_argb.has_value());
  EXPECT_FALSE(settings->edge_type.has_value());
  EXPECT_FALSE(settings->font_family.has_value());
}

TEST(AndroidCaptionSettingsTest, RejectsAReportOfTheWrongSize) {
  const std::array<int32_t, 7> short_report = {};
  const std::array<int32_t, 9> long_report = {};
  EXPECT_FALSE(ParseCaptionReport(short_report).ok());
  EXPECT_FALSE(ParseCaptionReport(long_report).ok());
  EXPECT_FALSE(ParseCaptionReport({}).ok());
}

TEST(AndroidCaptionSettingsTest, MapsEveryTypefaceCode) {
  const std::array<CaptionFontFamily, 7> families = {
      CaptionFontFamily::kMonospaceSerif, CaptionFontFamily::kProportionalSerif,
      CaptionFontFamily::kMonospaceSans,  CaptionFontFamily::kProportionalSans,
      CaptionFontFamily::kCasual,         CaptionFontFamily::kCursive,
      CaptionFontFamily::kSmallCaps};
  for (int32_t code = -1; code <= 8; ++code) {
    const std::array<int32_t, 8> report = {1, Bits(1.0F), 0, 0, 0, 0, 0, code};
    const auto settings = ParseCaptionReport(report);
    ASSERT_TRUE(settings.ok());
    if (code >= 1 && code <= 7) {
      EXPECT_EQ(settings->font_family,
                families.at(static_cast<size_t>(code - 1)))
          << code;
    } else {
      EXPECT_FALSE(settings->font_family.has_value()) << code;
    }
  }
}

TEST(AndroidCaptionSettingsTest, ExpressesNoPreferenceWhileCaptionsAreOff) {
  CaptionSettings settings;
  settings.enabled = false;
  settings.font_scale = 2.0F;
  settings.foreground_argb = 0xFFFF0000U;
  settings.edge_type = 1;
  settings.font_family = CaptionFontFamily::kCasual;
  ExpectNoPreference(MapCaptionSettings(settings));
}

TEST(AndroidCaptionSettingsTest, RequestsCaptionsAndCarriesTheAppearance) {
  CaptionSettings settings;
  settings.enabled = true;
  settings.font_scale = 1.5F;
  settings.foreground_argb = 0xFF102030U;
  settings.background_argb = 0x33405060U;
  settings.window_argb = 0x00708090U;
  settings.edge_type = 1;
  settings.font_family = CaptionFontFamily::kSmallCaps;
  const CaptionPreferences preferences = MapCaptionSettings(settings);
  EXPECT_EQ(preferences.enabled, true);
  EXPECT_EQ(preferences.font_size_scale, 1.5);
  EXPECT_EQ(preferences.font_family, CaptionFontFamily::kSmallCaps);
  ExpectColor(preferences.text_color, 0x10, 0x20, 0x30);
  EXPECT_EQ(preferences.text_opacity, 1.0);
  ExpectColor(preferences.background_color, 0x40, 0x50, 0x60);
  EXPECT_EQ(preferences.background_opacity, 0x33 / 255.0);
  ExpectColor(preferences.window_color, 0x70, 0x80, 0x90);
  EXPECT_EQ(preferences.window_opacity, 0.0);
  EXPECT_EQ(preferences.edge_style, CaptionEdgeStyle::kUniform);
  EXPECT_FALSE(preferences.position_offset_percent.has_value());
}

TEST(AndroidCaptionSettingsTest, MapsEveryEdgeType) {
  const std::array<CaptionEdgeStyle, 5> styles = {
      CaptionEdgeStyle::kNone, CaptionEdgeStyle::kUniform,
      CaptionEdgeStyle::kDropShadow, CaptionEdgeStyle::kRaised,
      CaptionEdgeStyle::kDepressed};
  for (int32_t edge = -1; edge <= 5; ++edge) {
    CaptionSettings settings;
    settings.enabled = true;
    settings.edge_type = edge;
    const CaptionPreferences preferences = MapCaptionSettings(settings);
    if (edge >= 0 && edge <= 4) {
      EXPECT_EQ(preferences.edge_style, styles.at(static_cast<size_t>(edge)))
          << edge;
    } else {
      EXPECT_FALSE(preferences.edge_style.has_value()) << edge;
    }
  }
}

TEST(AndroidCaptionSettingsTest, IgnoresAFontScaleThatIsNotPositiveAndFinite) {
  for (const float scale : {0.0F, -1.0F, std::numeric_limits<float>::infinity(),
                            std::numeric_limits<float>::quiet_NaN()}) {
    CaptionSettings settings;
    settings.enabled = true;
    settings.font_scale = scale;
    EXPECT_FALSE(MapCaptionSettings(settings).font_size_scale.has_value());
  }
}

}
}
