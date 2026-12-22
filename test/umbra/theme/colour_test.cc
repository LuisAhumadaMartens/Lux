#include "umbra/theme/colour.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

using manifest_testing::Parse;

constexpr double kRoundingTolerance = 1.5e-5;

Colour Read(std::string_view json) {
  const base::JsonValue value = Parse(json);
  const absl::StatusOr<Colour> colour = ReadColour(value);
  EXPECT_TRUE(colour.ok()) << json << ": " << colour.status();
  return colour.ok() ? *colour : Colour{};
}

std::string ReadError(std::string_view json) {
  const base::JsonValue value = Parse(json);
  const absl::StatusOr<Colour> colour = ReadColour(value);
  return colour.ok() ? std::string() : std::string(colour.status().message());
}

std::string Oklch(double lightness, double chroma, double hue) {
  return R"({"colorSpace":"oklch","components":[)" + std::to_string(lightness) +
         "," + std::to_string(chroma) + "," + std::to_string(hue) + "]}";
}

void ExpectNear(const Rgba& actual, double red, double green, double blue) {
  EXPECT_NEAR(actual.red, red, kRoundingTolerance);
  EXPECT_NEAR(actual.green, green, kRoundingTolerance);
  EXPECT_NEAR(actual.blue, blue, kRoundingTolerance);
}

struct Reference {
  std::string colour;
  std::array<std::array<double, 3>, 3> palettes;
};

std::vector<Reference> References() {
  return {
      Reference{.colour = Oklch(0.76, 0.27, 220),
                .palettes = {{{0.0, 0.77866, 0.96534},
                              {0.0, 0.779, 1.0},
                              {0.38101, 0.78197, 1.0}}}},
      Reference{.colour = Oklch(0.7, 0.4, 150),
                .palettes = {{{0.0, 0.76068, 0.28082},
                              {0.0, 0.78248, 0.19445},
                              {0.17226, 0.80489, 0.0}}}},
      Reference{.colour = Oklch(0.5, 0.1, 200),
                .palettes = {{{0.0, 0.45304, 0.47687},
                              {0.12343, 0.4451, 0.47097},
                              {0.29325, 0.46598, 0.49837}}}},
      Reference{.colour = Oklch(0.9, 0.3, 30),
                .palettes = {{{1.0, 0.80069, 0.75637},
                              {1.0, 0.79518, 0.74114},
                              {1.0, 0.7904, 0.70337}}}},
      Reference{.colour = Oklch(0.3, 0.35, 300),
                .palettes = {{{0.24993, 0.0, 0.47239},
                              {0.2252, 0.0, 0.46241},
                              {0.26259, 0.0, 0.5106}}}},
      Reference{.colour = Oklch(0.6, 0.15, 45),
                .palettes = {{{0.7784, 0.36528, 0.14895},
                              {0.72642, 0.38861, 0.20687},
                              {0.67784, 0.44136, 0.25122}}}},
      Reference{.colour = Oklch(0.55, 0.02, 260),
                .palettes = {{{0.41894, 0.44708, 0.49249},
                              {0.42411, 0.44619, 0.48823},
                              {0.4615, 0.47466, 0.51431}}}},
      Reference{.colour = Oklch(0.95, 0.05, 100),
                .palettes = {{{0.96418, 0.94105, 0.79172},
                              {0.96013, 0.94183, 0.80708},
                              {0.95255, 0.94422, 0.81943}}}},
      Reference{.colour = Oklch(0.35, 0.3, 20),
                .palettes = {{{0.47199, 0.0, 0.07425},
                              {0.44897, 0.0, 0.06851},
                              {0.44453, 0.0, 0.06711}}}},
      Reference{.colour = R"({"colorSpace":"display-p3","components":[1,0,0]})",
                .palettes = {{{1.0, 0.04457, 0.04593},
                              {1.0, 0.0, 0.0},
                              {0.88892, 0.27657, 0.0}}}},
      Reference{
          .colour = R"({"colorSpace":"display-p3","components":[0.2,0.8,0.4]})",
          .palettes = {{{0.0, 0.80323, 0.37958},
                        {0.2, 0.8, 0.4},
                        {0.45513, 0.79226, 0.44245}}}},
      Reference{
          .colour = R"({"colorSpace":"srgb","components":[0.28235,0.5,0.9]})",
          .palettes = {{{0.28235, 0.5, 0.9},
                        {0.33414, 0.49461, 0.87222},
                        {0.44758, 0.52216, 0.87465}}}},
  };
}

TEST(ColourMapping, MatchesTheCssColor4ReferenceAlgorithm) {
  for (const Reference& reference : References()) {
    const Colour colour = Read(reference.colour);
    for (const Palette palette : kPalettes) {
      const auto index = static_cast<size_t>(palette);
      const std::array<double, 3>& expected = reference.palettes.at(index);
      SCOPED_TRACE(reference.colour + " in " +
                   std::string(PaletteName(palette)));
      ExpectNear(MapColour(colour, palette), expected[0], expected[1],
                 expected[2]);
    }
  }
}

TEST(ColourMapping, LightnessEndpointsGiveBlackAndWhiteWhateverTheChroma) {
  for (const Palette palette : kPalettes) {
    ExpectNear(MapColour(Read(Oklch(0, 0.3, 100)), palette), 0, 0, 0);
    ExpectNear(MapColour(Read(Oklch(1, 0.3, 100)), palette), 1, 1, 1);
  }
}

TEST(ColourMapping, KeepsInGamutComponentsAndAlpha) {
  const Colour colour =
      Read(R"({"colorSpace":"srgb","components":[0.25,0.5,0.75],"alpha":0.4})");
  const Rgba mapped = MapColour(colour, Palette::kSrgb);
  EXPECT_EQ(mapped.red, 0.25);
  EXPECT_EQ(mapped.green, 0.5);
  EXPECT_EQ(mapped.blue, 0.75);
  EXPECT_EQ(mapped.alpha, 0.4);
  EXPECT_EQ(MapColour(colour, Palette::kRec2020).alpha, 0.4);
}

TEST(ColourMapping, RoundsToFiveDecimalsWithTiesToEven) {
  const Colour colour =
      Read(R"({"colorSpace":"srgb","components":[0.015625,0.046875,0.5]})");
  const Rgba mapped = MapColour(colour, Palette::kSrgb);
  EXPECT_EQ(mapped.red, 0.01562);
  EXPECT_EQ(mapped.green, 0.04688);
  EXPECT_EQ(mapped.blue, 0.5);
}

TEST(ColourMapping, ReadsHexadecimalInEveryForm) {
  ExpectNear(MapColour(Read(R"("#ff8000")"), Palette::kSrgb), 1, 128.0 / 255,
             0);
  ExpectNear(MapColour(Read(R"("#f80")"), Palette::kSrgb), 1, 136.0 / 255, 0);
  const Rgba translucent = MapColour(Read(R"("#00000080")"), Palette::kSrgb);
  EXPECT_NEAR(translucent.alpha, 128.0 / 255, 1e-12);
  const Rgba short_alpha = MapColour(Read(R"("#0008")"), Palette::kSrgb);
  EXPECT_NEAR(short_alpha.alpha, 136.0 / 255, 1e-12);
}

TEST(ColourMapping, RejectsValuesOutsideTheDocumentedRanges) {
  EXPECT_NE(ReadError(R"({"colorSpace":"srgb","components":[1.1,0,0]})"), "");
  EXPECT_NE(ReadError(R"({"colorSpace":"srgb","components":[-0.1,0,0]})"), "");
  EXPECT_NE(ReadError(Oklch(1.1, 0.1, 10)), "");
  EXPECT_NE(ReadError(Oklch(0.5, 1.1, 10)), "");
  EXPECT_NE(ReadError(Oklch(0.5, 0.1, 360)), "");
  EXPECT_NE(ReadError(Oklch(0.5, 0.1, -1)), "");
  EXPECT_NE(
      ReadError(R"({"colorSpace":"srgb","components":[0,0,0],"alpha":2})"), "");
  EXPECT_NE(ReadError(R"({"colorSpace":"rec2020","components":[0,0,0]})"), "");
  EXPECT_NE(ReadError(R"({"colorSpace":"srgb","components":[0,0]})"), "");
  EXPECT_NE(ReadError(R"("#12")"), "");
  EXPECT_NE(ReadError(R"("#12345")"), "");
  EXPECT_NE(ReadError(R"("#gggggg")"), "");
  EXPECT_NE(ReadError(R"("red")"), "");
  EXPECT_NE(ReadError("7"), "");
}

TEST(ColourContrast, ReproducesTheAdrVectorInAllThreePalettes) {
  const Colour foreground = Read(Oklch(0.76, 0.27, 220));
  const Colour background = Read(R"("#484848")");
  const std::array<double, 3> expected = {4.556, 4.554, 4.451};
  for (const Palette palette : kPalettes) {
    const Rgba front = ToExtendedSrgb(MapColour(foreground, palette), palette);
    const Rgba back = ToExtendedSrgb(MapColour(background, palette), palette);
    const double ratio =
        ContrastRatio(RelativeLuminance(front), RelativeLuminance(back));
    EXPECT_NEAR(ratio, expected.at(static_cast<size_t>(palette)), 0.0006)
        << PaletteName(palette);
  }
  ExpectNear(MapColour(foreground, Palette::kRec2020), 0.38101, 0.78197, 1);
}

TEST(ColourContrast, WhiteOnBlackIsTwentyOneToOne) {
  const Rgba white = {.red = 1, .green = 1, .blue = 1, .alpha = 1};
  const Rgba black = {.red = 0, .green = 0, .blue = 0, .alpha = 1};
  for (const Palette palette : kPalettes) {
    EXPECT_NEAR(
        ContrastRatio(RelativeLuminance(ToExtendedSrgb(white, palette)),
                      RelativeLuminance(ToExtendedSrgb(black, palette))),
        21.0, 1e-3);
  }
}

}
}
