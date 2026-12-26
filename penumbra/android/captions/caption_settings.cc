#include "penumbra/android/caption_settings.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {
namespace {

constexpr size_t kReportSize = 8;
constexpr size_t kEnabled = 0;
constexpr size_t kFontScale = 1;
constexpr size_t kPresent = 2;
constexpr size_t kForeground = 3;
constexpr size_t kBackground = 4;
constexpr size_t kWindow = 5;
constexpr size_t kEdge = 6;
constexpr size_t kTypeface = 7;

constexpr int32_t kHasForeground = 1;
constexpr int32_t kHasBackground = 2;
constexpr int32_t kHasWindow = 4;
constexpr int32_t kHasEdge = 8;

constexpr int32_t kEdgeNone = 0;
constexpr int32_t kEdgeOutline = 1;
constexpr int32_t kEdgeDropShadow = 2;
constexpr int32_t kEdgeRaised = 3;
constexpr int32_t kEdgeDepressed = 4;

std::optional<CaptionFontFamily> FontFamily(int32_t typeface) {
  switch (typeface) {
    case 1:
      return CaptionFontFamily::kMonospaceSerif;
    case 2:
      return CaptionFontFamily::kProportionalSerif;
    case 3:
      return CaptionFontFamily::kMonospaceSans;
    case 4:
      return CaptionFontFamily::kProportionalSans;
    case 5:
      return CaptionFontFamily::kCasual;
    case 6:
      return CaptionFontFamily::kCursive;
    case 7:
      return CaptionFontFamily::kSmallCaps;
    default:
      return std::nullopt;
  }
}

std::optional<CaptionEdgeStyle> EdgeStyle(int32_t edge) {
  switch (edge) {
    case kEdgeNone:
      return CaptionEdgeStyle::kNone;
    case kEdgeOutline:
      return CaptionEdgeStyle::kUniform;
    case kEdgeDropShadow:
      return CaptionEdgeStyle::kDropShadow;
    case kEdgeRaised:
      return CaptionEdgeStyle::kRaised;
    case kEdgeDepressed:
      return CaptionEdgeStyle::kDepressed;
    default:
      return std::nullopt;
  }
}

void ApplyColor(const std::optional<uint32_t>& argb,
                std::optional<CaptionColor>& color,
                std::optional<double>& opacity) {
  if (!argb.has_value()) {
    return;
  }
  color = CaptionColor{.red = static_cast<uint8_t>(*argb >> 16U),
                       .green = static_cast<uint8_t>(*argb >> 8U),
                       .blue = static_cast<uint8_t>(*argb)};
  opacity = static_cast<double>(*argb >> 24U) / 255.0;
}

}

absl::StatusOr<CaptionSettings> ParseCaptionReport(
    std::span<const int32_t> report) {
  if (report.size() != kReportSize) {
    return absl::InvalidArgumentError("malformed caption report");
  }
  const auto color = [report](int32_t flag,
                              size_t index) -> std::optional<uint32_t> {
    if ((report[kPresent] & flag) == 0) {
      return std::nullopt;
    }
    return static_cast<uint32_t>(report[index]);
  };
  CaptionSettings settings;
  settings.enabled = report[kEnabled] != 0;
  settings.font_scale = std::bit_cast<float>(report[kFontScale]);
  settings.foreground_argb = color(kHasForeground, kForeground);
  settings.background_argb = color(kHasBackground, kBackground);
  settings.window_argb = color(kHasWindow, kWindow);
  if ((report[kPresent] & kHasEdge) != 0) {
    settings.edge_type = report[kEdge];
  }
  settings.font_family = FontFamily(report[kTypeface]);
  return settings;
}

CaptionPreferences MapCaptionSettings(const CaptionSettings& settings) {
  CaptionPreferences preferences;
  if (!settings.enabled) {
    return preferences;
  }
  preferences.enabled = true;
  if (std::isfinite(settings.font_scale) && settings.font_scale > 0) {
    preferences.font_size_scale = static_cast<double>(settings.font_scale);
  }
  preferences.font_family = settings.font_family;
  ApplyColor(settings.foreground_argb, preferences.text_color,
             preferences.text_opacity);
  ApplyColor(settings.background_argb, preferences.background_color,
             preferences.background_opacity);
  ApplyColor(settings.window_argb, preferences.window_color,
             preferences.window_opacity);
  if (settings.edge_type.has_value()) {
    preferences.edge_style = EdgeStyle(*settings.edge_type);
  }
  return preferences;
}

}
