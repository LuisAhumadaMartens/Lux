#ifndef UMBRA_DRM_KEY_SYSTEM_SELECTION_H_
#define UMBRA_DRM_KEY_SYSTEM_SELECTION_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/manifest/presentation.h"
#include "umbra/settings/store.h"

namespace umbra::drm {

inline constexpr std::string_view kWidevineKeySystem = "com.widevine.alpha";
inline constexpr std::string_view kPlayReadyKeySystem =
    "com.microsoft.playready";
inline constexpr std::string_view kPlayReadySl2000KeySystem =
    "com.microsoft.playready.recommendation";
inline constexpr std::string_view kPlayReadySl3000KeySystem =
    "com.microsoft.playready.recommendation.3000";
inline constexpr std::string_view kFairPlayKeySystem = "com.apple.fps";
inline constexpr std::string_view kClearKeyKeySystem = "org.w3.clearkey";

enum class Robustness : std::uint8_t {
  kNone,
  kSoftwareCrypto,
  kSoftwareDecode,
  kHardwareCrypto,
  kHardwareDecode,
  kHardwareAll,
};

enum class Requirement : std::uint8_t { kOptional, kRequired, kNotAllowed };

struct KeySystemPreferences {
  std::vector<std::string> preference;
  Robustness video = Robustness::kNone;
  Robustness audio = Robustness::kNone;
  bool allow_lower = false;
  Requirement persistent_state = Requirement::kOptional;
  Requirement distinctive_identifier = Requirement::kOptional;
};

struct MediaCapability {
  std::string content_type;
  std::string encryption_scheme;
  std::string robustness;

  friend bool operator==(const MediaCapability&,
                         const MediaCapability&) = default;
};

struct MediaKeySystemConfiguration {
  std::string label;
  Robustness video_robustness = Robustness::kNone;
  Robustness audio_robustness = Robustness::kNone;
  std::vector<std::string> init_data_types;
  std::vector<MediaCapability> audio_capabilities;
  std::vector<MediaCapability> video_capabilities;
  Requirement distinctive_identifier = Requirement::kOptional;
  Requirement persistent_state = Requirement::kOptional;
  std::vector<std::string> session_types;
};

struct KeySystemRequest {
  std::string key_system;
  std::vector<MediaKeySystemConfiguration> configurations;
};

[[nodiscard]] KeySystemPreferences KeySystemPreferencesFromSettings(
    const settings::Snapshot& snapshot);

[[nodiscard]] std::optional<std::string_view> KeySystemForSystemId(
    const manifest::SystemId& system_id);

[[nodiscard]] std::optional<Robustness> ParseRobustness(std::string_view value);
[[nodiscard]] std::string_view RobustnessName(Robustness robustness);
[[nodiscard]] std::string_view RequirementName(Requirement requirement);
[[nodiscard]] std::string_view WidevineRobustness(Robustness robustness);

[[nodiscard]] std::vector<KeySystemRequest> BuildKeySystemRequests(
    const manifest::Presentation& presentation,
    const KeySystemPreferences& preferences);

}

#endif
