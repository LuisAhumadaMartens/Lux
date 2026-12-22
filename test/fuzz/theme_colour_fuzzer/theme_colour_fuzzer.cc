#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "absl/status/statusor.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"

namespace {

bool InRange(double value) {
  return std::isfinite(value) && value >= 0 && value <= 1;
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view text(reinterpret_cast<const char*>(data), size);
  const absl::StatusOr<umbra::base::JsonValue> parsed = umbra::base::ParseJson(
      text, umbra::base::JsonLimits{.max_nesting = 8, .max_entries = 64});
  if (!parsed.ok()) {
    return 0;
  }
  const absl::StatusOr<umbra::theme::Colour> colour =
      umbra::theme::ReadColour(*parsed);
  if (!colour.ok()) {
    return 0;
  }
  for (const umbra::theme::Palette palette : umbra::theme::kPalettes) {
    const umbra::theme::Rgba mapped = umbra::theme::MapColour(*colour, palette);
    if (!InRange(mapped.red) || !InRange(mapped.green) ||
        !InRange(mapped.blue) || !InRange(mapped.alpha)) {
      std::abort();
    }
    const umbra::theme::Rgba extended =
        umbra::theme::ToExtendedSrgb(mapped, palette);
    if (!std::isfinite(umbra::theme::RelativeLuminance(extended))) {
      std::abort();
    }
  }
  return 0;
}
