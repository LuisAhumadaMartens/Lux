#ifndef PENUMBRA_ANDROID_CAPTION_SETTINGS_H_
#define PENUMBRA_ANDROID_CAPTION_SETTINGS_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

#include "absl/status/statusor.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {

struct CaptionSettings {
  bool enabled = false;
  float font_scale = 1.0F;
  std::optional<uint32_t> foreground_argb;
  std::optional<uint32_t> background_argb;
  std::optional<uint32_t> window_argb;
  std::optional<int32_t> edge_type;
  std::optional<CaptionFontFamily> font_family;
};

[[nodiscard]] absl::StatusOr<CaptionSettings> ParseCaptionReport(
    std::span<const int32_t> report);

[[nodiscard]] CaptionPreferences MapCaptionSettings(
    const CaptionSettings& settings);

class CaptionSettingsSource {
 public:
  virtual ~CaptionSettingsSource() = default;
  [[nodiscard]] virtual absl::StatusOr<CaptionSettings> Read() const = 0;
  virtual void SetChangeListener(std::function<void()> listener) = 0;
};

}

#endif
