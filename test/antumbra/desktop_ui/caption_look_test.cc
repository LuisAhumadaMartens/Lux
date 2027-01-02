#include "lux/desktop_ui/caption_look.h"

#include <gtest/gtest.h>

#include <optional>

#include "lux/desktop_ui/geometry.h"
#include "penumbra/interface/port_types.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui {
namespace {

using umbra::text::CaptionAppearance;
using umbra::text::CaptionRgba;

constexpr CaptionRgba kBlack{.red = 0, .green = 0, .blue = 0, .alpha = 255};
constexpr CaptionRgba kClear{};

void ExpectSameColour(const Rgba& actual, const CaptionRgba& expected) {
  const Rgba wanted = RgbaOf(expected);
  EXPECT_FLOAT_EQ(actual.red, wanted.red);
  EXPECT_FLOAT_EQ(actual.green, wanted.green);
  EXPECT_FLOAT_EQ(actual.blue, wanted.blue);
  EXPECT_FLOAT_EQ(actual.alpha, wanted.alpha);
}

CaptionAppearance Attached() {
  CaptionAppearance appearance;
  appearance.style_id = "com.example.captions.outline";
  appearance.text = {.red = 255, .green = 244, .blue = 192, .alpha = 255};
  appearance.outline =
      umbra::text::CaptionOutline{.colour = kBlack, .width = 0.08};
  appearance.shadows = {umbra::text::CaptionShadow{
      .colour = kBlack, .x = 0.06, .y = 0.08, .blur = 0.0}};
  appearance.background = kClear;
  appearance.background_padding = 0.5;
  appearance.background_radius = 0.25;
  return appearance;
}

TEST(CaptionLookTest, WithoutAnAppearanceTheBundledStyleIsDrawn) {
  const umbra::text::CaptionStyleStore styles;
  const umbra::text::CaptionStyle& bundled = styles.Bundled();
  ASSERT_TRUE(bundled.text.has_value());
  ASSERT_TRUE(bundled.background.has_value());
  const CaptionLook look = CaptionLookFor(std::nullopt, {});
  ExpectSameColour(look.text, *bundled.text);
  ExpectSameColour(look.box, bundled.background->colour);
  ExpectSameColour(look.window, kClear);
  EXPECT_FLOAT_EQ(look.padding_em,
                  static_cast<float>(bundled.background->padding.value()));
  EXPECT_FLOAT_EQ(look.radius_em,
                  static_cast<float>(bundled.background->radius.value()));
  EXPECT_FALSE(look.outline.has_value());
  EXPECT_TRUE(look.shadows.empty());
  EXPECT_FALSE(look.styled_edge);
  EXPECT_FALSE(look.edge_style.has_value());
}

TEST(CaptionLookTest, TheAttachedStyleGivesEveryDefault) {
  const CaptionLook look = CaptionLookFor(Attached(), {});
  ExpectSameColour(look.text, Attached().text);
  ExpectSameColour(look.box, kClear);
  EXPECT_FLOAT_EQ(look.padding_em, 0.5F);
  EXPECT_FLOAT_EQ(look.radius_em, 0.25F);
  ASSERT_TRUE(look.outline.has_value());
  EXPECT_FLOAT_EQ(look.outline->width_em, 0.08F);
  ASSERT_EQ(look.shadows.size(), 1U);
  EXPECT_FLOAT_EQ(look.shadows.front().x_em, 0.06F);
  EXPECT_FLOAT_EQ(look.shadows.front().y_em, 0.08F);
  EXPECT_FLOAT_EQ(look.shadows.front().blur_em, 0.0F);
  EXPECT_TRUE(look.styled_edge);
}

TEST(CaptionLookTest, AnEdgePreferenceReplacesOutlineShadowAndEdgeStyle) {
  CaptionAppearance appearance = Attached();
  appearance.edge_style = penumbra::CaptionEdgeStyle::kUniform;
  penumbra::CaptionPreferences preferences;
  preferences.edge_style = penumbra::CaptionEdgeStyle::kDepressed;
  const CaptionLook look = CaptionLookFor(appearance, preferences);
  EXPECT_EQ(look.edge_style, penumbra::CaptionEdgeStyle::kDepressed);
  EXPECT_FALSE(look.outline.has_value());
  EXPECT_TRUE(look.shadows.empty());
  EXPECT_FALSE(look.styled_edge);
}

TEST(CaptionLookTest, TheDeviceEdgeStyleIsKeptWithoutAPreference) {
  CaptionAppearance appearance = Attached();
  appearance.outline.reset();
  appearance.shadows.clear();
  appearance.edge_style = penumbra::CaptionEdgeStyle::kDropShadow;
  const CaptionLook look = CaptionLookFor(appearance, {});
  EXPECT_EQ(look.edge_style, penumbra::CaptionEdgeStyle::kDropShadow);
  EXPECT_FALSE(look.styled_edge);
}

TEST(CaptionLookTest, ASizePreferenceWinsOverTheDeviceScale) {
  CaptionAppearance appearance = Attached();
  appearance.font_size_scale = 1.5;
  EXPECT_EQ(CaptionLookFor(appearance, {}).font_size_scale, 1.5);
  penumbra::CaptionPreferences preferences;
  preferences.font_size_scale = 2.0;
  EXPECT_EQ(CaptionLookFor(appearance, preferences).font_size_scale, 2.0);
  appearance.font_size_scale = 1.0;
  EXPECT_FALSE(CaptionLookFor(appearance, {}).font_size_scale.has_value());
}

TEST(CaptionLookTest, TheDeviceFontFamilyIsOfferedToTheRuns) {
  CaptionAppearance appearance = Attached();
  EXPECT_FALSE(CaptionLookFor(appearance, {}).style_font_family.has_value());
  appearance.font_family = penumbra::CaptionFontFamily::kMonospaceSerif;
  EXPECT_EQ(CaptionLookFor(appearance, {}).style_font_family,
            penumbra::CaptionFontFamily::kMonospaceSerif);
}

}
}
