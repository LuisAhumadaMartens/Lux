#include "umbra/ads/interstitial_asset_list.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

using penumbra::TimeDelta;

constexpr std::string_view kSpecExample = R"({
  "ASSETS": [
    {"URI" : "http://example.com/ad1.m3u8", "DURATION" : 15},
    {"URI" : "http://example.com/ad2.m3u8", "DURATION" : 15}
  ],
  "SKIP-CONTROL": {"OFFSET": 5, "DURATION": 20}
})";

InterstitialAssetList MustParse(std::string_view json) {
  auto parsed = ParseInterstitialAssetList(json);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() ? *parsed : InterstitialAssetList{};
}

TEST(InterstitialAssetListTest, ParsesTheSpecificationExample) {
  const InterstitialAssetList list = MustParse(kSpecExample);
  ASSERT_EQ(list.assets.size(), 2U);
  EXPECT_EQ(list.assets[0].uri, "http://example.com/ad1.m3u8");
  EXPECT_EQ(list.assets[0].duration, TimeDelta::FromSeconds(15));
  EXPECT_EQ(list.assets[1].uri, "http://example.com/ad2.m3u8");
  EXPECT_EQ(list.TotalDuration(), TimeDelta::FromSeconds(30));
  ASSERT_TRUE(list.skip_control.has_value());
  EXPECT_EQ(list.skip_control->offset, TimeDelta::FromSeconds(5));
  EXPECT_EQ(list.skip_control->duration, TimeDelta::FromSeconds(20));
  EXPECT_FALSE(list.skip_control->label_id.has_value());
  EXPECT_TRUE(list.warnings.empty());
}

TEST(InterstitialAssetListTest, AcceptsAnEmptyAssetArray) {
  const InterstitialAssetList list = MustParse(R"({"ASSETS": []})");
  EXPECT_TRUE(list.assets.empty());
  EXPECT_FALSE(list.skip_control.has_value());
  EXPECT_EQ(list.TotalDuration(), TimeDelta::Zero());
}

TEST(InterstitialAssetListTest, ReadsDecimalDurationsExactlyToMicroseconds) {
  const InterstitialAssetList list = MustParse(R"({"ASSETS": [
    {"URI": "https://a.test/1", "DURATION": 15.25},
    {"URI": "https://a.test/2", "DURATION": 0.000001},
    {"URI": "https://a.test/3", "DURATION": 1.5e1},
    {"URI": "https://a.test/4", "DURATION": 2E-1},
    {"URI": "https://a.test/5", "DURATION": 0.0000004},
    {"URI": "https://a.test/6", "DURATION": 0.0000005},
    {"URI": "https://a.test/7", "DURATION": 3.14159265358979323846264338}
  ]})");
  ASSERT_EQ(list.assets.size(), 7U);
  EXPECT_EQ(list.assets[0].duration, TimeDelta::FromMicroseconds(15'250'000));
  EXPECT_EQ(list.assets[1].duration, TimeDelta::FromMicroseconds(1));
  EXPECT_EQ(list.assets[2].duration, TimeDelta::FromSeconds(15));
  EXPECT_EQ(list.assets[3].duration, TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(list.assets[4].duration, TimeDelta::Zero());
  EXPECT_EQ(list.assets[5].duration, TimeDelta::FromMicroseconds(1));
  EXPECT_EQ(list.assets[6].duration, TimeDelta::FromMicroseconds(3'141'593));
}

TEST(InterstitialAssetListTest, SkipsEntriesThatBreakTheMandatoryRules) {
  const InterstitialAssetList list = MustParse(R"({"ASSETS": [
    {"URI": "https://a.test/ok", "DURATION": 5},
    {"DURATION": 5},
    {"URI": "/relative.m3u8", "DURATION": 5},
    {"URI": "ftp://a.test/x", "DURATION": 5},
    {"URI": "https://a.test/no-duration"},
    {"URI": "https://a.test/negative", "DURATION": -1},
    {"URI": "https://a.test/text", "DURATION": "5"},
    {"URI": "https://a.test/huge", "DURATION": 1e30},
    "not an object",
    {"URI": 7, "DURATION": 5},
    {"URI": "HTTPS://A.TEST/UPPER", "DURATION": 6}
  ]})");
  ASSERT_EQ(list.assets.size(), 2U);
  EXPECT_EQ(list.assets[0].uri, "https://a.test/ok");
  EXPECT_EQ(list.assets[1].uri, "HTTPS://A.TEST/UPPER");
  EXPECT_EQ(list.warnings.size(), 9U);
}

TEST(InterstitialAssetListTest, IgnoresUnknownMembersAtEveryLevel) {
  const InterstitialAssetList list = MustParse(R"({
    "VERSION": 2, "EXTRA": {"a": [1, 2, {"b": null}], "c": true},
    "ASSETS": [{"URI": "https://a.test/1", "DURATION": 1, "TITLE": "x",
                "TRACKING": {"deep": [[], {}]}}],
    "SKIP-CONTROL": {"OFFSET": 1, "UNKNOWN": [false]}
  })");
  ASSERT_EQ(list.assets.size(), 1U);
  EXPECT_EQ(list.skip_control->offset, TimeDelta::FromSeconds(1));
}

TEST(InterstitialAssetListTest, DecodesEscapesAndSurrogatePairs) {
  const InterstitialAssetList list = MustParse(
      R"({"ASSETS": [{"URI": "https://a.test/a\/b?x=é😀",)"
      R"( "DURATION": 1}], "SKIP-CONTROL": {"LABEL-ID": "Exit\tLabel"}})");
  ASSERT_EQ(list.assets.size(), 1U);
  EXPECT_EQ(list.assets[0].uri,
            "https://a.test/a/b?x=\xc3\xa9\xf0\x9f\x98\x80");
  EXPECT_EQ(list.skip_control->label_id, "Exit\tLabel");
}

TEST(InterstitialAssetListTest, AcceptsAByteOrderMarkAndSurroundingSpace) {
  const std::string json =
      std::string("\xef\xbb\xbf \n") + R"({"ASSETS": []})" + " \r\n";
  EXPECT_TRUE(ParseInterstitialAssetList(json).ok());
}

TEST(InterstitialAssetListTest, WarnsAboutMalformedSkipControlFields) {
  const InterstitialAssetList list = MustParse(R"({"ASSETS": [],
    "SKIP-CONTROL": {"OFFSET": "soon", "DURATION": -3, "LABEL-ID": 4}})");
  ASSERT_TRUE(list.skip_control.has_value());
  EXPECT_EQ(*list.skip_control, InterstitialSkipControl());
  EXPECT_EQ(list.warnings.size(), 3U);
  const InterstitialAssetList scalar =
      MustParse(R"({"ASSETS": [], "SKIP-CONTROL": 5})");
  EXPECT_FALSE(scalar.skip_control.has_value());
  EXPECT_EQ(scalar.warnings.size(), 1U);
}

TEST(InterstitialAssetListTest, RejectsDocumentsThatAreNotAssetLists) {
  for (const std::string_view json : {
           "",
           "[]",
           "{}",
           R"({"ASSETS": {}})",
           R"({"ASSETS": 4})",
           R"({"ASSETS": [], "ASSETS": []})",
           R"({"ASSETS": [], "SKIP-CONTROL": {}, "SKIP-CONTROL": {}})",
           R"({"ASSETS": []} trailing)",
           R"({"ASSETS": [})",
           R"({"ASSETS": [] "X": 1})",
           R"({"ASSETS": [{"URI": "https://a.test/1" "DURATION": 1}]})",
           R"({"ASSETS": [{"URI": "https://a.test/1", "DURATION": 01}]})",
           R"({"ASSETS": [{"URI": "https://a.test/1", "DURATION": 1.}]})",
           R"({"ASSETS": [{"URI": "https://a.test/1", "DURATION": 1e}]})",
           R"({"ASSETS": [{"URI": "https://a.test/1", "DURATION": -}]})",
           R"({"ASSETS": [{"URI": "https://a.test/\x", "DURATION": 1}]})",
           R"({"ASSETS": [{"URI": "https://a.test/\ud800", "DURATION": 1}]})",
           R"({"ASSETS": [{"URI": "https://a.test/\udc00", "DURATION": 1}]})",
           R"({"ASSETS": [{"URI": "https://a.test/\u12", "DURATION": 1}]})",
           R"({"ASSETS": [{"URI": "unterminated)",
           R"({"ASSETS": [], "X": nul})",
       }) {
    const auto parsed = ParseInterstitialAssetList(json);
    EXPECT_FALSE(parsed.ok()) << json;
    if (!parsed.ok()) {
      EXPECT_EQ(parsed.status().code(), absl::StatusCode::kInvalidArgument)
          << json;
    }
  }
}

TEST(InterstitialAssetListTest, RejectsControlCharactersInStrings) {
  const std::string json =
      std::string(R"({"ASSETS": [{"URI": "https://a.test/)") + '\n' +
      R"(", "DURATION": 1}]})";
  EXPECT_FALSE(ParseInterstitialAssetList(json).ok());
}

TEST(InterstitialAssetListTest, BoundsNestingSizeAndAssetCount) {
  std::string deep = R"({"ASSETS": [], "X": )";
  for (int i = 0; i < 64; ++i) {
    deep += "[";
  }
  for (int i = 0; i < 64; ++i) {
    deep += "]";
  }
  deep += "}";
  EXPECT_FALSE(ParseInterstitialAssetList(deep).ok());

  InterstitialAssetListOptions small;
  small.max_bytes = 16;
  EXPECT_FALSE(ParseInterstitialAssetList(kSpecExample, small).ok());

  InterstitialAssetListOptions one;
  one.max_assets = 1;
  const auto limited = ParseInterstitialAssetList(kSpecExample, one);
  ASSERT_TRUE(limited.ok());
  EXPECT_EQ(limited->assets.size(), 1U);
  EXPECT_EQ(limited->warnings.size(), 1U);
}

TEST(InterstitialAssetListTest, SettingsSetTheRequestTimeout) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  EXPECT_EQ(InterstitialAssetListOptionsFrom(store).timeout,
            TimeDelta::FromMilliseconds(5000));
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsInterstitialsAssetListTimeoutMs, 12000)
                  .ok());
  EXPECT_EQ(InterstitialAssetListOptionsFrom(store).timeout,
            TimeDelta::FromSeconds(12));
  EXPECT_FALSE(store
                   .Set(settings::Layer::kIntegrator,
                        settings::kAdsInterstitialsAssetListTimeoutMs, 999)
                   .ok());
}

TEST(InterstitialQueryTest, AddsTheThreeParametersInOrder) {
  InterstitialRequestContext context;
  context.interstitial_id = "ad1";
  context.primary_id = "session-9";
  context.start_offset = TimeDelta::FromMilliseconds(2500);
  EXPECT_EQ(AddInterstitialQuery("https://a.test/list.json", context),
            "https://a.test/list.json?_HLS_interstitial_id=ad1"
            "&_HLS_primary_id=session-9&_HLS_start_offset=2.5");
}

TEST(InterstitialQueryTest, AppendsToAnExistingQueryAndKeepsTheFragment) {
  InterstitialRequestContext context;
  context.interstitial_id = "ad1";
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a?x=1#frag", context),
            "https://a.test/a?x=1&_HLS_interstitial_id=ad1#frag");
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a?", context),
            "https://a.test/a?_HLS_interstitial_id=ad1");
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a?x=1&", context),
            "https://a.test/a?x=1&_HLS_interstitial_id=ad1");
}

TEST(InterstitialQueryTest, PercentEncodesValuesAndKeepsUnreservedBytes) {
  InterstitialRequestContext context;
  context.interstitial_id = "a b&c=d/é~_-.";
  EXPECT_EQ(AddInterstitialQuery("https://a.test/", context),
            "https://a.test/?_HLS_interstitial_id=a%20b%26c%3Dd%2F%C3%A9~_-.");
}

TEST(InterstitialQueryTest, LeavesParametersTheUriAlreadyCarries) {
  InterstitialRequestContext context;
  context.interstitial_id = "ad1";
  context.primary_id = "p";
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a?_HLS_interstitial_id=own",
                                 context),
            "https://a.test/a?_HLS_interstitial_id=own&_HLS_primary_id=p");
}

TEST(InterstitialQueryTest, OmitsEmptyValuesAndFormatsOffsetsAsSeconds) {
  InterstitialRequestContext context;
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a", context),
            "https://a.test/a");
  struct Case {
    TimeDelta offset;
    std::string expected;
  };
  const std::array<Case, 6> cases = {{
      {.offset = TimeDelta::Zero(), .expected = "0"},
      {.offset = TimeDelta::FromSeconds(7), .expected = "7"},
      {.offset = TimeDelta::FromMicroseconds(7'250'000), .expected = "7.25"},
      {.offset = TimeDelta::FromMicroseconds(7'001'000), .expected = "7.001"},
      {.offset = TimeDelta::FromMicroseconds(1'999'600), .expected = "2"},
      {.offset = TimeDelta::FromMicroseconds(-5), .expected = "0"},
  }};
  for (const Case& test : cases) {
    context.start_offset = test.offset;
    EXPECT_EQ(AddInterstitialQuery("https://a.test/a", context),
              "https://a.test/a?_HLS_start_offset=" + test.expected);
  }
  context.start_offset = TimeDelta::Unknown();
  EXPECT_EQ(AddInterstitialQuery("https://a.test/a", context),
            "https://a.test/a");
}

TEST(InterstitialSkipControlTest, AssetListOverridesTheDateRangeAttributes) {
  manifest::HlsInterstitial interstitial;
  interstitial.skip_control_offset = TimeDelta::FromSeconds(2);
  interstitial.skip_control_duration = TimeDelta::FromSeconds(5);
  interstitial.skip_control_label_id = "Exit-Label";
  const InterstitialSkipControl attributes =
      ResolveSkipControl(interstitial, std::nullopt);
  EXPECT_EQ(attributes.offset, TimeDelta::FromSeconds(2));
  EXPECT_EQ(attributes.duration, TimeDelta::FromSeconds(5));
  EXPECT_EQ(attributes.label_id, "Exit-Label");

  const InterstitialAssetList list = MustParse(kSpecExample);
  const InterstitialSkipControl merged =
      ResolveSkipControl(interstitial, list.skip_control);
  EXPECT_EQ(merged.offset, TimeDelta::FromSeconds(5));
  EXPECT_EQ(merged.duration, TimeDelta::FromSeconds(20));
  EXPECT_EQ(merged.label_id, "Exit-Label");

  EXPECT_EQ(ResolveSkipControl(manifest::HlsInterstitial(), std::nullopt),
            InterstitialSkipControl());
}

}
}
