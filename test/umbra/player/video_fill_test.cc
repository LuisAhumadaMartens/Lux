#include "umbra/player/video_fill.h"

#include <optional>

#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {
namespace {

using penumbra::VideoColour;
using penumbra::VideoFillMode;
using settings::UiVideoFillMode;

TEST(VideoFillTest, ParsesSixAndEightDigitColours) {
  EXPECT_EQ(
      ParseHexColour("#336699"),
      (VideoColour{.red = 0x33, .green = 0x66, .blue = 0x99, .alpha = 255}));
  EXPECT_EQ(
      ParseHexColour("#AABBCC80"),
      (VideoColour{.red = 0xaa, .green = 0xbb, .blue = 0xcc, .alpha = 0x80}));
}

TEST(VideoFillTest, RejectsMalformedColours) {
  EXPECT_FALSE(ParseHexColour("").has_value());
  EXPECT_FALSE(ParseHexColour("336699").has_value());
  EXPECT_FALSE(ParseHexColour("#336").has_value());
  EXPECT_FALSE(ParseHexColour("#33669").has_value());
  EXPECT_FALSE(ParseHexColour("#3366990").has_value());
  EXPECT_FALSE(ParseHexColour("#33669g").has_value());
  EXPECT_FALSE(ParseHexColour("#3366990011").has_value());
}

TEST(VideoFillTest, ResolvesATokenReferenceThroughTheTable) {
  const ColourTokens tokens{
      {"player.video.backdrop",
       VideoColour{.red = 12, .green = 34, .blue = 56, .alpha = 255}}};
  const penumbra::VideoFill fill =
      ResolveVideoFill(UiVideoFillMode::kSolid, "{player.video.backdrop}", "",
                       {.colours = tokens, .ambient_filters = {}});
  EXPECT_EQ(fill.mode, VideoFillMode::kSolid);
  EXPECT_EQ(fill.colour,
            (VideoColour{.red = 12, .green = 34, .blue = 56, .alpha = 255}));
}

TEST(VideoFillTest, ALiteralColourNeedsNoTokens) {
  const penumbra::VideoFill fill =
      ResolveVideoFill(UiVideoFillMode::kSolid, "#102030", "", {});
  EXPECT_EQ(fill.colour,
            (VideoColour{.red = 16, .green = 32, .blue = 48, .alpha = 255}));
}

TEST(VideoFillTest, AnUnknownTokenKeepsThePortDefault) {
  const penumbra::VideoFill fill = ResolveVideoFill(
      UiVideoFillMode::kSolid, "{player.video.backdrop}", "", {});
  EXPECT_EQ(fill.colour, VideoColour{});
  EXPECT_EQ(fill.colour.alpha, 255);
}

TEST(VideoFillTest, TheModeIsCarriedThrough) {
  EXPECT_EQ(ResolveVideoFill(UiVideoFillMode::kAmbient, "#000000", "", {}).mode,
            VideoFillMode::kAmbient);
  EXPECT_EQ(ResolveVideoFill(UiVideoFillMode::kSolid, "#000000", "", {}).mode,
            VideoFillMode::kSolid);
}

ThemePaint PaintWithAFilter() {
  penumbra::VideoFilterStack stack;
  stack.blur_percent = 6.0F;
  stack.operation_count = 1;
  stack.operations.at(0) = {.kind = penumbra::VideoFilterKind::kSaturate,
                            .amount = 1.5F};
  return {.colours = {}, .ambient_filters = {{"ambient", stack}}};
}

TEST(VideoFillTest, AnAmbientFillCarriesTheNamedStack) {
  const ThemePaint paint = PaintWithAFilter();
  const penumbra::VideoFill fill =
      ResolveVideoFill(UiVideoFillMode::kAmbient, "#000000", "ambient", paint);
  EXPECT_EQ(fill.mode, VideoFillMode::kAmbient);
  EXPECT_EQ(fill.filter, paint.ambient_filters.at("ambient"));
}

TEST(VideoFillTest, AnAmbientFillCarriesTheRegisteredEffectOfTheStack) {
  ThemePaint paint = PaintWithAFilter();
  paint.ambient_filters.at("ambient").effect = {
      .name = "com.example.effect.ripple",
      .parameters = {{.name = "strength", .value = 0.4F}}};
  const penumbra::VideoFill fill =
      ResolveVideoFill(UiVideoFillMode::kAmbient, "#000000", "ambient", paint);
  EXPECT_EQ(fill.filter.effect.name, "com.example.effect.ripple");
  ASSERT_EQ(fill.filter.effect.parameters.size(), 1U);
  EXPECT_EQ(fill.filter.effect.parameters[0].name, "strength");
  EXPECT_EQ(fill.filter.operation_count, 1);
  EXPECT_TRUE(
      ResolveVideoFill(UiVideoFillMode::kSolid, "#000000", "ambient", paint)
          .filter.effect.name.empty());
}

TEST(VideoFillTest, AnIneligibleOrUnknownStackDrawsSolid) {
  const penumbra::VideoFill fill = ResolveVideoFill(
      UiVideoFillMode::kAmbient, "#102030", "frost", PaintWithAFilter());
  EXPECT_EQ(fill.mode, VideoFillMode::kSolid);
  EXPECT_EQ(fill.filter, penumbra::VideoFilterStack{});
  EXPECT_EQ(fill.colour,
            (VideoColour{.red = 16, .green = 32, .blue = 48, .alpha = 255}));
}

TEST(VideoFillTest, ASolidFillCarriesNoStack) {
  const penumbra::VideoFill fill = ResolveVideoFill(
      UiVideoFillMode::kSolid, "#000000", "ambient", PaintWithAFilter());
  EXPECT_EQ(fill.filter, penumbra::VideoFilterStack{});
}

}
}
