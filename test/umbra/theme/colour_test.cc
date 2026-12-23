#include "umbra/theme/colour.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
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

const base::JsonValue& Vectors() {
  static const base::JsonValue kVectors =
      Parse(manifest_testing::ReadText(LUX_COLOUR_VECTORS));
  return kVectors;
}

const base::JsonValue& Member(const base::JsonValue& value,
                              std::string_view key) {
  static const base::JsonValue kMissing;
  const base::JsonValue* found = value.Find(key);
  return found == nullptr ? kMissing : *found;
}

const std::vector<base::JsonValue>& Items(const base::JsonValue& value) {
  static const std::vector<base::JsonValue> kEmpty;
  const auto* array = std::get_if<base::JsonValue::Array>(&value.value);
  return array == nullptr ? kEmpty : *array;
}

double Number(const base::JsonValue& value) {
  const auto* number = std::get_if<base::JsonNumber>(&value.value);
  const std::optional<double> parsed =
      number == nullptr ? std::nullopt : number->AsDouble();
  EXPECT_TRUE(parsed.has_value());
  return parsed.value_or(0);
}

std::array<double, 3> Triplet(const base::JsonValue& value) {
  const std::vector<base::JsonValue>& items = Items(value);
  EXPECT_EQ(items.size(), 3U);
  std::array<double, 3> parts = {0, 0, 0};
  for (size_t index = 0; index < items.size() && index < parts.size();
       ++index) {
    parts.at(index) = Number(items.at(index));
  }
  return parts;
}

std::string Name(const base::JsonValue& value) {
  const auto* text = std::get_if<std::string>(&Member(value, "name").value);
  return text == nullptr ? std::string() : *text;
}

std::string_view PaletteKey(Palette palette) {
  switch (palette) {
    case Palette::kDisplayP3:
      return "display-p3";
    case Palette::kRec2020:
      return "rec2020";
    case Palette::kSrgb:
      break;
  }
  return "srgb";
}

Colour ReadVectorColour(const base::JsonValue& value) {
  const absl::StatusOr<Colour> colour = ReadColour(value);
  EXPECT_TRUE(colour.ok()) << colour.status();
  return colour.ok() ? *colour : Colour{};
}

TEST(ColourVectors, TheSharedFileHoldsEverySection) {
  EXPECT_GE(Items(Member(Vectors(), "colours")).size(), 19U);
  EXPECT_GE(Items(Member(Vectors(), "rounding")).size(), 3U);
  EXPECT_GE(Items(Member(Vectors(), "contrast")).size(), 4U);
}

TEST(ColourVectors, MappingMatchesEveryRecordedPalette) {
  for (const base::JsonValue& vector : Items(Member(Vectors(), "colours"))) {
    const Colour colour = ReadVectorColour(Member(vector, "colour"));
    const base::JsonValue& palettes = Member(vector, "palettes");
    for (const Palette palette : kPalettes) {
      SCOPED_TRACE(Name(vector) + " in " + std::string(PaletteName(palette)));
      const std::array<double, 3> expected =
          Triplet(Member(palettes, PaletteKey(palette)));
      const Rgba mapped = MapColour(colour, palette);
      ExpectNear(mapped, expected[0], expected[1], expected[2]);
      EXPECT_EQ(mapped.alpha, colour.alpha);
    }
  }
}

TEST(ColourVectors, RoundingTiesGoToTheEvenDigit) {
  for (const base::JsonValue& vector : Items(Member(Vectors(), "rounding"))) {
    const std::array<double, 3> input = Triplet(Member(vector, "input"));
    const std::array<double, 3> expected = Triplet(Member(vector, "output"));
    const Colour colour = {
        .space = ColourSpace::kSrgb, .components = input, .alpha = 1};
    const Rgba mapped = MapColour(colour, Palette::kSrgb);
    EXPECT_EQ(mapped.red, expected[0]);
    EXPECT_EQ(mapped.green, expected[1]);
    EXPECT_EQ(mapped.blue, expected[2]);
  }
}

TEST(ColourVectors, ContrastRatiosMatchInEveryPalette) {
  for (const base::JsonValue& vector : Items(Member(Vectors(), "contrast"))) {
    const Colour foreground = ReadVectorColour(Member(vector, "foreground"));
    const Colour background = ReadVectorColour(Member(vector, "background"));
    const double tolerance = Number(Member(vector, "tolerance"));
    const base::JsonValue& ratios = Member(vector, "ratios");
    for (const Palette palette : kPalettes) {
      SCOPED_TRACE(Name(vector) + " in " + std::string(PaletteName(palette)));
      const Rgba front =
          ToExtendedSrgb(MapColour(foreground, palette), palette);
      const Rgba back = ToExtendedSrgb(MapColour(background, palette), palette);
      EXPECT_NEAR(
          ContrastRatio(RelativeLuminance(front), RelativeLuminance(back)),
          Number(Member(ratios, PaletteKey(palette))), tolerance);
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
