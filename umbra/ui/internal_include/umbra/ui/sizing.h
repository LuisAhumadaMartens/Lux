#ifndef UMBRA_UI_SIZING_H_
#define UMBRA_UI_SIZING_H_

#include <optional>
#include <string_view>

#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

inline constexpr double kSameRatioTolerance = 0.01;

struct PreferredRatio {
  AspectRatio ratio;
  bool latched = false;
  friend bool operator==(const PreferredRatio&,
                         const PreferredRatio&) = default;
};

[[nodiscard]] double RatioValue(const AspectRatio& ratio);
[[nodiscard]] std::optional<AspectRatio> ParseAspectRatio(
    std::string_view text);
[[nodiscard]] std::optional<AspectRatio> PictureAspectRatio(
    const PictureGeometry& geometry);
[[nodiscard]] bool SameAspectRatio(const AspectRatio& lhs,
                                   const AspectRatio& rhs);
[[nodiscard]] AspectRatio ClampAspectRatio(const AspectRatio& ratio,
                                           const SizingConfig& config);
[[nodiscard]] PreferredRatio PreferredAspectRatio(const UiState& state,
                                                  const SizingConfig& config);
void LatchPicture(UiState& state, const PictureGeometry& geometry,
                  bool new_period);
void ClearPicture(UiState& state);
void ExpireAdPicture(UiState& state);
void ClearAdPicture(UiState& state);

}

#endif
