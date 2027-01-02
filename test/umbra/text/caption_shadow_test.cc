#include <cstdint>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_style.h"

namespace umbra::text {
namespace {

constexpr CaptionRgba kWhite{
    .red = 255, .green = 255, .blue = 255, .alpha = 255};
constexpr CaptionRgba kClear{};

std::string ReadFile(const std::string& path) {
  const std::ifstream stream(path, std::ios::binary);
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

std::string Style(std::string_view shadow) {
  std::string json =
      R"({"format":1,"id":"com.example.captions.shadow","name":"Shadow",)";
  json.append(R"("shadow":)");
  json.append(shadow);
  json.push_back('}');
  return json;
}

CaptionShadow Shadow(std::uint8_t alpha, double y, double blur) {
  return CaptionShadow{
      .colour = {.red = 0, .green = 0, .blue = 0, .alpha = alpha},
      .x = 0.0,
      .y = y,
      .blur = blur};
}

const std::vector<CaptionShadow>& SoftShadows() {
  static const auto* const kShadows = new std::vector<CaptionShadow>{
      {.colour = {.alpha = 255},
       .y = 0,
       .blur = 2,
       .in_pixels = true,
       .opacity = 0.85},
      {.colour = {.alpha = 255},
       .y = 1,
       .blur = 4,
       .in_pixels = true,
       .opacity = 0.75},
      {.colour = {.alpha = 255},
       .y = 2,
       .blur = 12,
       .in_pixels = true,
       .opacity = 0.5},
  };
  return *kShadows;
}

TEST(CaptionShadowTest, AListOfShadowsIsReadInOrderWithTheirBlur) {
  const CaptionStyleParse parsed = ParseCaptionStyle(
      Style(R"([{"colour":"#000000d9","x":0,"y":0,"blur":0.111},)"
            R"({"colour":"#000000bf","x":0,"y":0.056,"blur":0.222},)"
            R"({"colour":"#00000080","x":0,"y":0.111,"blur":0.667}])"));
  ASSERT_TRUE(parsed.style.has_value());
  EXPECT_TRUE(parsed.diagnostics.empty());
  ASSERT_TRUE(parsed.style->edge.has_value());
  EXPECT_FALSE(parsed.style->edge->outline.has_value());
  EXPECT_EQ(parsed.style->edge->shadows,
            (std::vector<CaptionShadow>{Shadow(0xD9, 0.0, 0.111),
                                        Shadow(0xBF, 0.056, 0.222),
                                        Shadow(0x80, 0.111, 0.667)}));
}

TEST(CaptionShadowTest, PixelShadowsKeepTheirOwnLimits) {
  EXPECT_FALSE(
      ParseCaptionStyle(Style(R"({"colour":"#000000","x":1,"y":0})")).style);
  EXPECT_FALSE(ParseCaptionStyle(
                   Style(R"({"colour":"#000000","x":33,"y":0,"unit":"px"})"))
                   .style);
  EXPECT_FALSE(
      ParseCaptionStyle(
          Style(R"({"colour":"#000000","x":0,"y":0,"blur":65,"unit":"px"})"))
          .style);
  EXPECT_FALSE(ParseCaptionStyle(
                   Style(R"({"colour":"#000000","x":0,"y":0,"unit":"pt"})"))
                   .style);
  EXPECT_FALSE(ParseCaptionStyle(
                   Style(R"({"colour":"#000000","x":0,"y":0,"opacity":2})"))
                   .style);
}

TEST(CaptionShadowTest, OneShadowWithoutABlurIsHard) {
  const CaptionStyleParse parsed =
      ParseCaptionStyle(Style(R"({"colour":"#000000","x":0.1,"y":0.2})"));
  ASSERT_TRUE(parsed.style.has_value());
  ASSERT_TRUE(parsed.style->edge.has_value());
  ASSERT_EQ(parsed.style->edge->shadows.size(), 1U);
  EXPECT_EQ(parsed.style->edge->shadows.front().blur, 0.0);
}

TEST(CaptionShadowTest, AShadowWithOnlyABlurIsVisible) {
  EXPECT_TRUE(IsVisibleShadow(Shadow(0xFF, 0.0, 0.1)));
  EXPECT_TRUE(IsVisibleShadow(Shadow(0xFF, 0.1, 0.0)));
  EXPECT_FALSE(IsVisibleShadow(Shadow(0xFF, 0.0, 0.0)));
}

TEST(CaptionShadowTest, TheBuildHoldsTheSoftStyleOfTheOfficialThemes) {
  const CaptionStyleParse parsed = ParseCaptionStyle(SoftCaptionStyleJson());
  ASSERT_TRUE(parsed.style.has_value());
  EXPECT_TRUE(parsed.diagnostics.empty());
  EXPECT_EQ(SoftCaptionStyleJson(),
            ReadFile(std::string(LUX_CAPTION_STYLE_DIR) + "/soft.json"));
  const CaptionStyleStore styles;
  const CaptionStyleSelection selected = styles.Select(kSoftCaptionStyleId);
  ASSERT_NE(selected.style, nullptr);
  EXPECT_FALSE(selected.unknown);
  EXPECT_EQ(selected.style->id, kSoftCaptionStyleId);
  EXPECT_EQ(selected.style->text, kWhite);
  ASSERT_TRUE(selected.style->background.has_value());
  EXPECT_EQ(selected.style->background->colour, kClear);
  ASSERT_TRUE(selected.style->edge.has_value());
  EXPECT_EQ(selected.style->edge->shadows, SoftShadows());
  const std::vector<const CaptionStyle*> listed = styles.List();
  EXPECT_EQ(listed.size(), 2U);
  EXPECT_EQ(styles.Bundled().id, kBundledCaptionStyleId);
}

TEST(CaptionShadowTest, TheSoftIdentifierCannotBeRegistered) {
  CaptionStyleStore styles;
  const CaptionStyleReport report = styles.Register(
      R"({"format":1,"id":"cat.lux.captions.soft","name":"Other"})");
  EXPECT_FALSE(report.registered);
  ASSERT_FALSE(report.diagnostics.empty());
  EXPECT_EQ(report.diagnostics.back().rule, "caption_style.registry.bundled");
  EXPECT_EQ(styles.Select(kSoftCaptionStyleId).style->name, "Soft shadow");
}

class SoftAppearanceTest : public testing::Test {
 protected:
  void Suggest() {
    ASSERT_TRUE(
        store_
            .ReplaceThemeJson(
                R"({"ui.progress.rest":"line","ui.progress.wake":"hover",)"
                R"("ui.progress.knob":"awake","ui.progress.segments":"none",)"
                R"("ui.progress.preview":"time",)"
                R"("ui.time.mode":"elapsed_total",)"
                R"("ui.video.fill.mode":"solid",)"
                R"("ui.video.fill.color":"#000000",)"
                R"("text.caption_style.id":"cat.lux.captions.soft"})")
            .ok());
  }

  CaptionAppearance Resolve(const penumbra::CaptionDefaults& device = {}) {
    return ResolveCaptionAppearance(store_.TakeSnapshot(), styles_, device);
  }

  settings::Store store_{settings::GetRegistry(), settings::Platform::kLinux};
  CaptionStyleStore styles_;
};

TEST_F(SoftAppearanceTest, ASuggestedSoftStyleDrawsWhiteTextWithoutABox) {
  Suggest();
  const CaptionAppearance appearance = Resolve();
  EXPECT_EQ(appearance.style_id, kSoftCaptionStyleId);
  EXPECT_EQ(appearance.text, kWhite);
  EXPECT_EQ(appearance.background, kClear);
  EXPECT_EQ(appearance.background_padding, 0.0);
  EXPECT_FALSE(appearance.outline.has_value());
  EXPECT_FALSE(appearance.edge_style.has_value());
  EXPECT_EQ(appearance.shadows, SoftShadows());
}

TEST_F(SoftAppearanceTest, UnrequiredDeviceDefaultsDoNotReplaceTheSoftLook) {
  Suggest();
  penumbra::CaptionDefaults device;
  device.text_color = penumbra::CaptionColor{.red = 1, .green = 2, .blue = 3};
  device.background_color =
      penumbra::CaptionColor{.red = 4, .green = 5, .blue = 6};
  device.background_opacity = 1.0;
  device.edge_style = penumbra::CaptionEdgeStyle::kUniform;
  const CaptionAppearance appearance = Resolve(device);
  EXPECT_EQ(appearance.text, kWhite);
  EXPECT_EQ(appearance.background, kClear);
  EXPECT_FALSE(appearance.edge_style.has_value());
  EXPECT_EQ(appearance.shadows, SoftShadows());
}

TEST_F(SoftAppearanceTest, WithoutTheSuggestionTheBundledBoxStays) {
  const CaptionAppearance appearance = Resolve();
  EXPECT_TRUE(appearance.style_id.empty());
  EXPECT_GT(appearance.background.alpha, 0);
  EXPECT_TRUE(appearance.shadows.empty());
}

}
}
