#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/dash_url_param.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

constexpr std::string_view kLivesimUrl =
    "http://localhost:8899/livesim2/sgai_p60:20/testpic_2s/"
    "Manifest.mpd?sessionId=a&interests=travel";

std::string ReadFixture(std::string_view name) {
  std::ifstream file(std::string(LUX_MANIFEST_FIXTURE_DIR) + "/" +
                     std::string(name));
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::optional<std::string> State(std::string_view name) {
  if (name == "urn:mpeg:dash:state:execution-delta#29953565") {
    return "0";
  }
  if (name == "urn:mpeg:dash:state:expected-duration#29953565") {
    return "20";
  }
  if (name == "urn:mpeg:dash:state:execution-count#29953565") {
    return "0";
  }
  return std::nullopt;
}

TEST(DashSgaiTest, ReadsLivesimReplaceEventsAsAdBreaks) {
  const auto parsed =
      ParseDashMpd(ReadFixture("livesim2-sgai.mpd"), kLivesimUrl);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 3U);
  const AdBreak& first = parsed->ad_breaks[0];
  EXPECT_EQ(first.id, "29953565");
  EXPECT_EQ(first.start, MediaTime::FromSeconds(1797213840));
  EXPECT_EQ(first.duration, TimeDelta::FromSeconds(20));
  ASSERT_TRUE(first.alternative_mpd.has_value());
  const DashAlternativeMpdReplace& replace = *first.alternative_mpd;
  EXPECT_EQ(replace.uri,
            "http://localhost:8899/sgai/ads.mpd?break=29953565&dur=20");
  EXPECT_EQ(replace.earliest_resolution_offset, TimeDelta::FromSeconds(60));
  EXPECT_EQ(replace.max_duration, TimeDelta::FromSeconds(20));
  EXPECT_FALSE(replace.return_offset.has_value());
  EXPECT_FALSE(replace.skip_after.has_value());
  EXPECT_TRUE(replace.execute_once);
  EXPECT_TRUE(replace.clip);
  EXPECT_TRUE(replace.unsupported.empty());
  ASSERT_TRUE(replace.request_param.has_value());
  EXPECT_TRUE(replace.request_param->use_mpd_url_query);
  EXPECT_TRUE(replace.request_param->AppliesTo("altmpd"));
  EXPECT_FALSE(replace.request_param->AppliesTo("segment"));
  EXPECT_TRUE(parsed->dash_callbacks.empty());
}

TEST(DashSgaiTest, BuildsTheLivesimAdRequestWithStateAndSession) {
  const auto parsed =
      ParseDashMpd(ReadFixture("livesim2-sgai.mpd"), kLivesimUrl);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const DashAlternativeMpdReplace& replace =
      *parsed->ad_breaks[0].alternative_mpd;
  EXPECT_EQ(DashRequestUri(replace.uri, replace.request_param, "altmpd",
                           kLivesimUrl, State),
            "http://localhost:8899/sgai/ads.mpd?break=29953565&dur=20"
            "&prta_29953565=0&apda_29953565=20&count_29953565=0"
            "&prta_29953566=&apda_29953566=&count_29953566="
            "&prta_29953567=&apda_29953567=&count_29953567="
            "&sessionId=a&interests=travel");
}

TEST(DashSgaiTest, ReadsReplaceAttributesAndRecordsUnsupportedOnes) {
  constexpr std::string_view xml =
      "<MPD type='static' mediaPresentationDuration='PT60S'>"
      "<Period id='p' duration='PT60S'>"
      "<EventStream schemeIdUri='urn:mpeg:dash:event:alternativeMPD:replace:"
      "2025' timescale='10' presentationTimeOffset='50'>"
      "<Event presentationTime='150' duration='100' id='7'>"
      "<ReplacePresentation uri='ads/pod.mpd' earliestResolutionTimeOffset="
      "'40' maxDuration='80' returnOffset='90' skipAfter='PT5S' "
      "clip='false' noJump='2' serviceDescriptionId='1'>"
      "<SupplementalProperty schemeIdUri='urn:example'/>"
      "</ReplacePresentation></Event>"
      "<Event presentationTime='400' id='8'/>"
      "</EventStream>"
      "<AdaptationSet mimeType='video/mp4' codecs='avc1.64001f'>"
      "<Representation id='v' bandwidth='1000'><SegmentTemplate "
      "media='$Number$.m4s' duration='2'/></Representation>"
      "</AdaptationSet></Period></MPD>";
  const auto parsed = ParseDashMpd(xml, "https://cdn.test/live/main.mpd");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 2U);
  const AdBreak& ad = parsed->ad_breaks[0];
  EXPECT_EQ(ad.start, MediaTime::FromSeconds(10));
  ASSERT_TRUE(ad.alternative_mpd.has_value());
  const DashAlternativeMpdReplace& replace = *ad.alternative_mpd;
  EXPECT_EQ(replace.uri, "https://cdn.test/live/ads/pod.mpd");
  EXPECT_EQ(replace.earliest_resolution_offset, TimeDelta::FromSeconds(4));
  EXPECT_EQ(replace.max_duration, TimeDelta::FromSeconds(8));
  EXPECT_EQ(replace.return_offset, TimeDelta::FromSeconds(9));
  EXPECT_EQ(replace.skip_after, TimeDelta::FromSeconds(5));
  EXPECT_FALSE(replace.clip);
  EXPECT_FALSE(replace.execute_once);
  EXPECT_FALSE(replace.request_param.has_value());
  EXPECT_EQ(replace.unsupported,
            (std::vector<std::string>{"noJump", "serviceDescriptionId",
                                      "SupplementalProperty"}));
  ASSERT_TRUE(parsed->ad_breaks[1].alternative_mpd.has_value());
  EXPECT_TRUE(parsed->ad_breaks[1].alternative_mpd->uri.empty());
}

TEST(DashSgaiTest, KeepsTheContentWhenAReplaceDurationIsNegative) {
  constexpr std::string_view xml =
      "<MPD type='static' mediaPresentationDuration='PT10S'><Period "
      "duration='PT10S'><EventStream schemeIdUri='urn:mpeg:dash:event:"
      "alternativeMPD:replace:2025'><Event presentationTime='1'>"
      "<ReplacePresentation uri='https://a.test/x.mpd' maxDuration='-1'/>"
      "</Event></EventStream>"
      "<AdaptationSet mimeType='video/mp4' codecs='avc1.64001f'>"
      "<Representation id='v' bandwidth='1000'><SegmentTemplate "
      "media='$Number$.m4s' duration='2'/></Representation>"
      "</AdaptationSet></Period></MPD>";
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  ASSERT_TRUE(parsed->ad_breaks[0].alternative_mpd.has_value());
  const DashAlternativeMpdReplace& replace =
      *parsed->ad_breaks[0].alternative_mpd;
  EXPECT_TRUE(replace.uri.empty());
  EXPECT_EQ(replace.unsupported,
            (std::vector<std::string>{"invalid maxDuration"}));
}

TEST(DashSgaiTest, CallbackEventsAreBeaconsNotAdBreaks) {
  constexpr std::string_view xml =
      "<MPD type='static' mediaPresentationDuration='PT10S'><Period "
      "duration='PT10S'><EventStream schemeIdUri='urn:mpeg:dash:event:"
      "callback:2015' value='1' timescale='1000'>"
      "<Event presentationTime='2500' id='q1'> beacon/q1 </Event>"
      "<RequestParam queryTemplate='s=$query:s$' useMPDUrlQuery='true' "
      "includeInRequests='callback'/></EventStream>"
      "<AdaptationSet mimeType='video/mp4' codecs='avc1.64001f'>"
      "<Representation id='v' bandwidth='1000'><SegmentTemplate "
      "media='$Number$.m4s' duration='2'/></Representation>"
      "</AdaptationSet></Period></MPD>";
  const auto parsed = ParseDashMpd(xml, "https://cdn.test/a/main.mpd?s=9");
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->ad_breaks.empty());
  ASSERT_EQ(parsed->dash_callbacks.size(), 1U);
  const DashCallbackEvent& callback = parsed->dash_callbacks[0];
  EXPECT_EQ(callback.id, "q1");
  EXPECT_EQ(callback.time, MediaTime::FromMilliseconds(2500));
  EXPECT_EQ(callback.uri, "https://cdn.test/a/beacon/q1");
  EXPECT_EQ(DashRequestUri(callback.uri, callback.request_param, "callback",
                           "https://cdn.test/a/main.mpd?s=9", nullptr),
            "https://cdn.test/a/beacon/q1?s=9");
}

TEST(DashSgaiTest, ReadsTheLivesimListMpd) {
  constexpr std::string_view kListUrl =
      "http://localhost:8899/sgai/ads.mpd?break=29953565&dur=20&sessionId=a";
  const auto list =
      ParseDashListMpd(ReadFixture("livesim2-sgai-list.mpd"), kListUrl);
  ASSERT_TRUE(list.ok()) << list.status();
  EXPECT_TRUE(list->warnings.empty());
  ASSERT_EQ(list->periods.size(), 2U);
  const DashListPeriod& first = list->periods[0];
  EXPECT_EQ(first.id, "1");
  EXPECT_EQ(first.imported_mpd,
            "http://localhost:8899/vod/ads/train_ad/manifest.mpd");
  EXPECT_EQ(first.earliest_resolution_offset, TimeDelta::Zero());
  EXPECT_FALSE(first.duration.is_finite());
  ASSERT_EQ(first.callbacks.size(), 5U);
  EXPECT_EQ(first.callbacks[2].time, MediaTime::FromSeconds(5));
  EXPECT_EQ(first.callbacks[4].uri,
            "http://localhost:8899/sgai/beacon/train_ad/complete");
  EXPECT_EQ(
      DashRequestUri(first.callbacks[0].uri, first.callbacks[0].request_param,
                     "callback", kListUrl, nullptr),
      "http://localhost:8899/sgai/beacon/train_ad/impression"
      "?sessionId=a&sid=&break=29953565");
  EXPECT_EQ(list->periods[1].imported_mpd,
            "http://localhost:8899/vod/ads/gotland_runt_ad/manifest.mpd");
}

TEST(DashSgaiTest, ListMpdNeedsTheListTypeAndSkipsPeriodsWithoutAnImport) {
  EXPECT_FALSE(ParseDashListMpd("<MPD type='static'/>", "").ok());
  EXPECT_FALSE(ParseDashListMpd("<Period/>", "").ok());
  const auto list = ParseDashListMpd(
      "<MPD type='list'><Period id='a' duration='PT15S'>"
      "<ImportedMPD earliestResolutionTimeOffset='1.5'>ad.mpd</ImportedMPD>"
      "</Period><Period id='b'/></MPD>",
      "https://ads.test/pods/list.mpd");
  ASSERT_TRUE(list.ok()) << list.status();
  ASSERT_EQ(list->periods.size(), 1U);
  EXPECT_EQ(list->periods[0].imported_mpd, "https://ads.test/pods/ad.mpd");
  EXPECT_EQ(list->periods[0].duration, TimeDelta::FromSeconds(15));
  EXPECT_EQ(list->periods[0].earliest_resolution_offset,
            TimeDelta::FromMilliseconds(1500));
  EXPECT_EQ(list->warnings.size(), 1U);
  EXPECT_FALSE(ParseDashListMpd("<MPD type='list'><Period><ImportedMPD "
                                "earliestResolutionTimeOffset='-1'>a.mpd"
                                "</ImportedMPD></Period></MPD>",
                                "")
                   .ok());
  EXPECT_FALSE(ParseDashListMpd("<MPD type='list'/>", "", 4).ok());
}

TEST(DashQueryTemplateTest, ExpandsIdentifiersAndEscapes) {
  DashRequestParam param;
  param.query_template =
      "a=$query:a$&b=$querypart$&c=$$&d=$header:x$&e=$query:z$&";
  param.use_mpd_url_query = true;
  EXPECT_EQ(
      ExpandDashQueryTemplate(param, "https://h.test/m.mpd?a=1&k=2#f", nullptr),
      "a=1&b=a=1&k=2&c=$&d=&e=");
  param.use_mpd_url_query = false;
  EXPECT_EQ(ExpandDashQueryTemplate(param, "https://h.test/m.mpd?a=1", nullptr),
            "a=&b=&c=$&d=&e=");
  param.query_template = "x=$unterminated";
  EXPECT_EQ(ExpandDashQueryTemplate(param, "", nullptr), "x=$unterminated");
}

TEST(DashQueryTemplateTest, AppendsQueriesBeforeTheFragment) {
  EXPECT_EQ(AppendDashQuery("https://h.test/a", "x=1"), "https://h.test/a?x=1");
  EXPECT_EQ(AppendDashQuery("https://h.test/a?y=2", "x=1"),
            "https://h.test/a?y=2&x=1");
  EXPECT_EQ(AppendDashQuery("https://h.test/a?", "x=1"),
            "https://h.test/a?x=1");
  EXPECT_EQ(AppendDashQuery("https://h.test/a#t=5", "x=1"),
            "https://h.test/a?x=1#t=5");
  EXPECT_EQ(AppendDashQuery("https://h.test/a", ""), "https://h.test/a");
}

TEST(DashQueryTemplateTest, ParamsApplyOnlyToTheirRequests) {
  DashRequestParam param;
  EXPECT_TRUE(param.AppliesTo("segment"));
  EXPECT_FALSE(param.AppliesTo("altmpd"));
  param.include_in_requests = {"mpd", "altmpd"};
  EXPECT_TRUE(param.AppliesTo("altmpd"));
  EXPECT_FALSE(param.AppliesTo("segment"));
  param.query_template = "k=v";
  EXPECT_EQ(DashRequestUri("https://h.test/a", param, "callback", "", nullptr),
            "https://h.test/a");
  EXPECT_EQ(DashRequestUri("https://h.test/a", param, "altmpd", "", nullptr),
            "https://h.test/a?k=v");
}

}
}
