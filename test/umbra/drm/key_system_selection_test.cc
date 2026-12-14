#include "umbra/drm/key_system_selection.h"

#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/codec_string.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::drm {
namespace {

std::string FixturePath(const std::string& name) {
  return std::string(LUX_DRM_FIXTURE_DIR) + "/" + name;
}

std::string ReadFile(const std::string& name) {
  std::ifstream stream(FixturePath(name), std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::string Quote(std::string_view text) {
  std::string quoted = "\"";
  for (const char character : text) {
    if (character == '"' || character == '\\') {
      quoted.push_back('\\');
    }
    quoted.push_back(character);
  }
  quoted.push_back('"');
  return quoted;
}

std::string RenderStrings(const std::vector<std::string>& values) {
  std::vector<std::string> quoted;
  quoted.reserve(values.size());
  for (const std::string& value : values) {
    quoted.push_back(Quote(value));
  }
  return absl::StrCat("[", absl::StrJoin(quoted, ", "), "]");
}

std::string RenderCapabilities(const std::vector<MediaCapability>& list) {
  if (list.empty()) {
    return "[]";
  }
  std::vector<std::string> rendered;
  rendered.reserve(list.size());
  for (const MediaCapability& capability : list) {
    rendered.push_back(absl::StrCat(
        "        {\"contentType\": ", Quote(capability.content_type),
        ", \"encryptionScheme\": ", Quote(capability.encryption_scheme),
        ", \"robustness\": ", Quote(capability.robustness), "}"));
  }
  return absl::StrCat("[\n", absl::StrJoin(rendered, ",\n"), "\n      ]");
}

std::string Render(const std::vector<KeySystemRequest>& requests) {
  std::vector<std::string> rendered;
  rendered.reserve(requests.size());
  for (const KeySystemRequest& request : requests) {
    std::vector<std::string> configurations;
    configurations.reserve(request.configurations.size());
    for (const MediaKeySystemConfiguration& configuration :
         request.configurations) {
      configurations.push_back(absl::StrCat(
          "    {\n      \"label\": ", Quote(configuration.label),
          ",\n      \"initDataTypes\": ",
          RenderStrings(configuration.init_data_types),
          ",\n      \"audioCapabilities\": ",
          RenderCapabilities(configuration.audio_capabilities),
          ",\n      \"videoCapabilities\": ",
          RenderCapabilities(configuration.video_capabilities),
          ",\n      \"distinctiveIdentifier\": ",
          Quote(RequirementName(configuration.distinctive_identifier)),
          ",\n      \"persistentState\": ",
          Quote(RequirementName(configuration.persistent_state)),
          ",\n      \"sessionTypes\": ",
          RenderStrings(configuration.session_types), "\n    }"));
    }
    rendered.push_back(
        absl::StrCat("  {\n    \"keySystem\": ", Quote(request.key_system),
                     ",\n    \"configurations\": [\n",
                     absl::StrJoin(configurations, ",\n"), "\n    ]\n  }"));
  }
  return absl::StrCat("[\n", absl::StrJoin(rendered, ",\n"), "\n]\n");
}

struct GoldenCase {
  std::string name;
  std::string manifest;
  KeySystemPreferences preferences;
};

void PrintTo(const GoldenCase& golden, std::ostream* stream) {
  *stream << golden.name;
}

class KeySystemGoldenTest : public ::testing::TestWithParam<GoldenCase> {};

TEST_P(KeySystemGoldenTest, ConfigurationsMatchTheGolden) {
  const GoldenCase& golden = GetParam();
  const absl::StatusOr<manifest::Presentation> presentation =
      manifest::ParseDashMpd(ReadFile(golden.manifest));
  ASSERT_TRUE(presentation.ok()) << presentation.status();
  const std::string rendered =
      Render(BuildKeySystemRequests(*presentation, golden.preferences));
  const std::string golden_name = golden.name + ".golden.json";
  EXPECT_EQ(rendered, ReadFile(golden_name));
}

INSTANTIATE_TEST_SUITE_P(
    Manifests, KeySystemGoldenTest,
    ::testing::Values(
        GoldenCase{.name = "multi_drm_defaults",
                   .manifest = "multi_drm_cenc.mpd",
                   .preferences = {}},
        GoldenCase{.name = "multi_drm_hardware_all",
                   .manifest = "multi_drm_cenc.mpd",
                   .preferences = {.preference = {},
                                   .video = Robustness::kHardwareAll,
                                   .audio = Robustness::kSoftwareCrypto,
                                   .allow_lower = false}},
        GoldenCase{
            .name = "multi_drm_hardware_all_with_fallback",
            .manifest = "multi_drm_cenc.mpd",
            .preferences = {.preference = {"com.microsoft.playready"},
                            .video = Robustness::kHardwareAll,
                            .audio = Robustness::kSoftwareCrypto,
                            .allow_lower = true,
                            .persistent_state = Requirement::kNotAllowed,
                            .distinctive_identifier = Requirement::kRequired}},
        GoldenCase{.name = "cbcs_video_with_clear_audio",
                   .manifest = "clear_audio_cbcs_video.mpd",
                   .preferences = {.preference = {"com.widevine.alpha"},
                                   .video = Robustness::kSoftwareDecode,
                                   .audio = Robustness::kHardwareAll,
                                   .allow_lower = true}},
        GoldenCase{.name = "clear_key_webm",
                   .manifest = "clear_key_webm.mpd",
                   .preferences = {.preference = {"com.widevine.alpha"},
                                   .video = Robustness::kHardwareAll}},
        GoldenCase{.name = "no_system_ids_uses_preference",
                   .manifest = "no_system_ids.mpd",
                   .preferences = {.preference = {"org.w3.clearkey",
                                                  "com.microsoft.playready."
                                                  "recommendation.3000"}}}),
    [](const ::testing::TestParamInfo<GoldenCase>& info) {
      return info.param.name;
    });

TEST(KeySystemSelectionTest, UnprotectedPresentationsNeedNoKeySystem) {
  const absl::StatusOr<manifest::Presentation> presentation =
      manifest::ParseDashMpd(
          "<MPD type='static' mediaPresentationDuration='PT1S'>"
          "<Period id='p'><AdaptationSet id='a' mimeType='video/mp4'>"
          "<Representation id='r' bandwidth='100' codecs='avc1.64001f'>"
          "<SegmentBase/></Representation></AdaptationSet></Period></MPD>");
  ASSERT_TRUE(presentation.ok()) << presentation.status();
  EXPECT_TRUE(BuildKeySystemRequests(*presentation,
                                     {.preference = {"com.widevine.alpha"}})
                  .empty());
}

TEST(KeySystemSelectionTest, FairPlayComesFromAnSkdKeyWithoutRobustness) {
  auto track = std::make_shared<manifest::Track>();
  track->codecs = {*codec::ParseCodecString("avc1.64001f")};
  track->format = manifest::VideoTrackFormat{};
  auto set = std::make_shared<manifest::SwitchingSet>();
  set->type = penumbra::StreamType::kVideo;
  set->protection =
      manifest::ProtectionInfo{.scheme = penumbra::EncryptionScheme::kCbcs,
                               .system_ids = {},
                               .init_data = {},
                               .key_uri = "skd://key-1",
                               .default_key_id = std::nullopt};
  set->tracks = {track};
  auto period = std::make_shared<manifest::Period>();
  period->switching_sets = {set};
  manifest::Presentation presentation;
  presentation.periods = {period};
  const std::vector<KeySystemRequest> requests = BuildKeySystemRequests(
      presentation, {.preference = {"com.widevine.alpha"},
                     .video = Robustness::kHardwareAll});
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests[0].key_system, kFairPlayKeySystem);
  ASSERT_EQ(requests[0].configurations.size(), 1U);
  const MediaKeySystemConfiguration& configuration =
      requests[0].configurations[0];
  EXPECT_EQ(configuration.init_data_types,
            (std::vector<std::string>{"sinf", "skd"}));
  ASSERT_EQ(configuration.video_capabilities.size(), 1U);
  EXPECT_EQ(
      configuration.video_capabilities[0],
      (MediaCapability{.content_type = "video/mp4; codecs=\"avc1.64001f\"",
                       .encryption_scheme = "cbcs",
                       .robustness = ""}));
  EXPECT_EQ(configuration.video_robustness, Robustness::kNone);
}

TEST(KeySystemSelectionTest, SystemIdsMapToKeySystems) {
  EXPECT_EQ(
      KeySystemForSystemId({0xed, 0xef, 0x8b, 0xa9, 0x79, 0xd6, 0x4a, 0xce,
                            0xa3, 0xc8, 0x27, 0xdc, 0xd5, 0x1d, 0x21, 0xed}),
      kWidevineKeySystem);
  EXPECT_EQ(
      KeySystemForSystemId({0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2, 0x4d, 0x02,
                            0xac, 0xe3, 0x3c, 0x1e, 0x52, 0xe2, 0xfb, 0x4b}),
      kClearKeyKeySystem);
  EXPECT_EQ(
      KeySystemForSystemId({0xe2, 0x71, 0x9d, 0x58, 0xa9, 0x85, 0xb3, 0xc9,
                            0x78, 0x1a, 0xb0, 0x30, 0xaf, 0x78, 0xd3, 0x0e}),
      kClearKeyKeySystem);
  EXPECT_FALSE(KeySystemForSystemId({}).has_value());
}

TEST(KeySystemSelectionTest, PreferencesComeFromSettings) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kWeb);
  const KeySystemPreferences defaults =
      KeySystemPreferencesFromSettings(store.TakeSnapshot());
  EXPECT_TRUE(defaults.preference.empty());
  EXPECT_EQ(defaults.video, Robustness::kNone);
  EXPECT_EQ(defaults.audio, Robustness::kNone);
  EXPECT_FALSE(defaults.allow_lower);
  EXPECT_EQ(defaults.persistent_state, Requirement::kOptional);
  EXPECT_EQ(defaults.distinctive_identifier, Requirement::kOptional);

  const auto layer = settings::Layer::kIntegrator;
  ASSERT_TRUE(store
                  .Set(layer, settings::kDrmKeySystemPreference,
                       std::vector<std::string>{"com.microsoft.playready"})
                  .ok());
  ASSERT_TRUE(store
                  .Set(layer, settings::kDrmRobustnessVideo,
                       std::string("hardware_all"))
                  .ok());
  ASSERT_TRUE(store
                  .Set(layer, settings::kDrmRobustnessAudio,
                       std::string("SW_SECURE_CRYPTO"))
                  .ok());
  ASSERT_TRUE(store.Set(layer, settings::kDrmRobustnessAllowLower, true).ok());
  ASSERT_TRUE(store
                  .Set(layer, settings::kDrmPersistentState,
                       settings::DrmPersistentState::kNotAllowed)
                  .ok());
  ASSERT_TRUE(store
                  .Set(layer, settings::kDrmDistinctiveIdentifier,
                       settings::DrmDistinctiveIdentifier::kRequired)
                  .ok());
  const KeySystemPreferences set =
      KeySystemPreferencesFromSettings(store.TakeSnapshot());
  EXPECT_EQ(set.preference,
            (std::vector<std::string>{"com.microsoft.playready"}));
  EXPECT_EQ(set.video, Robustness::kHardwareAll);
  EXPECT_EQ(set.audio, Robustness::kSoftwareCrypto);
  EXPECT_TRUE(set.allow_lower);
  EXPECT_EQ(set.persistent_state, Requirement::kNotAllowed);
  EXPECT_EQ(set.distinctive_identifier, Requirement::kRequired);
}

TEST(KeySystemSelectionTest, RobustnessParsesLevelsAndWidevineStrings) {
  EXPECT_EQ(ParseRobustness(""), Robustness::kNone);
  EXPECT_EQ(ParseRobustness("none"), Robustness::kNone);
  EXPECT_EQ(ParseRobustness("software_decode"), Robustness::kSoftwareDecode);
  EXPECT_EQ(ParseRobustness("hardware_crypto"), Robustness::kHardwareCrypto);
  EXPECT_EQ(ParseRobustness("HW_SECURE_DECODE"), Robustness::kHardwareDecode);
  EXPECT_EQ(ParseRobustness("HW_SECURE_ALL"), Robustness::kHardwareAll);
  EXPECT_FALSE(ParseRobustness("hw_secure_all").has_value());
  EXPECT_FALSE(ParseRobustness("SL3000").has_value());
}

TEST(KeySystemSelectionTest, UnknownRobustnessSettingsUseTheDefault) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kWeb);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kDrmRobustnessVideo, std::string("L1"))
                  .ok());
  EXPECT_EQ(KeySystemPreferencesFromSettings(store.TakeSnapshot()).video,
            Robustness::kNone);
}

TEST(KeySystemSelectionTest, RobustnessNamesMatchTheSettingValues) {
  EXPECT_EQ(RobustnessName(Robustness::kHardwareAll), "hardware_all");
  EXPECT_EQ(WidevineRobustness(Robustness::kSoftwareCrypto),
            "SW_SECURE_CRYPTO");
  EXPECT_EQ(WidevineRobustness(Robustness::kNone), "");
  EXPECT_EQ(RequirementName(Requirement::kNotAllowed), "not-allowed");
}

}
}
