#include "umbra/theme/colour.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

using Vector = std::array<double, 3>;
using Matrix = std::array<Vector, 3>;

constexpr double kJustNoticeableDifference = 0.02;
constexpr double kEpsilon = 0.0001;
constexpr double kBoundaryTolerance = 0.000075;
constexpr double kRec2020Exponent = 2.4;

constexpr Matrix kSrgbToXyz = {{
    {506752.0 / 1228815.0, 87881.0 / 245763.0, 12673.0 / 70218.0},
    {87098.0 / 409605.0, 175762.0 / 245763.0, 12673.0 / 175545.0},
    {7918.0 / 409605.0, 87881.0 / 737289.0, 1001167.0 / 1053270.0},
}};
constexpr Matrix kP3ToXyz = {{
    {608311.0 / 1250200.0, 189793.0 / 714400.0, 198249.0 / 1000160.0},
    {35783.0 / 156275.0, 247089.0 / 357200.0, 198249.0 / 2500400.0},
    {0.0, 32229.0 / 714400.0, 5220557.0 / 5000800.0},
}};
constexpr Matrix kRec2020ToXyz = {{
    {63426534.0 / 99577255.0, 20160776.0 / 139408157.0,
     47086771.0 / 278816314.0},
    {26158966.0 / 99577255.0, 472592308.0 / 697040785.0,
     8267143.0 / 139408157.0},
    {0.0, 19567812.0 / 697040785.0, 295819943.0 / 278816314.0},
}};
constexpr Matrix kXyzToSrgb = {{
    {12831.0 / 3959.0, -329.0 / 214.0, -1974.0 / 3959.0},
    {-851781.0 / 878810.0, 1648619.0 / 878810.0, 36519.0 / 878810.0},
    {705.0 / 12673.0, -2585.0 / 12673.0, 705.0 / 667.0},
}};
constexpr Matrix kXyzToP3 = {{
    {446124.0 / 178915.0, -333277.0 / 357830.0, -72051.0 / 178915.0},
    {-14852.0 / 17905.0, 63121.0 / 35810.0, 423.0 / 17905.0},
    {11844.0 / 330415.0, -50337.0 / 660830.0, 316169.0 / 330415.0},
}};
constexpr Matrix kXyzToRec2020 = {{
    {30757411.0 / 17917100.0, -6372589.0 / 17917100.0, -4539589.0 / 17917100.0},
    {-19765991.0 / 29648200.0, 47925759.0 / 29648200.0, 467509.0 / 29648200.0},
    {792561.0 / 44930125.0, -1921689.0 / 44930125.0, 42328811.0 / 44930125.0},
}};
constexpr Matrix kXyzToLms = {{
    {0.8190224379967030, 0.3619062600528904, -0.1288737815209879},
    {0.0329836539323885, 0.9292868615863434, 0.0361446663506424},
    {0.0481771893596242, 0.2642395317527308, 0.6335478284694309},
}};
constexpr Matrix kLmsToOklab = {{
    {0.2104542683093140, 0.7936177747023054, -0.0040720430116193},
    {1.9779985324311684, -2.4285922420485799, 0.4505937096174110},
    {0.0259040424655478, 0.7827717124575296, -0.8086757549230774},
}};
constexpr Matrix kOklabToLms = {{
    {1.0, 0.3963377773761749, 0.2158037573099136},
    {1.0, -0.1055613458156586, -0.0638541728258133},
    {1.0, -0.0894841775298119, -1.2914855480194092},
}};
constexpr Matrix kLmsToXyz = {{
    {1.2268798758459243, -0.5578149944602171, 0.2813910456659647},
    {-0.0405757452148008, 1.1122868032803170, -0.0717110580655164},
    {-0.0763729366746601, -0.4214933324022432, 1.5869240198367816},
}};

double Dot(const Vector& first, const Vector& second) {
  return (first[0] * second[0]) + (first[1] * second[1]) +
         (first[2] * second[2]);
}

Vector Multiply(const Matrix& matrix, const Vector& vector) {
  return {Dot(matrix[0], vector), Dot(matrix[1], vector),
          Dot(matrix[2], vector)};
}

double SrgbDecode(double value) {
  const double magnitude = std::fabs(value);
  if (magnitude <= 0.04045) {
    return value / 12.92;
  }
  return std::copysign(std::pow((magnitude + 0.055) / 1.055, 2.4), value);
}

double SrgbEncode(double value) {
  const double magnitude = std::fabs(value);
  if (magnitude <= 0.0031308) {
    return value * 12.92;
  }
  return std::copysign((1.055 * std::pow(magnitude, 1 / 2.4)) - 0.055, value);
}

double Decode(Palette palette, double value) {
  if (palette == Palette::kRec2020) {
    return std::copysign(std::pow(std::fabs(value), kRec2020Exponent), value);
  }
  return SrgbDecode(value);
}

double Encode(Palette palette, double value) {
  if (palette == Palette::kRec2020) {
    return std::copysign(std::pow(std::fabs(value), 1 / kRec2020Exponent),
                         value);
  }
  return SrgbEncode(value);
}

const Matrix& ToXyzMatrix(Palette palette) {
  switch (palette) {
    case Palette::kDisplayP3:
      return kP3ToXyz;
    case Palette::kRec2020:
      return kRec2020ToXyz;
    case Palette::kSrgb:
      break;
  }
  return kSrgbToXyz;
}

const Matrix& FromXyzMatrix(Palette palette) {
  switch (palette) {
    case Palette::kDisplayP3:
      return kXyzToP3;
    case Palette::kRec2020:
      return kXyzToRec2020;
    case Palette::kSrgb:
      break;
  }
  return kXyzToSrgb;
}

Vector PaletteToXyz(Palette palette, const Vector& encoded) {
  return Multiply(ToXyzMatrix(palette),
                  {Decode(palette, encoded[0]), Decode(palette, encoded[1]),
                   Decode(palette, encoded[2])});
}

Vector XyzToPalette(const Vector& xyz, Palette palette) {
  const Vector linear = Multiply(FromXyzMatrix(palette), xyz);
  return {Encode(palette, linear[0]), Encode(palette, linear[1]),
          Encode(palette, linear[2])};
}

Vector OklchToXyz(double lightness, double chroma, double hue_radians) {
  const Vector lms =
      Multiply(kOklabToLms, {lightness, chroma * std::cos(hue_radians),
                             chroma * std::sin(hue_radians)});
  return Multiply(kLmsToXyz,
                  {lms[0] * lms[0] * lms[0], lms[1] * lms[1] * lms[1],
                   lms[2] * lms[2] * lms[2]});
}

Vector XyzToOklch(const Vector& xyz) {
  const Vector lms = Multiply(kXyzToLms, xyz);
  const Vector lab = Multiply(
      kLmsToOklab, {std::cbrt(lms[0]), std::cbrt(lms[1]), std::cbrt(lms[2])});
  return {lab[0], std::hypot(lab[1], lab[2]), std::atan2(lab[2], lab[1])};
}

double DeltaEok(const Vector& first, const Vector& second) {
  const auto lab = [](const Vector& xyz) {
    const Vector oklch = XyzToOklch(xyz);
    return Vector{oklch[0], oklch[1] * std::cos(oklch[2]),
                  oklch[1] * std::sin(oklch[2])};
  };
  const Vector a = lab(first);
  const Vector b = lab(second);
  return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

bool InGamut(const Vector& rgb) {
  return std::ranges::all_of(rgb, [](double part) {
    return part >= -kBoundaryTolerance && part <= 1 + kBoundaryTolerance;
  });
}

Vector Clip(const Vector& rgb) {
  return {std::clamp(rgb[0], 0.0, 1.0), std::clamp(rgb[1], 0.0, 1.0),
          std::clamp(rgb[2], 0.0, 1.0)};
}

Vector GamutMap(const Vector& xyz, Palette destination) {
  const Vector oklch = XyzToOklch(xyz);
  if (oklch[0] >= 1) {
    return {1, 1, 1};
  }
  if (oklch[0] <= 0) {
    return {0, 0, 0};
  }
  const Vector rgb = XyzToPalette(xyz, destination);
  if (InGamut(rgb)) {
    return Clip(rgb);
  }
  Vector clipped = Clip(rgb);
  if (DeltaEok(PaletteToXyz(destination, clipped), xyz) <
      kJustNoticeableDifference) {
    return clipped;
  }
  double minimum = 0;
  double maximum = oklch[1];
  bool minimum_in_gamut = true;
  while (maximum - minimum > kEpsilon) {
    const double middle = (minimum + maximum) / 2;
    const Vector current = OklchToXyz(oklch[0], middle, oklch[2]);
    const Vector candidate = XyzToPalette(current, destination);
    if (minimum_in_gamut && InGamut(candidate)) {
      minimum = middle;
      continue;
    }
    clipped = Clip(candidate);
    const double error = DeltaEok(PaletteToXyz(destination, clipped), current);
    if (error < kJustNoticeableDifference) {
      if (kJustNoticeableDifference - error < kEpsilon) {
        return clipped;
      }
      minimum_in_gamut = false;
      minimum = middle;
    } else {
      maximum = middle;
    }
  }
  return clipped;
}

double RoundFiveDecimals(double value) {
  constexpr double kScale = 100000.0;
  return (std::nearbyint(std::clamp(value, 0.0, 1.0) * kScale) / kScale) + 0.0;
}

Vector ToXyz(const Colour& colour) {
  switch (colour.space) {
    case ColourSpace::kSrgb:
      return PaletteToXyz(Palette::kSrgb, colour.components);
    case ColourSpace::kDisplayP3:
      return PaletteToXyz(Palette::kDisplayP3, colour.components);
    case ColourSpace::kOklch:
      break;
  }
  return OklchToXyz(colour.components[0], colour.components[1],
                    (colour.components[2] * std::numbers::pi) / 180);
}

bool IsHexDigits(std::string_view text) {
  return std::ranges::all_of(text, [](char value) {
    return std::isxdigit(static_cast<unsigned char>(value)) != 0;
  });
}

double HexValue(char digit) {
  if (digit >= '0' && digit <= '9') {
    return digit - '0';
  }
  return std::tolower(static_cast<unsigned char>(digit)) - 'a' + 10;
}

double Channel(std::string_view digits, size_t channel, bool short_form) {
  if (short_form) {
    const double value = HexValue(digits.at(channel));
    return ((value * 16) + value) / 255;
  }
  return ((HexValue(digits.at(channel * 2)) * 16) +
          HexValue(digits.at((channel * 2) + 1))) /
         255;
}

absl::StatusOr<Colour> ReadHex(std::string_view text) {
  const std::string_view digits = text.substr(1);
  if (text.front() != '#' || !IsHexDigits(digits) ||
      (digits.size() != 3 && digits.size() != 4 && digits.size() != 6 &&
       digits.size() != 8)) {
    return absl::InvalidArgumentError(
        "a hexadecimal colour has three, four, six or eight digits");
  }
  const bool short_form = digits.size() <= 4;
  const bool has_alpha = digits.size() == 4 || digits.size() == 8;
  Colour colour;
  colour.space = ColourSpace::kSrgb;
  colour.components = {Channel(digits, 0, short_form),
                       Channel(digits, 1, short_form),
                       Channel(digits, 2, short_form)};
  colour.alpha = has_alpha ? Channel(digits, 3, short_form) : 1.0;
  return colour;
}

absl::Status CheckRanges(const Colour& colour) {
  const bool polar = colour.space == ColourSpace::kOklch;
  for (size_t index = 0; index < colour.components.size(); ++index) {
    const double number = colour.components.at(index);
    const bool hue = polar && index == 2;
    const double upper = hue ? 360 : 1;
    if (number < 0 || number > upper || (hue && number >= upper)) {
      return absl::InvalidArgumentError(
          polar ? "OKLCH lightness and chroma are from 0 to 1 and hue is "
                  "from 0 up to 360 degrees"
                : "RGB components are from 0 to 1");
    }
  }
  return absl::OkStatus();
}

std::optional<ColourSpace> SpaceNamed(std::string_view name) {
  if (name == "oklch") {
    return ColourSpace::kOklch;
  }
  if (name == "srgb") {
    return ColourSpace::kSrgb;
  }
  if (name == "display-p3") {
    return ColourSpace::kDisplayP3;
  }
  return std::nullopt;
}

absl::StatusOr<Colour> ReadObject(const base::JsonValue::Object& object) {
  const base::JsonValue::Array* components =
      AsArray(Member(object, "components"));
  const std::string* name = AsString(Member(object, "colorSpace"));
  if (components == nullptr || name == nullptr || components->size() != 3) {
    return absl::InvalidArgumentError(
        "a colour is a colour object with three components or a "
        "hexadecimal string");
  }
  const std::optional<ColourSpace> space = SpaceNamed(*name);
  if (!space.has_value()) {
    return absl::InvalidArgumentError(
        absl::StrCat("the colour space ", *name, " is not supported"));
  }
  Colour colour;
  colour.space = *space;
  for (size_t index = 0; index < colour.components.size(); ++index) {
    const std::optional<double> number = AsNumber(&(*components)[index]);
    if (!number.has_value() || !std::isfinite(*number)) {
      return absl::InvalidArgumentError(
          "a colour component is a finite number");
    }
    colour.components.at(index) = *number;
  }
  if (absl::Status ranges = CheckRanges(colour); !ranges.ok()) {
    return ranges;
  }
  if (const base::JsonValue* alpha = Member(object, "alpha")) {
    const std::optional<double> number = AsNumber(alpha);
    if (!number.has_value() || *number < 0 || *number > 1) {
      return absl::InvalidArgumentError("alpha is from 0 to 1");
    }
    colour.alpha = *number;
  }
  return colour;
}

}

std::string_view PaletteName(Palette palette) {
  switch (palette) {
    case Palette::kDisplayP3:
      return "Display P3";
    case Palette::kRec2020:
      return "Rec. 2020";
    case Palette::kSrgb:
      break;
  }
  return "sRGB";
}

absl::StatusOr<Colour> ReadColour(const base::JsonValue& value) {
  if (const std::string* text = AsString(&value)) {
    if (text->size() < 2) {
      return absl::InvalidArgumentError(
          "a hexadecimal colour has three, four, six or eight digits");
    }
    return ReadHex(*text);
  }
  if (const base::JsonValue::Object* object = AsObject(&value)) {
    return ReadObject(*object);
  }
  return absl::InvalidArgumentError(
      "a colour is a colour object with three components or a hexadecimal "
      "string");
}

Rgba MapColour(const Colour& colour, Palette palette) {
  Rgba result;
  result.alpha = colour.alpha;
  Vector rgb{};
  if (colour.space == ColourSpace::kOklch &&
      (colour.components[0] <= 0 || colour.components[0] >= 1)) {
    const double level = colour.components[0] >= 1 ? 1 : 0;
    rgb = {level, level, level};
  } else if ((colour.space == ColourSpace::kSrgb &&
              palette == Palette::kSrgb) ||
             (colour.space == ColourSpace::kDisplayP3 &&
              palette == Palette::kDisplayP3)) {
    rgb = colour.components;
  } else {
    rgb = GamutMap(ToXyz(colour), palette);
  }
  result.red = RoundFiveDecimals(rgb[0]);
  result.green = RoundFiveDecimals(rgb[1]);
  result.blue = RoundFiveDecimals(rgb[2]);
  return result;
}

Rgba ToExtendedSrgb(const Rgba& colour, Palette palette) {
  if (palette == Palette::kSrgb) {
    return colour;
  }
  const Vector srgb = XyzToPalette(
      PaletteToXyz(palette, {colour.red, colour.green, colour.blue}),
      Palette::kSrgb);
  return Rgba{
      .red = srgb[0], .green = srgb[1], .blue = srgb[2], .alpha = colour.alpha};
}

double RelativeLuminance(const Rgba& extended_srgb) {
  return (0.2126 * SrgbDecode(extended_srgb.red)) +
         (0.7152 * SrgbDecode(extended_srgb.green)) +
         (0.0722 * SrgbDecode(extended_srgb.blue));
}

double ContrastRatio(double first_luminance, double second_luminance) {
  const double lighter = std::max(first_luminance, second_luminance);
  const double darker = std::min(first_luminance, second_luminance);
  return (lighter + 0.05) / (darker + 0.05);
}

Colour MixOklch(const Colour& from, const Colour& to, double amount) {
  const Vector first = XyzToOklch(ToXyz(from));
  const Vector second = XyzToOklch(ToXyz(to));
  constexpr double kAchromatic = 0.0004;
  double first_hue = first[2];
  double second_hue = second[2];
  if (first[1] < kAchromatic) {
    first_hue = second_hue;
  } else if (second[1] < kAchromatic) {
    second_hue = first_hue;
  }
  double delta = second_hue - first_hue;
  while (delta > std::numbers::pi) {
    delta -= 2 * std::numbers::pi;
  }
  while (delta < -std::numbers::pi) {
    delta += 2 * std::numbers::pi;
  }
  const double hue = first_hue + (delta * amount);
  return Colour{.space = ColourSpace::kOklch,
                .components = {first[0] + ((second[0] - first[0]) * amount),
                               first[1] + ((second[1] - first[1]) * amount),
                               (hue * 180) / std::numbers::pi},
                .alpha = from.alpha + ((to.alpha - from.alpha) * amount)};
}

double DeltaEok(const Rgba& first, const Rgba& second, Palette palette) {
  return DeltaEok(
      PaletteToXyz(palette, {first.red, first.green, first.blue}),
      PaletteToXyz(palette, {second.red, second.green, second.blue}));
}

}
