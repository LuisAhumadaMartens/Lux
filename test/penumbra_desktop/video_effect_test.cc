#include "penumbra/desktop/video/video_effect.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/desktop/video/ambient_filter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/video_effect.h"

namespace penumbra::desktop {
namespace {

constexpr VideoColour kBackdrop{
    .red = 10, .green = 20, .blue = 30, .alpha = 255};

PixelSize Size(int32_t width, int32_t height) {
  return PixelSize{.width = width, .height = height};
}

VideoEffectDescription Ripple() {
  VideoEffectDescription description;
  description.name = "com.example.effect.ripple";
  description.blur_percent = 4.0F;
  description.passes.push_back({.spirv = {1, 2, 3, 4}, .msl = {}});
  description.parameters = {{.name = "strength", .default_value = 0.5F},
                            {.name = "scale", .default_value = 2.0F},
                            {.name = "phase", .default_value = 0.0F}};
  return description;
}

VideoEffect Requested(std::vector<VideoEffectParameter> parameters) {
  return VideoEffect{.name = "com.example.effect.ripple",
                     .parameters = std::move(parameters)};
}

TEST(VideoEffectNameTest, FollowsTheThemeGrammar) {
  EXPECT_TRUE(IsVideoEffectName("com.example.effect"));
  EXPECT_TRUE(IsVideoEffectName("cat.lux.effect.refraction_2"));
  EXPECT_TRUE(IsVideoEffectName("a.b.c.d.e.f.g.h"));
  EXPECT_FALSE(IsVideoEffectName("a.b.c.d.e.f.g.h.i"));
  EXPECT_FALSE(IsVideoEffectName("com.example"));
  EXPECT_FALSE(IsVideoEffectName("com_x.example.effect"));
  EXPECT_FALSE(IsVideoEffectName("Com.example.effect"));
  EXPECT_FALSE(IsVideoEffectName("com..effect"));
  EXPECT_FALSE(IsVideoEffectName("com.example.effect."));
  EXPECT_FALSE(IsVideoEffectName("com.example.1effect"));
  EXPECT_FALSE(IsVideoEffectName(""));
  EXPECT_TRUE(IsVideoEffectName("a.b." + std::string(124, 'c')));
  EXPECT_FALSE(IsVideoEffectName("a.b." + std::string(125, 'c')));
}

TEST(VideoEffectNameTest, ParameterNamesFollowTheThemeNameGrammar) {
  EXPECT_TRUE(IsVideoEffectParameterName("strength"));
  EXPECT_TRUE(IsVideoEffectParameterName("ring_2"));
  EXPECT_TRUE(IsVideoEffectParameterName(std::string(32, 'a')));
  EXPECT_FALSE(IsVideoEffectParameterName(std::string(33, 'a')));
  EXPECT_FALSE(IsVideoEffectParameterName(""));
  EXPECT_FALSE(IsVideoEffectParameterName("_ring"));
  EXPECT_FALSE(IsVideoEffectParameterName("2ring"));
  EXPECT_FALSE(IsVideoEffectParameterName("Ring"));
  EXPECT_FALSE(IsVideoEffectParameterName("ring.x"));
}

TEST(VideoEffectCheckTest, AcceptsADescriptionWithinTheBudget) {
  EXPECT_EQ(CheckVideoEffect(Ripple()), VideoEffectCheck::kUsable);
}

TEST(VideoEffectCheckTest, RefusesANameOutsideTheGrammar) {
  VideoEffectDescription description = Ripple();
  description.name = "ripple";
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kName);
}

TEST(VideoEffectCheckTest, RefusesMoreThanSixteenParameters) {
  VideoEffectDescription description = Ripple();
  description.parameters.clear();
  for (int index = 0; index < 16; ++index) {
    description.parameters.push_back(
        {.name = "p" + std::to_string(index), .default_value = 0.0F});
  }
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kUsable);
  description.parameters.push_back({.name = "extra", .default_value = 0.0F});
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kParameters);
}

TEST(VideoEffectCheckTest, RefusesRepeatedMisnamedAndNonFiniteParameters) {
  VideoEffectDescription repeated = Ripple();
  repeated.parameters.push_back({.name = "scale", .default_value = 1.0F});
  EXPECT_EQ(CheckVideoEffect(repeated), VideoEffectCheck::kParameters);

  VideoEffectDescription misnamed = Ripple();
  misnamed.parameters.front().name = "Strength";
  EXPECT_EQ(CheckVideoEffect(misnamed), VideoEffectCheck::kParameters);

  VideoEffectDescription infinite = Ripple();
  infinite.parameters.front().default_value =
      std::numeric_limits<float>::infinity();
  EXPECT_EQ(CheckVideoEffect(infinite), VideoEffectCheck::kParameters);
}

TEST(VideoEffectCheckTest, RefusesABlurOutsideTheAmbientRange) {
  VideoEffectDescription description = Ripple();
  description.blur_percent = 25.0F;
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kUsable);
  description.blur_percent = 25.5F;
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kBlur);
  description.blur_percent = -1.0F;
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kBlur);
  description.blur_percent = std::nanf("");
  EXPECT_EQ(CheckVideoEffect(description), VideoEffectCheck::kBlur);
}

TEST(VideoEffectCheckTest, RefusesAnyPassCountButOne) {
  VideoEffectDescription none = Ripple();
  none.passes.clear();
  EXPECT_EQ(CheckVideoEffect(none), VideoEffectCheck::kPasses);

  VideoEffectDescription two = Ripple();
  two.passes.push_back(two.passes.front());
  EXPECT_EQ(CheckVideoEffect(two), VideoEffectCheck::kPasses);

  VideoEffectDescription empty = Ripple();
  empty.passes.front() = {};
  EXPECT_EQ(CheckVideoEffect(empty), VideoEffectCheck::kPasses);
}

TEST(VideoEffectRegistryTest, ANameRegistersOnce) {
  VideoEffectRegistry registry;
  EXPECT_EQ(registry.Register(Ripple()), VideoEffectCheck::kUsable);
  EXPECT_EQ(registry.Register(Ripple()), VideoEffectCheck::kDuplicate);
  EXPECT_EQ(registry.size(), 1U);
  EXPECT_EQ(registry.Find("com.example.effect.ripple"), 0U);
  EXPECT_EQ(registry.Find("com.example.effect.other"), std::nullopt);
}

TEST(VideoEffectRegistryTest, ARefusedDescriptionIsNotRegistered) {
  VideoEffectRegistry registry;
  VideoEffectDescription two = Ripple();
  two.passes.push_back(two.passes.front());
  EXPECT_EQ(registry.Register(two), VideoEffectCheck::kPasses);
  EXPECT_EQ(registry.size(), 0U);
  EXPECT_FALSE(registry.Select(Requested({})).has_value());
}

TEST(VideoEffectRegistryTest, SelectsDefaultsThenThemeValuesInDeclaredOrder) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Ripple()), VideoEffectCheck::kUsable);
  const std::optional<VideoEffectSelection> defaults =
      registry.Select(Requested({}));
  ASSERT_TRUE(defaults.has_value());
  EXPECT_EQ(defaults->index, 0U);
  EXPECT_FLOAT_EQ(defaults->blur_percent, 4.0F);
  EXPECT_FLOAT_EQ(defaults->values.at(0), 0.5F);
  EXPECT_FLOAT_EQ(defaults->values.at(1), 2.0F);
  EXPECT_FLOAT_EQ(defaults->values.at(2), 0.0F);
  EXPECT_FLOAT_EQ(defaults->values.at(15), 0.0F);

  const std::optional<VideoEffectSelection> themed =
      registry.Select(Requested({{.name = "phase", .value = 0.25F},
                                 {.name = "strength", .value = 0.9F}}));
  ASSERT_TRUE(themed.has_value());
  EXPECT_FLOAT_EQ(themed->values.at(0), 0.9F);
  EXPECT_FLOAT_EQ(themed->values.at(1), 2.0F);
  EXPECT_FLOAT_EQ(themed->values.at(2), 0.25F);
}

TEST(VideoEffectRegistryTest, AnUndeclaredParameterSelectsNothing) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Ripple()), VideoEffectCheck::kUsable);
  EXPECT_FALSE(
      registry.Select(Requested({{.name = "tint_shift", .value = 0.1F}}))
          .has_value());
}

TEST(VideoEffectRegistryTest, AnUnnamedOrUnknownEffectSelectsNothing) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Ripple()), VideoEffectCheck::kUsable);
  EXPECT_FALSE(registry.Select(VideoEffect{}).has_value());
  EXPECT_FALSE(registry
                   .Select(VideoEffect{.name = "com.example.effect.other",
                                       .parameters = {}})
                   .has_value());
}

TEST(AmbientEffectPlanTest, RunsTheLeadingBlurThenOneEffectPass) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Ripple()), VideoEffectCheck::kUsable);
  const std::optional<VideoEffectSelection> selection =
      registry.Select(Requested({{.name = "scale", .value = 3.0F}}));
  ASSERT_TRUE(selection.has_value());
  const std::vector<AmbientFilterPass> passes =
      PlanAmbientEffect(*selection, Size(256, 144), Size(1920, 1080));
  VideoFilterStack blur;
  blur.blur_percent = 4.0F;
  const std::vector<AmbientFilterPass> built_in =
      PlanAmbientFilter(blur, kBackdrop, Size(256, 144), Size(1920, 1080));
  ASSERT_EQ(passes.size(), built_in.size());
  ASSERT_GT(passes.size(), 1U);
  ASSERT_LT(passes.size(), kAmbientMaxFilterPasses);
  for (size_t index = 0; index + 1 < passes.size(); ++index) {
    EXPECT_FALSE(passes[index].effect.has_value());
    EXPECT_EQ(passes[index].size, built_in[index].size);
    EXPECT_EQ(passes[index].uniforms.stage_values,
              built_in[index].uniforms.stage_values);
  }
  const AmbientFilterPass& last = passes.back();
  ASSERT_TRUE(last.effect.has_value());
  EXPECT_EQ(last.size, Size(256, 144));
  EXPECT_EQ(last.effect->index, 0U);
  EXPECT_FLOAT_EQ(last.effect->uniforms.extent.at(0), 256.0F);
  EXPECT_FLOAT_EQ(last.effect->uniforms.extent.at(1), 144.0F);
  EXPECT_FLOAT_EQ(last.effect->uniforms.extent.at(2), 1920.0F);
  EXPECT_FLOAT_EQ(last.effect->uniforms.extent.at(3), 1080.0F);
  EXPECT_FLOAT_EQ(last.effect->uniforms.parameters.at(0), 0.5F);
  EXPECT_FLOAT_EQ(last.effect->uniforms.parameters.at(1), 3.0F);
}

TEST(AmbientEffectPlanTest, AnEffectWithoutABlurIsASinglePass) {
  VideoEffectDescription description = Ripple();
  description.blur_percent = 0.0F;
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(description), VideoEffectCheck::kUsable);
  const std::optional<VideoEffectSelection> selection =
      registry.Select(Requested({}));
  ASSERT_TRUE(selection.has_value());
  const std::vector<AmbientFilterPass> passes =
      PlanAmbientEffect(*selection, Size(256, 144), Size(1920, 1080));
  ASSERT_EQ(passes.size(), 1U);
  EXPECT_TRUE(passes.front().effect.has_value());
  EXPECT_TRUE(
      PlanAmbientEffect(*selection, Size(0, 144), Size(0, 1080)).empty());
}

TEST(AmbientEffectPlanTest, TheUniformBlockIsTwentyNumbers) {
  static_assert(sizeof(AmbientEffectUniforms) == 20 * sizeof(float));
  SUCCEED();
}

}
}
