#include "umbra/ui/sizing.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string_view>
#include <utility>

#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {
namespace {

constexpr std::int64_t kMaxComponent = 10000;

std::optional<std::int64_t> ParseComponent(std::string_view text) {
  if (text.empty() || text.size() > 5 || text.front() == '0' ||
      !std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; })) {
    return std::nullopt;
  }
  std::int64_t value = 0;
  for (const char digit : text) {
    value = (value * 10) + (digit - '0');
  }
  if (value > kMaxComponent) {
    return std::nullopt;
  }
  return value;
}

AspectRatio Reduced(std::int64_t width, std::int64_t height) {
  const std::int64_t divisor = std::gcd(width, height);
  return AspectRatio{.width = width / divisor, .height = height / divisor};
}

bool Quarter(std::int32_t rotation_degrees) {
  const std::int32_t turns = ((rotation_degrees % 360) + 360) % 360;
  return turns == 90 || turns == 270;
}

}

double RatioValue(const AspectRatio& ratio) {
  return static_cast<double>(ratio.width) / static_cast<double>(ratio.height);
}

std::optional<AspectRatio> ParseAspectRatio(std::string_view text) {
  const std::size_t colon = text.find(':');
  if (colon == std::string_view::npos) {
    return std::nullopt;
  }
  const std::optional<std::int64_t> width =
      ParseComponent(text.substr(0, colon));
  const std::optional<std::int64_t> height =
      ParseComponent(text.substr(colon + 1));
  if (!width || !height) {
    return std::nullopt;
  }
  return AspectRatio{.width = *width, .height = *height};
}

std::optional<AspectRatio> PictureAspectRatio(const PictureGeometry& geometry) {
  if (geometry.display_width <= 0 || geometry.display_height <= 0 ||
      geometry.sar_width <= 0 || geometry.sar_height <= 0) {
    return std::nullopt;
  }
  std::int64_t width = static_cast<std::int64_t>(geometry.display_width) *
                       static_cast<std::int64_t>(geometry.sar_width);
  std::int64_t height = static_cast<std::int64_t>(geometry.display_height) *
                        static_cast<std::int64_t>(geometry.sar_height);
  if (Quarter(geometry.rotation_degrees)) {
    std::swap(width, height);
  }
  return Reduced(width, height);
}

bool SameAspectRatio(const AspectRatio& lhs, const AspectRatio& rhs) {
  const double left = RatioValue(lhs);
  const double right = RatioValue(rhs);
  return std::abs(left - right) <= kSameRatioTolerance * std::min(left, right);
}

AspectRatio ClampAspectRatio(const AspectRatio& ratio,
                             const SizingConfig& config) {
  const std::optional<AspectRatio>& low = config.min_aspect_ratio;
  const std::optional<AspectRatio>& high = config.max_aspect_ratio;
  if (low && high && RatioValue(*low) > RatioValue(*high)) {
    return ratio;
  }
  if (low && RatioValue(ratio) < RatioValue(*low)) {
    return *low;
  }
  if (high && RatioValue(ratio) > RatioValue(*high)) {
    return *high;
  }
  return ratio;
}

PreferredRatio PreferredAspectRatio(const UiState& state,
                                    const SizingConfig& config) {
  if (config.mode == SizeMode::kFixed) {
    return {.ratio = config.aspect_ratio, .latched = false};
  }
  const std::optional<AspectRatio>* source = &state.picture.content;
  if (InAdBreak(state) && config.follow_ads && state.picture.ad) {
    source = &state.picture.ad;
  }
  if (!source->has_value()) {
    return {.ratio = config.aspect_ratio, .latched = false};
  }
  return {.ratio = ClampAspectRatio(**source, config), .latched = true};
}

void LatchPicture(UiState& state, const PictureGeometry& geometry,
                  bool new_period) {
  const std::optional<AspectRatio> ratio = PictureAspectRatio(geometry);
  if (!ratio) {
    return;
  }
  if (!state.picture.shown || !SameAspectRatio(*state.picture.shown, *ratio)) {
    state.picture.shown = ratio;
  }
  const bool in_break = InAdBreak(state);
  std::optional<AspectRatio>& slot =
      in_break ? state.picture.ad : state.picture.content;
  const bool replace = in_break && state.picture.ad_stale;
  if (!slot || ((replace || new_period) && !SameAspectRatio(*slot, *ratio))) {
    slot = ratio;
  }
  if (in_break) {
    state.picture.ad_stale = false;
  }
}

void ClearPicture(UiState& state) { state.picture = Picture{}; }

void ExpireAdPicture(UiState& state) {
  state.picture.ad_stale = state.picture.ad.has_value();
}

void ClearAdPicture(UiState& state) {
  state.picture.ad.reset();
  state.picture.ad_stale = false;
}

}
