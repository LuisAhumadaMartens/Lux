#include "umbra/manifest/protection.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"

namespace umbra::manifest {
namespace {

constexpr std::string_view kWidevinePssh =
    "AAAAOHBzc2gAAAAA7e+LqXnWSs6jyCfc1R0h7QAAABgSEKfmHDc+IZAzwhCR+"
    "mB787hI49yVmwY=";

std::vector<std::uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

KeyReference Key(KeyMethod method, KeySystem system, std::string uri) {
  KeyReference key;
  key.method = method;
  key.key_system = system;
  key.uri = std::move(uri);
  return key;
}

TEST(ProtectionTest, WrapsPlayReadyObjectInVersionZeroProtectionHeader) {
  const std::vector<std::uint8_t> object = Bytes("object");
  const auto box = PlayReadyHeaderBox(object);
  ASSERT_TRUE(box.has_value());
  ASSERT_EQ(box->size(), 38U);
  EXPECT_EQ(box->at(3), 38);
  EXPECT_EQ(ProtectionHeaderSystemId(*box), kPlayReadySystemId);
  EXPECT_EQ(std::vector<std::uint8_t>(box->end() - 6, box->end()), object);
  EXPECT_FALSE(PlayReadyHeaderBox({}).has_value());
}

TEST(ProtectionTest, RecognisesRegisteredSystemIdsIncludingClearKey) {
  EXPECT_TRUE(IsKnownSystemId(kWidevineSystemId));
  EXPECT_TRUE(IsKnownSystemId(kPlayReadySystemId));
  EXPECT_TRUE(IsKnownSystemId(kFairPlaySystemId));
  EXPECT_TRUE(IsKnownSystemId(kCommonSystemId));
  EXPECT_TRUE(IsKnownSystemId(kClearKeySystemId));
  EXPECT_FALSE(IsKnownSystemId(SystemId{}));
}

TEST(ProtectionTest, IgnoresSegmentEncryptionKeys) {
  const std::vector<KeyReference> keys = {
      Key(KeyMethod::kAes128, KeySystem::kIdentity, "https://k.test/key")};
  EXPECT_FALSE(ProtectionFromHlsKeys(keys).has_value());
  EXPECT_FALSE(ProtectionFromHlsKeys({}).has_value());
}

TEST(ProtectionTest, NormalisesSampleAesCtrKeysPerKeySystem) {
  KeyReference widevine =
      Key(KeyMethod::kSampleAesCtr, KeySystem::kWidevine,
          absl::StrCat("data:text/plain;base64,", kWidevinePssh));
  widevine.key_id = std::array<std::uint8_t, 16>{0xa7, 0xe6};
  const KeyReference playready =
      Key(KeyMethod::kSampleAesCtr, KeySystem::kPlayReady,
          "data:text/plain;charset=UTF-16;base64,b2JqZWN0");
  const std::vector<KeyReference> keys = {widevine, playready};
  const auto protection = ProtectionFromHlsKeys(keys);
  ASSERT_TRUE(protection.has_value());
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCenc);
  EXPECT_EQ(protection->default_key_id, widevine.key_id);
  ASSERT_EQ(protection->system_ids.size(), 2U);
  EXPECT_EQ(protection->system_ids[0], kWidevineSystemId);
  EXPECT_EQ(protection->system_ids[1], kPlayReadySystemId);
  ASSERT_EQ(protection->init_data.size(), 2U);
  std::string decoded;
  ASSERT_TRUE(absl::Base64Unescape(kWidevinePssh, &decoded));
  EXPECT_EQ(protection->init_data[0].data, Bytes(decoded));
  EXPECT_EQ(protection->init_data[1].data,
            *PlayReadyHeaderBox(Bytes("object")));
}

TEST(ProtectionTest, SampleAesMapsToCbcsWithFairPlayAndIdentityKeys) {
  const std::vector<KeyReference> keys = {
      Key(KeyMethod::kSampleAes, KeySystem::kFairPlay, "skd://key-1"),
      Key(KeyMethod::kSampleAes, KeySystem::kIdentity, "https://k.test/key"),
      Key(KeyMethod::kSampleAes, KeySystem::kUnknown, "https://k.test/other")};
  const auto protection = ProtectionFromHlsKeys(keys);
  ASSERT_TRUE(protection.has_value());
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCbcs);
  EXPECT_EQ(protection->key_uri, "https://k.test/key");
  ASSERT_EQ(protection->init_data.size(), 1U);
  EXPECT_EQ(protection->init_data[0].system_id, kFairPlaySystemId);
  EXPECT_EQ(protection->init_data[0].data, Bytes("skd://key-1"));
}

TEST(ProtectionTest, SkipsUnusableOrConflictingKeysWithoutFailing) {
  const std::vector<KeyReference> keys = {
      Key(KeyMethod::kSampleAes, KeySystem::kWidevine,
          "data:text/plain;base64,!!"),
      Key(KeyMethod::kSampleAes, KeySystem::kWidevine,
          "https://k.test/not-a-data-uri"),
      Key(KeyMethod::kSampleAes, KeySystem::kPlayReady,
          absl::StrCat("data:text/plain;base64,", kWidevinePssh)),
      Key(KeyMethod::kSampleAesCtr, KeySystem::kFairPlay, "skd://key-2")};
  const auto protection = ProtectionFromHlsKeys(keys);
  ASSERT_TRUE(protection.has_value());
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCbcs);
  EXPECT_TRUE(protection->init_data.empty());
  EXPECT_TRUE(protection->system_ids.empty());
}

TEST(ProtectionTest, HlsParserReadsKeyIdAndIgnoresAnInvalidOne) {
  const auto parsed = ParseHlsMediaPlaylist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"skd://a\","
      "KEYFORMAT=\"com.apple.streamingkeydelivery\","
      "KEYID=0x00112233445566778899aabbccddeeff\n"
      "#EXTINF:2,\na.m4s\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"skd://b\","
      "KEYFORMAT=\"com.apple.streamingkeydelivery\",KEYID=0x12\n"
      "#EXTINF:2,\nb.m4s\n#EXT-X-ENDLIST\n");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const auto& keys = parsed->index->KeyReferences();
  ASSERT_EQ(keys.size(), 2U);
  ASSERT_TRUE(keys[0].key_id.has_value());
  EXPECT_EQ(keys[0].key_id->at(0), 0x00);
  EXPECT_EQ(keys[0].key_id->at(15), 0xff);
  EXPECT_FALSE(keys[1].key_id.has_value());
}

TEST(ProtectionTest, HlsMultivariantAppliesSessionKeysToMediaSets) {
  const auto parsed = ParseHlsPlaylist(absl::StrCat(
      "#EXTM3U\n"
      "#EXT-X-SESSION-KEY:METHOD=SAMPLE-AES-CTR,URI=\"data:text/plain;base64,",
      kWidevinePssh,
      "\",KEYFORMAT=\"urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed\"\n"
      "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
      "LANGUAGE=\"en\",URI=\"subs.m3u8\"\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=1000000,CODECS=\"avc1.64001f\","
      "SUBTITLES=\"subs\"\nvideo.m3u8\n"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->periods.size(), 1U);
  bool saw_video = false;
  for (const auto& set : parsed->periods[0]->switching_sets) {
    if (set->type == penumbra::StreamType::kText) {
      EXPECT_FALSE(set->protection.has_value());
      continue;
    }
    saw_video = true;
    ASSERT_TRUE(set->protection.has_value());
    EXPECT_EQ(set->protection->scheme, penumbra::EncryptionScheme::kCenc);
  }
  EXPECT_TRUE(saw_video);
}

TEST(ProtectionTest, HlsMediaPlaylistCarriesSampleKeyProtection) {
  const auto parsed = ParseHlsPlaylist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"skd://a\","
      "KEYFORMAT=\"com.apple.streamingkeydelivery\"\n"
      "#EXTINF:2,\na.m4s\n#EXT-X-ENDLIST\n");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->periods.size(), 1U);
  ASSERT_EQ(parsed->periods[0]->switching_sets.size(), 1U);
  const auto& protection = parsed->periods[0]->switching_sets[0]->protection;
  ASSERT_TRUE(protection.has_value());
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCbcs);
}

TEST(ProtectionTest, DashBuildsPlayReadyInitDataFromProObject) {
  const auto parsed = ParseDashMpd(R"(
    <MPD type="static" mediaPresentationDuration="PT1S"
        xmlns:mspr="urn:microsoft:playready" xmlns:dashif="https://dashif.org/CPS">
      <Period id="p" duration="PT1S"><AdaptationSet id="a" mimeType="video/mp4">
        <ContentProtection schemeIdUri="urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95">
          <mspr:pro>b2JqZWN0</mspr:pro>
        </ContentProtection>
        <ContentProtection schemeIdUri="urn:uuid:e2719d58-a985-b3c9-781a-b030af78d30e">
          <dashif:laurl>https://licence.test/clearkey</dashif:laurl>
        </ContentProtection>
        <Representation id="r" bandwidth="100"><SegmentBase/></Representation>
      </AdaptationSet></Period>
    </MPD>)");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const auto& protection = parsed->periods[0]->switching_sets[0]->protection;
  ASSERT_TRUE(protection.has_value());
  ASSERT_EQ(protection->system_ids.size(), 2U);
  EXPECT_EQ(protection->system_ids[0], kPlayReadySystemId);
  EXPECT_EQ(protection->system_ids[1], kClearKeySystemId);
  ASSERT_EQ(protection->init_data.size(), 1U);
  EXPECT_EQ(protection->init_data[0].data,
            *PlayReadyHeaderBox(Bytes("object")));
  EXPECT_EQ(protection->key_uri, "https://licence.test/clearkey");
}

TEST(ProtectionTest, DashPrefersPlayReadyPsshAndSkipsAnInvalidProObject) {
  const auto box = PlayReadyHeaderBox(Bytes("from-pssh"));
  const std::string pssh = absl::Base64Escape(std::string_view(
      reinterpret_cast<const char*>(box->data()), box->size()));
  const auto parsed = ParseDashMpd(absl::StrCat(R"(
    <MPD type="static" mediaPresentationDuration="PT1S">
      <Period id="p" duration="PT1S"><AdaptationSet id="a" mimeType="video/mp4">
        <ContentProtection schemeIdUri="urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95">
          <cenc:pssh>)",
                                                pssh, R"(</cenc:pssh>
          <mspr:pro>b2JqZWN0</mspr:pro>
        </ContentProtection>
        <Representation id="r1" bandwidth="100"><SegmentBase/></Representation>
      </AdaptationSet>
      <AdaptationSet id="b" mimeType="audio/mp4">
        <ContentProtection schemeIdUri="urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95">
          <mspr:pro>%%%</mspr:pro>
        </ContentProtection>
        <Representation id="r2" bandwidth="100"><SegmentBase/></Representation>
      </AdaptationSet></Period>
    </MPD>)"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const auto& video = parsed->periods[0]->switching_sets[0]->protection;
  ASSERT_TRUE(video.has_value());
  ASSERT_EQ(video->init_data.size(), 1U);
  EXPECT_EQ(video->init_data[0].data, *box);
  const auto& audio = parsed->periods[0]->switching_sets[1]->protection;
  ASSERT_TRUE(audio.has_value());
  EXPECT_TRUE(audio->init_data.empty());
}

}
}
