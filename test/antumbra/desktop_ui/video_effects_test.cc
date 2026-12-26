#include "lux/desktop_ui/video_effects.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "lux/desktop_ui/desktop_window.h"
#include "penumbra/desktop/video/ambient_filter.h"
#include "penumbra/interface/port_types.h"

namespace lux::desktop_ui {
namespace {

constexpr std::array<std::uint8_t, 4> kMsl = {1, 2, 3, 4};
constexpr std::array<std::uint8_t, 3> kSpirv = {5, 6, 7};

VideoEffect Refraction() {
  return VideoEffect{.name = "cat.lux.effect.refraction",
                     .parameters = {{.name = "strength", .value = 0.4F},
                                    {.name = "edge_scale", .value = 2.0F}},
                     .blur = true,
                     .passes = 1,
                     .spirv = kSpirv,
                     .msl = kMsl};
}

TEST(VideoEffectTest, AcceptsAWellFormedEffect) {
  EXPECT_EQ(CheckVideoEffect(Refraction()), VideoEffectStatus::kRegistered);
  VideoEffect metal_only = Refraction();
  metal_only.spirv = {};
  metal_only.parameters.clear();
  EXPECT_EQ(CheckVideoEffect(metal_only), VideoEffectStatus::kRegistered);
}

TEST(VideoEffectTest, TheNameFollowsTheThemeFormat) {
  for (const char* name :
       {"", "refraction", "cat.lux", "Cat.lux.effect", "cat.lux.Effect",
        "cat.lux.effect.", "cat..effect", "cat_x.lux.effect", "cat.lux.9",
        "cat.lux.effect one", "a.b.c.d.e.f.g.h.i"}) {
    VideoEffect effect = Refraction();
    effect.name = name;
    EXPECT_EQ(CheckVideoEffect(effect), VideoEffectStatus::kInvalidName)
        << name;
  }
  for (const char* name :
       {"cat.lux.effect", "c4t.lux.effect_2", "a.b.c.d.e.f.g.h"}) {
    VideoEffect effect = Refraction();
    effect.name = name;
    EXPECT_EQ(CheckVideoEffect(effect), VideoEffectStatus::kRegistered) << name;
  }
  VideoEffect long_name = Refraction();
  long_name.name = "cat.lux." + std::string(kMaxVideoEffectNameLength, 'a');
  EXPECT_EQ(CheckVideoEffect(long_name), VideoEffectStatus::kInvalidName);
}

TEST(VideoEffectTest, ParametersAreSixteenUniqueFiniteNumbersAtMost) {
  VideoEffect full = Refraction();
  full.parameters.clear();
  for (std::size_t index = 0; index < penumbra::kMaxVideoFilterEffectParameters;
       ++index) {
    full.parameters.push_back(
        {.name = "p" + std::to_string(index), .value = 0.0F});
  }
  EXPECT_EQ(CheckVideoEffect(full), VideoEffectStatus::kRegistered);
  full.parameters.push_back({.name = "one_more", .value = 0.0F});
  EXPECT_EQ(CheckVideoEffect(full), VideoEffectStatus::kInvalidParameters);

  VideoEffect repeated = Refraction();
  repeated.parameters.push_back({.name = "strength", .value = 1.0F});
  EXPECT_EQ(CheckVideoEffect(repeated), VideoEffectStatus::kInvalidParameters);

  for (const char* name : {"", "Strength", "9lives", "edge-scale", "a b"}) {
    VideoEffect effect = Refraction();
    effect.parameters.front().name = name;
    EXPECT_EQ(CheckVideoEffect(effect), VideoEffectStatus::kInvalidParameters)
        << name;
  }
  VideoEffect long_name = Refraction();
  long_name.parameters.front().name =
      std::string(kMaxVideoEffectParameterNameLength + 1, 'a');
  EXPECT_EQ(CheckVideoEffect(long_name), VideoEffectStatus::kInvalidParameters);

  VideoEffect infinite = Refraction();
  infinite.parameters.front().value = std::numeric_limits<float>::infinity();
  EXPECT_EQ(CheckVideoEffect(infinite), VideoEffectStatus::kInvalidParameters);
}

TEST(VideoEffectTest, AnEffectAskingForAnotherPassCountIsRefused) {
  for (const std::uint32_t passes : {0U, 2U, 3U}) {
    VideoEffect effect = Refraction();
    effect.passes = passes;
    EXPECT_EQ(CheckVideoEffect(effect), VideoEffectStatus::kUnsupportedPasses)
        << passes;
  }
}

TEST(VideoEffectTest, AnEffectNeedsShaderCode) {
  VideoEffect effect = Refraction();
  effect.spirv = {};
  effect.msl = {};
  EXPECT_EQ(CheckVideoEffect(effect), VideoEffectStatus::kMissingShader);
}

TEST(VideoEffectRegistryTest, KeepsACopyOfARegisteredEffect) {
  VideoEffectRegistry registry;
  std::vector<std::uint8_t> msl = {9, 8, 7};
  VideoEffect effect = Refraction();
  effect.msl = msl;
  ASSERT_EQ(registry.Register(effect), VideoEffectStatus::kRegistered);
  msl.assign(3, 0);
  ASSERT_EQ(registry.Effects().size(), 1U);
  const penumbra::desktop::AmbientEffect& stored = *registry.Effects().front();
  EXPECT_EQ(stored.name, "cat.lux.effect.refraction");
  EXPECT_TRUE(stored.blur);
  EXPECT_EQ(stored.msl, (std::vector<std::uint8_t>{9, 8, 7}));
  EXPECT_EQ(stored.spirv, (std::vector<std::uint8_t>{5, 6, 7}));
  ASSERT_EQ(stored.parameters.size(), 2U);
  EXPECT_EQ(stored.parameters.at(0).name, "strength");
  EXPECT_FLOAT_EQ(stored.parameters.at(0).value, 0.4F);
  EXPECT_EQ(stored.parameters.at(1).name, "edge_scale");
}

TEST(VideoEffectRegistryTest, ALaterRegistrationReplacesTheNameOnly) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Refraction()), VideoEffectStatus::kRegistered);
  VideoEffect other = Refraction();
  other.name = "cat.lux.effect.glow";
  ASSERT_EQ(registry.Register(other), VideoEffectStatus::kRegistered);
  const auto first = registry.Effects().front();

  VideoEffect replacement = Refraction();
  replacement.blur = false;
  ASSERT_EQ(registry.Register(replacement), VideoEffectStatus::kRegistered);
  ASSERT_EQ(registry.Effects().size(), 2U);
  const auto found = penumbra::desktop::FindAmbientEffect(
      registry.Effects(), "cat.lux.effect.refraction");
  ASSERT_NE(found, nullptr);
  EXPECT_NE(found, first);
  EXPECT_FALSE(found->blur);
  EXPECT_NE(penumbra::desktop::FindAmbientEffect(registry.Effects(),
                                                 "cat.lux.effect.glow"),
            nullptr);
}

TEST(VideoEffectRegistryTest, ARefusedEffectLeavesTheRegistryAsItWas) {
  VideoEffectRegistry registry;
  ASSERT_EQ(registry.Register(Refraction()), VideoEffectStatus::kRegistered);
  const auto kept = registry.Effects().front();
  VideoEffect two_passes = Refraction();
  two_passes.passes = 2;
  EXPECT_EQ(registry.Register(two_passes),
            VideoEffectStatus::kUnsupportedPasses);
  ASSERT_EQ(registry.Effects().size(), 1U);
  EXPECT_EQ(registry.Effects().front(), kept);

  VideoEffectRegistry empty;
  EXPECT_EQ(empty.Register(two_passes), VideoEffectStatus::kUnsupportedPasses);
  EXPECT_TRUE(empty.Effects().empty());
}

}
}
