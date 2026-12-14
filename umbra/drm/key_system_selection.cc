#include "umbra/drm/key_system_selection.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/codec_string.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::drm {
namespace {

using manifest::SystemId;

struct KnownSystem {
  SystemId id;
  std::string_view key_system;
};

constexpr std::array<KnownSystem, 5> kKnownSystems = {{
    {.id = {0xed, 0xef, 0x8b, 0xa9, 0x79, 0xd6, 0x4a, 0xce, 0xa3, 0xc8, 0x27,
            0xdc, 0xd5, 0x1d, 0x21, 0xed},
     .key_system = kWidevineKeySystem},
    {.id = {0x9a, 0x04, 0xf0, 0x79, 0x98, 0x40, 0x42, 0x86, 0xab, 0x92, 0xe6,
            0x5b, 0xe0, 0x88, 0x5f, 0x95},
     .key_system = kPlayReadyKeySystem},
    {.id = {0x94, 0xce, 0x86, 0xfb, 0x07, 0xff, 0x4f, 0x43, 0xad, 0xb8, 0x93,
            0xd2, 0xfa, 0x96, 0x8c, 0xa2},
     .key_system = kFairPlayKeySystem},
    {.id = {0xe2, 0x71, 0x9d, 0x58, 0xa9, 0x85, 0xb3, 0xc9, 0x78, 0x1a, 0xb0,
            0x30, 0xaf, 0x78, 0xd3, 0x0e},
     .key_system = kClearKeyKeySystem},
    {.id = {0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2, 0x4d, 0x02, 0xac, 0xe3, 0x3c,
            0x1e, 0x52, 0xe2, 0xfb, 0x4b},
     .key_system = kClearKeyKeySystem},
}};

struct ProtectedSet {
  const manifest::SwitchingSet* set = nullptr;
  const manifest::ProtectionInfo* protection = nullptr;
  std::vector<std::string_view> key_systems;
};

template <typename Level>
Robustness FromSetting(Level level) {
  switch (level) {
    case Level::kNone:
      return Robustness::kNone;
    case Level::kSoftwareCrypto:
      return Robustness::kSoftwareCrypto;
    case Level::kSoftwareDecode:
      return Robustness::kSoftwareDecode;
    case Level::kHardwareCrypto:
      return Robustness::kHardwareCrypto;
    case Level::kHardwareDecode:
      return Robustness::kHardwareDecode;
    case Level::kHardwareAll:
      return Robustness::kHardwareAll;
  }
  return Robustness::kNone;
}

template <typename Setting>
Requirement RequirementFromSetting(Setting setting) {
  switch (setting) {
    case Setting::kOptional:
      return Requirement::kOptional;
    case Setting::kRequired:
      return Requirement::kRequired;
    case Setting::kNotAllowed:
      return Requirement::kNotAllowed;
  }
  return Requirement::kOptional;
}

std::string_view Canonical(std::string_view key_system) {
  if (absl::StartsWith(key_system, kPlayReadyKeySystem)) {
    return kPlayReadyKeySystem;
  }
  return key_system;
}

void AddUnique(std::vector<std::string_view>& names, std::string_view name) {
  if (std::ranges::find(names, name) == names.end()) {
    names.push_back(name);
  }
}

std::vector<std::string_view> KeySystemsOf(
    const manifest::ProtectionInfo& protection) {
  std::vector<std::string_view> names;
  for (const SystemId& id : protection.system_ids) {
    if (const auto name = KeySystemForSystemId(id); name.has_value()) {
      AddUnique(names, *name);
    }
  }
  if (protection.key_uri.has_value() &&
      absl::StartsWithIgnoreCase(*protection.key_uri, "skd://")) {
    AddUnique(names, kFairPlayKeySystem);
  }
  return names;
}

std::vector<ProtectedSet> ProtectedSets(
    const manifest::Presentation& presentation) {
  std::vector<ProtectedSet> sets;
  for (const auto& period : presentation.periods) {
    for (const auto& set : period->switching_sets) {
      if (!set->protection.has_value() ||
          (set->type != penumbra::StreamType::kVideo &&
           set->type != penumbra::StreamType::kAudio)) {
        continue;
      }
      sets.push_back({.set = set.get(),
                      .protection = &*set->protection,
                      .key_systems = KeySystemsOf(*set->protection)});
    }
  }
  return sets;
}

std::vector<std::string> OrderKeySystems(const std::vector<ProtectedSet>& sets,
                                         const KeySystemPreferences& prefs) {
  std::vector<std::string_view> named;
  for (const ProtectedSet& set : sets) {
    for (const std::string_view name : set.key_systems) {
      AddUnique(named, name);
    }
  }
  std::vector<std::string_view> ordered;
  for (const std::string& preferred : prefs.preference) {
    const std::string_view name = Canonical(preferred);
    if (name.empty()) {
      continue;
    }
    if (named.empty() || std::ranges::find(named, name) != named.end()) {
      AddUnique(ordered, name);
    }
  }
  for (const std::string_view name : named) {
    AddUnique(ordered, name);
  }
  return {ordered.begin(), ordered.end()};
}

bool Applies(const ProtectedSet& set, std::string_view key_system) {
  return set.key_systems.empty() ||
         std::ranges::find(set.key_systems, key_system) !=
             set.key_systems.end();
}

std::string ContentType(const manifest::SwitchingSet& set,
                        const manifest::Track& track) {
  std::string mime =
      set.type == penumbra::StreamType::kVideo ? "video/mp4" : "audio/mp4";
  if (const auto* dash =
          std::get_if<manifest::DashTrackExtension>(&track.extension);
      dash != nullptr && dash->mime_type.has_value() &&
      !dash->mime_type->empty()) {
    mime = *dash->mime_type;
  }
  if (track.codecs.empty()) {
    return mime;
  }
  std::vector<std::string> codecs;
  codecs.reserve(track.codecs.size());
  for (const codec::CodecDescription& codec : track.codecs) {
    codecs.push_back(codec::FormatCodecString(codec));
  }
  return absl::StrCat(mime, "; codecs=\"", absl::StrJoin(codecs, ","), "\"");
}

std::string_view SchemeName(penumbra::EncryptionScheme scheme) {
  return scheme == penumbra::EncryptionScheme::kCbcs ? "cbcs" : "cenc";
}

struct Capabilities {
  std::vector<MediaCapability> audio;
  std::vector<MediaCapability> video;
  bool webm = false;
};

void AddCapability(std::vector<MediaCapability>& list,
                   MediaCapability capability) {
  if (std::ranges::find(list, capability) == list.end()) {
    list.push_back(std::move(capability));
  }
}

Capabilities CollectCapabilities(const std::vector<ProtectedSet>& sets,
                                 std::string_view key_system) {
  Capabilities capabilities;
  for (const ProtectedSet& entry : sets) {
    if (!Applies(entry, key_system)) {
      continue;
    }
    const manifest::SwitchingSet& set = *entry.set;
    for (const auto& track : set.tracks) {
      MediaCapability capability{.content_type = ContentType(set, *track),
                                 .encryption_scheme = std::string(
                                     SchemeName(entry.protection->scheme)),
                                 .robustness = {}};
      capabilities.webm = capabilities.webm ||
                          absl::StrContains(capability.content_type, "webm");
      AddCapability(set.type == penumbra::StreamType::kVideo
                        ? capabilities.video
                        : capabilities.audio,
                    std::move(capability));
    }
  }
  return capabilities;
}

std::vector<Robustness> Levels(Robustness requested, bool allow_lower,
                               bool used) {
  if (!used || requested == Robustness::kNone) {
    return {Robustness::kNone};
  }
  std::vector<Robustness> levels = {requested};
  if (allow_lower) {
    for (auto level = static_cast<int>(requested) - 1;
         level >= static_cast<int>(Robustness::kSoftwareCrypto); --level) {
      levels.push_back(static_cast<Robustness>(level));
    }
  }
  return levels;
}

std::vector<MediaCapability> WithRobustness(
    const std::vector<MediaCapability>& capabilities,
    std::string_view robustness) {
  std::vector<MediaCapability> result = capabilities;
  for (MediaCapability& capability : result) {
    capability.robustness = std::string(robustness);
  }
  return result;
}

std::vector<std::string> InitDataTypes(std::string_view key_system, bool webm) {
  if (key_system == kFairPlayKeySystem) {
    return {"sinf", "skd"};
  }
  std::vector<std::string> types = {"cenc"};
  if (key_system == kClearKeyKeySystem) {
    types.emplace_back("keyids");
  }
  if (webm) {
    types.emplace_back("webm");
  }
  return types;
}

MediaKeySystemConfiguration Configuration(std::string_view key_system,
                                          const Capabilities& capabilities,
                                          const KeySystemPreferences& prefs,
                                          Robustness video, Robustness audio,
                                          std::string_view video_string,
                                          std::string_view audio_string) {
  MediaKeySystemConfiguration configuration{
      .label = absl::StrCat("video:", RobustnessName(video),
                            " audio:", RobustnessName(audio)),
      .video_robustness = video,
      .audio_robustness = audio,
      .init_data_types = InitDataTypes(key_system, capabilities.webm),
      .audio_capabilities = WithRobustness(capabilities.audio, audio_string),
      .video_capabilities = WithRobustness(capabilities.video, video_string),
      .distinctive_identifier = prefs.distinctive_identifier,
      .persistent_state = prefs.persistent_state,
      .session_types = {"temporary"}};
  return configuration;
}

void AddWidevine(const Capabilities& capabilities,
                 const KeySystemPreferences& prefs,
                 std::vector<KeySystemRequest>& requests) {
  const std::vector<Robustness> video =
      Levels(prefs.video, prefs.allow_lower, !capabilities.video.empty());
  const std::vector<Robustness> audio =
      Levels(prefs.audio, prefs.allow_lower, !capabilities.audio.empty());
  KeySystemRequest request{.key_system = std::string(kWidevineKeySystem),
                           .configurations = {}};
  const std::size_t count = std::max(video.size(), audio.size());
  for (std::size_t index = 0; index < count; ++index) {
    const Robustness video_level = video[std::min(index, video.size() - 1)];
    const Robustness audio_level = audio[std::min(index, audio.size() - 1)];
    request.configurations.push_back(Configuration(
        kWidevineKeySystem, capabilities, prefs, video_level, audio_level,
        WidevineRobustness(video_level), WidevineRobustness(audio_level)));
  }
  requests.push_back(std::move(request));
}

bool IsHardware(Robustness robustness) {
  return robustness >= Robustness::kHardwareCrypto;
}

Robustness Sl2000Level(Robustness requested) {
  return IsHardware(requested) ? Robustness::kSoftwareDecode : requested;
}

void AddPlayReady(const Capabilities& capabilities,
                  const KeySystemPreferences& prefs,
                  std::vector<KeySystemRequest>& requests) {
  const Robustness video =
      capabilities.video.empty() ? Robustness::kNone : prefs.video;
  const Robustness audio =
      capabilities.audio.empty() ? Robustness::kNone : prefs.audio;
  const bool hardware = IsHardware(video) || IsHardware(audio);
  if (hardware) {
    requests.push_back(
        {.key_system = std::string(kPlayReadySl3000KeySystem),
         .configurations = {Configuration(kPlayReadyKeySystem, capabilities,
                                          prefs, video, audio, "", "")}});
    if (!prefs.allow_lower) {
      return;
    }
  }
  requests.push_back({.key_system = std::string(kPlayReadySl2000KeySystem),
                      .configurations = {Configuration(
                          kPlayReadyKeySystem, capabilities, prefs,
                          Sl2000Level(video), Sl2000Level(audio), "", "")}});
}

void AddWithoutLevels(std::string_view key_system,
                      const Capabilities& capabilities,
                      const KeySystemPreferences& prefs,
                      std::vector<KeySystemRequest>& requests) {
  requests.push_back({.key_system = std::string(key_system),
                      .configurations = {Configuration(
                          key_system, capabilities, prefs, Robustness::kNone,
                          Robustness::kNone, "", "")}});
}

}

KeySystemPreferences KeySystemPreferencesFromSettings(
    const settings::Snapshot& snapshot) {
  return {.preference = snapshot.Get(settings::kDrmKeySystemPreference),
          .video = FromSetting(snapshot.Get(settings::kDrmRobustnessVideo)),
          .audio = FromSetting(snapshot.Get(settings::kDrmRobustnessAudio)),
          .allow_lower = snapshot.Get(settings::kDrmRobustnessAllowLower),
          .persistent_state = RequirementFromSetting(
              snapshot.Get(settings::kDrmPersistentState)),
          .distinctive_identifier = RequirementFromSetting(
              snapshot.Get(settings::kDrmDistinctiveIdentifier))};
}

std::optional<std::string_view> KeySystemForSystemId(
    const SystemId& system_id) {
  for (const KnownSystem& known : kKnownSystems) {
    if (known.id == system_id) {
      return known.key_system;
    }
  }
  return std::nullopt;
}

std::string_view RobustnessName(Robustness robustness) {
  switch (robustness) {
    case Robustness::kNone:
      return "none";
    case Robustness::kSoftwareCrypto:
      return "software_crypto";
    case Robustness::kSoftwareDecode:
      return "software_decode";
    case Robustness::kHardwareCrypto:
      return "hardware_crypto";
    case Robustness::kHardwareDecode:
      return "hardware_decode";
    case Robustness::kHardwareAll:
      return "hardware_all";
  }
  return "none";
}

std::string_view RequirementName(Requirement requirement) {
  switch (requirement) {
    case Requirement::kOptional:
      return "optional";
    case Requirement::kRequired:
      return "required";
    case Requirement::kNotAllowed:
      return "not-allowed";
  }
  return "optional";
}

std::string_view WidevineRobustness(Robustness robustness) {
  switch (robustness) {
    case Robustness::kNone:
      return "";
    case Robustness::kSoftwareCrypto:
      return "SW_SECURE_CRYPTO";
    case Robustness::kSoftwareDecode:
      return "SW_SECURE_DECODE";
    case Robustness::kHardwareCrypto:
      return "HW_SECURE_CRYPTO";
    case Robustness::kHardwareDecode:
      return "HW_SECURE_DECODE";
    case Robustness::kHardwareAll:
      return "HW_SECURE_ALL";
  }
  return "";
}

std::vector<KeySystemRequest> BuildKeySystemRequests(
    const manifest::Presentation& presentation,
    const KeySystemPreferences& preferences) {
  const std::vector<ProtectedSet> sets = ProtectedSets(presentation);
  std::vector<KeySystemRequest> requests;
  if (sets.empty()) {
    return requests;
  }
  for (const std::string& key_system : OrderKeySystems(sets, preferences)) {
    const Capabilities capabilities = CollectCapabilities(sets, key_system);
    if (capabilities.audio.empty() && capabilities.video.empty()) {
      continue;
    }
    if (key_system == kWidevineKeySystem) {
      AddWidevine(capabilities, preferences, requests);
    } else if (key_system == kPlayReadyKeySystem) {
      AddPlayReady(capabilities, preferences, requests);
    } else {
      AddWithoutLevels(key_system, capabilities, preferences, requests);
    }
  }
  return requests;
}

}
