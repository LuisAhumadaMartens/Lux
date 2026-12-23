#ifndef UMBRA_THEME_COLOUR_H_
#define UMBRA_THEME_COLOUR_H_

#include <array>
#include <string_view>

#include "absl/status/statusor.h"
#include "umbra/base/json.h"

namespace umbra::theme {

enum class Palette { kSrgb, kDisplayP3, kRec2020 };

inline constexpr std::array<Palette, 3> kPalettes = {
    Palette::kSrgb, Palette::kDisplayP3, Palette::kRec2020};

[[nodiscard]] std::string_view PaletteName(Palette palette);

enum class ColourSpace { kSrgb, kDisplayP3, kOklch };

struct Colour {
  ColourSpace space = ColourSpace::kSrgb;
  std::array<double, 3> components = {0, 0, 0};
  double alpha = 1;
};

struct Rgba {
  double red = 0;
  double green = 0;
  double blue = 0;
  double alpha = 1;

  friend bool operator==(const Rgba&, const Rgba&) = default;
};

[[nodiscard]] absl::StatusOr<Colour> ReadColour(const base::JsonValue& value);

[[nodiscard]] Rgba MapColour(const Colour& colour, Palette palette);

[[nodiscard]] Rgba ToExtendedSrgb(const Rgba& colour, Palette palette);

[[nodiscard]] Colour MixOklch(const Colour& from, const Colour& to,
                              double amount);

[[nodiscard]] double DeltaEok(const Rgba& first, const Rgba& second,
                              Palette palette);

[[nodiscard]] double RelativeLuminance(const Rgba& extended_srgb);

[[nodiscard]] double ContrastRatio(double first_luminance,
                                   double second_luminance);

}

#endif
