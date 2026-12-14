#include "umbra/ads/interstitial_schedule.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/refresh.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

using manifest::Presentation;
using penumbra::MediaTime;
using penumbra::TimeDelta;

struct Expected {
  std::string id;
  InterstitialPlacement placement;
  MediaTime start;
  MediaTime resolve_at;
  MediaTime resume_at;
};

void ExpectSchedule(const InterstitialSchedule& schedule,
                    const std::vector<Expected>& expected) {
  ASSERT_EQ(schedule.entries.size(), expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const ScheduledInterstitial& entry = schedule.entries[i];
    EXPECT_EQ(entry.ad_break.id, expected[i].id) << i;
    EXPECT_EQ(entry.placement, expected[i].placement) << i;
    EXPECT_EQ(entry.start, expected[i].start) << i;
    EXPECT_EQ(entry.resolve_at, expected[i].resolve_at) << i;
    EXPECT_EQ(entry.resume_at, expected[i].resume_at) << i;
  }
}

Presentation Parse(std::string_view playlist) {
  auto parsed = manifest::ParseHlsPlaylist(playlist);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() ? *std::move(parsed) : Presentation{};
}

InterstitialSchedule Schedule(const Presentation& presentation,
                              const InterstitialScheduleOptions& options) {
  const std::vector<manifest::HlsInterstitialPreload> none;
  return ScheduleInterstitials(presentation.ad_breaks,
                               presentation.hls.has_value()
                                   ? presentation.hls->interstitial_preloads
                                   : none,
                               options);
}

constexpr std::string_view kVod =
    "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
    "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
    "#EXT-X-DATERANGE:ID=\"post\",CLASS=\"com.apple.hls.interstitial\","
    "START-DATE=\"2024-01-01T00:00:00.000Z\",CUE=\"POST\","
    "X-ASSET-URI=\"post.m3u8\"\n"
    "#EXT-X-DATERANGE:ID=\"pre\",CLASS=\"com.apple.hls.interstitial\","
    "START-DATE=\"2024-01-01T00:00:00.000Z\",CUE=\"PRE\",DURATION=5,"
    "X-ASSET-URI=\"pre.m3u8\",X-RESUME-OFFSET=0\n"
    "#EXT-X-DATERANGE:ID=\"late\",CLASS=\"com.apple.hls.interstitial\","
    "START-DATE=\"2024-01-01T00:00:25.000Z\",DURATION=10,"
    "X-ASSET-LIST=\"late.json\"\n"
    "#EXT-X-DATERANGE:ID=\"early\",CLASS=\"com.apple.hls.interstitial\","
    "START-DATE=\"2024-01-01T00:00:04.000Z\",DURATION=15,"
    "X-ASSET-URI=\"early.m3u8\",X-RESUME-OFFSET=2,CUE=\"ONCE\"\n"
    "#EXT-X-DATERANGE:ID=\"warm\",CLASS=\"com.apple.hls.preload\","
    "START-DATE=\"2024-01-01T00:00:08.000Z\",DURATION=4,"
    "X-URI=\"late.json\",X-TARGET-ID=\"late\"\n"
    "#EXTINF:10,\na.ts\n#EXTINF:10,\nb.ts\n#EXTINF:10,\nc.ts\n"
    "#EXT-X-ENDLIST\n";

TEST(InterstitialScheduleTest, SchedulesVodBreaksInPlaybackOrder) {
  const Presentation vod = Parse(kVod);
  InterstitialScheduleOptions options;
  options.end = MediaTime::FromSeconds(30);
  const InterstitialSchedule schedule = Schedule(vod, options);
  EXPECT_TRUE(schedule.warnings.empty());
  ExpectSchedule(
      schedule,
      {{"pre", InterstitialPlacement::kPreRoll, MediaTime::FromSeconds(0),
        MediaTime::FromSeconds(0), MediaTime::FromSeconds(0)},
       {"early", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(4),
        MediaTime::FromSeconds(0), MediaTime::FromSeconds(6)},
       {"late", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(25),
        MediaTime::FromSeconds(8), MediaTime::FromSeconds(35)},
       {"post", InterstitialPlacement::kPostRoll, MediaTime::FromSeconds(30),
        MediaTime::FromSeconds(20), MediaTime::FromSeconds(30)}});
}

TEST(InterstitialScheduleTest, OncePlaysOnlyOncePerSession) {
  const Presentation vod = Parse(kVod);
  InterstitialScheduleOptions options;
  options.end = MediaTime::FromSeconds(30);
  options.played_once = {"early"};
  const InterstitialSchedule schedule = Schedule(vod, options);
  ASSERT_EQ(schedule.entries.size(), 3U);
  for (const ScheduledInterstitial& entry : schedule.entries) {
    EXPECT_NE(entry.ad_break.id, "early");
  }
}

TEST(InterstitialScheduleTest, LiveJoinPlaysThePreRollAndSkipsPastBreaks) {
  const Presentation live = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:100\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
      "#EXT-X-DATERANGE:ID=\"join\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:00.000Z\",CUE=\"PRE\","
      "X-ASSET-URI=\"welcome.m3u8\"\n"
      "#EXT-X-DATERANGE:ID=\"gone\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:03.000Z\",DURATION=6,"
      "X-ASSET-URI=\"gone.m3u8\"\n"
      "#EXT-X-DATERANGE:ID=\"next\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:30.000Z\",DURATION=6,"
      "X-ASSET-URI=\"next.m3u8\"\n"
      "#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n#EXTINF:6,\nc.ts\n"
      "#EXTINF:6,\nd.ts\n#EXTINF:6,\ne.ts\n#EXTINF:6,\nf.ts\n");
  InterstitialScheduleOptions options;
  options.join = MediaTime::FromSeconds(18);
  options.lookahead = TimeDelta::FromSeconds(10);
  const InterstitialSchedule schedule = Schedule(live, options);
  EXPECT_TRUE(schedule.warnings.empty());
  ExpectSchedule(
      schedule,
      {{"join", InterstitialPlacement::kPreRoll, MediaTime::FromSeconds(18),
        MediaTime::FromSeconds(18), MediaTime::FromSeconds(18)},
       {"next", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(30),
        MediaTime::FromSeconds(20), MediaTime::FromSeconds(36)}});
}

TEST(InterstitialScheduleTest, LiveReloadsUpdateTheScheduleById) {
  constexpr std::string_view kHead =
      "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n";
  const Presentation first =
      Parse(std::string(kHead) +
            "#EXT-X-DATERANGE:ID=\"ad\",CLASS=\"com.apple.hls.interstitial\","
            "START-DATE=\"2024-01-01T00:00:12.000Z\",X-ASSET-URI=\"ad.m3u8\"\n"
            "#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n");
  auto base = manifest::RefreshPresentation(nullptr, first);
  ASSERT_TRUE(base.ok()) << base.status();
  InterstitialScheduleOptions options;
  options.lookahead = TimeDelta::FromSeconds(4);
  ExpectSchedule(
      Schedule(**base, options),
      {{"ad", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(12),
        MediaTime::FromSeconds(8), MediaTime::FromSeconds(12)}});

  const Presentation second =
      Parse(std::string(kHead) +
            "#EXT-X-DATERANGE:ID=\"ad\",CLASS=\"com.apple.hls.interstitial\","
            "START-DATE=\"2024-01-01T00:00:12.000Z\",X-ASSET-URI=\"ad.m3u8\","
            "DURATION=8\n"
            "#EXT-X-DATERANGE:ID=\"more\",CLASS=\"com.apple.hls.interstitial\","
            "START-DATE=\"2024-01-01T00:00:16.000Z\",X-ASSET-URI=\"more.m3u8\","
            "X-RESUME-OFFSET=0\n"
            "#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n#EXTINF:6,\nc.ts\n");
  auto merged = manifest::RefreshPresentation(*base, second);
  ASSERT_TRUE(merged.ok()) << merged.status();
  ExpectSchedule(
      Schedule(**merged, options),
      {{"ad", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(12),
        MediaTime::FromSeconds(8), MediaTime::FromSeconds(20)},
       {"more", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(16),
        MediaTime::FromSeconds(12), MediaTime::FromSeconds(16)}});

  const Presentation conflicting = Parse(
      std::string(kHead) +
      "#EXT-X-DATERANGE:ID=\"ad\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:12.000Z\",X-ASSET-URI=\"other.m3u8\"\n"
      "#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n");
  std::vector<std::string> warnings;
  auto updated = manifest::RefreshPresentation(
      *base, conflicting, [&warnings](std::string_view warning) {
        warnings.emplace_back(warning);
      });
  ASSERT_TRUE(updated.ok()) << updated.status();
  EXPECT_FALSE(warnings.empty());
}

TEST(InterstitialScheduleTest, InvalidRangesWarnAndAreNotScheduled) {
  const Presentation vod = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
      "#EXT-X-DATERANGE:ID=\"none\",CLASS=\"com.apple.hls.interstitial\"\n"
      "#EXT-X-DATERANGE:ID=\"both\",CLASS=\"com.apple.hls.interstitial\","
      "X-ASSET-URI=\"a.m3u8\",X-ASSET-LIST=\"a.json\"\n"
      "#EXT-X-DATERANGE:ID=\"good\",CLASS=\"com.apple.hls.interstitial\","
      "X-ASSET-URI=\"good.m3u8\"\n"
      "#EXTINF:10,\na.ts\n#EXT-X-ENDLIST\n");
  const InterstitialSchedule schedule = Schedule(vod, {});
  ASSERT_EQ(schedule.warnings.size(), 2U);
  EXPECT_NE(schedule.warnings[0].find("none"), std::string::npos);
  EXPECT_NE(schedule.warnings[1].find("both"), std::string::npos);
  ExpectSchedule(
      schedule,
      {{"good", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(0),
        MediaTime::FromSeconds(0), MediaTime::FromSeconds(0)}});
}

TEST(InterstitialScheduleTest, ThePlayoutLimitIsTheDefaultResumeOffset) {
  const Presentation vod = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
      "#EXTINF:10,\na.ts\n#EXTINF:10,\nb.ts\n#EXTINF:10,\nc.ts\n"
      "#EXT-X-DATERANGE:ID=\"limited\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:20.000Z\",DURATION=30,"
      "X-ASSET-URI=\"a.m3u8\",X-PLAYOUT-LIMIT=5\n"
      "#EXT-X-DATERANGE:ID=\"explicit\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:12.000Z\",DURATION=30,"
      "X-ASSET-URI=\"b.m3u8\",X-PLAYOUT-LIMIT=5,X-RESUME-OFFSET=8\n"
      "#EXT-X-ENDLIST\n");
  const InterstitialSchedule schedule = Schedule(vod, {});
  ExpectSchedule(
      schedule,
      {{"explicit", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(12),
        MediaTime::FromSeconds(2), MediaTime::FromSeconds(20)},
       {"limited", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(20),
        MediaTime::FromSeconds(10), MediaTime::FromSeconds(25)}});
}

TEST(InterstitialScheduleTest,
     ALimitBeyondTheDurationLeavesTheDurationAsDefault) {
  const Presentation vod = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
      "#EXTINF:10,\na.ts\n#EXTINF:10,\nb.ts\n#EXTINF:10,\nc.ts\n"
      "#EXT-X-DATERANGE:ID=\"loose\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:20.000Z\",DURATION=6,"
      "X-ASSET-URI=\"a.m3u8\",X-PLAYOUT-LIMIT=30\n"
      "#EXT-X-ENDLIST\n");
  const InterstitialSchedule schedule = Schedule(vod, {});
  ExpectSchedule(
      schedule,
      {{"loose", InterstitialPlacement::kMidRoll, MediaTime::FromSeconds(20),
        MediaTime::FromSeconds(10), MediaTime::FromSeconds(26)}});
}

TEST(InterstitialScheduleTest, APreloadMustMatchTheTargetClassWhenItNamesOne) {
  const Presentation vod = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
      "#EXTINF:10,\na.ts\n#EXTINF:10,\nb.ts\n#EXTINF:10,\nc.ts\n"
      "#EXT-X-DATERANGE:ID=\"ad\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:30.000Z\",X-ASSET-LIST=\"ad.json\"\n"
      "#EXT-X-DATERANGE:ID=\"wrong\",CLASS=\"com.apple.hls.preload\","
      "START-DATE=\"2024-01-01T00:00:02.000Z\",X-URI=\"ad.json\","
      "X-TARGET-ID=\"ad\",X-TARGET-CLASS=\"com.example.marker\"\n"
      "#EXT-X-ENDLIST\n");
  EXPECT_EQ(Schedule(vod, {}).entries.at(0).resolve_at,
            MediaTime::FromSeconds(20));
  const Presentation matching = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.000Z\n"
      "#EXTINF:10,\na.ts\n#EXTINF:10,\nb.ts\n#EXTINF:10,\nc.ts\n"
      "#EXT-X-DATERANGE:ID=\"ad\",CLASS=\"com.apple.hls.interstitial\","
      "START-DATE=\"2024-01-01T00:00:30.000Z\",X-ASSET-LIST=\"ad.json\"\n"
      "#EXT-X-DATERANGE:ID=\"right\",CLASS=\"com.apple.hls.preload\","
      "START-DATE=\"2024-01-01T00:00:02.000Z\",X-URI=\"ad.json\","
      "X-TARGET-ID=\"ad\",X-TARGET-CLASS=\"com.apple.hls.interstitial\"\n"
      "#EXT-X-ENDLIST\n");
  EXPECT_EQ(Schedule(matching, {}).entries.at(0).resolve_at,
            MediaTime::FromSeconds(2));
}

TEST(InterstitialScheduleTest, LivePostRollWaitsForTheEnd) {
  const Presentation live = Parse(
      "#EXTM3U\n#EXT-X-TARGETDURATION:6\n"
      "#EXT-X-DATERANGE:ID=\"post\",CLASS=\"com.apple.hls.interstitial\","
      "CUE=\"POST\",X-ASSET-URI=\"post.m3u8\"\n"
      "#EXTINF:6,\na.ts\n");
  const InterstitialSchedule schedule = Schedule(live, {});
  ExpectSchedule(schedule, {{"post", InterstitialPlacement::kPostRoll,
                             MediaTime::Unknown(), MediaTime::Unknown(),
                             MediaTime::Unknown()}});
}

TEST(InterstitialScheduleTest, SettingsDisableAndTuneTheScheduler) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  const InterstitialScheduleOptions defaults =
      InterstitialScheduleOptionsFrom(store);
  EXPECT_TRUE(defaults.enabled);
  EXPECT_EQ(defaults.lookahead, TimeDelta::FromSeconds(10));
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsInterstitialsEnabled, false)
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsInterstitialsLookaheadMs, 2500)
                  .ok());
  const InterstitialScheduleOptions tuned =
      InterstitialScheduleOptionsFrom(store);
  EXPECT_FALSE(tuned.enabled);
  EXPECT_EQ(tuned.lookahead, TimeDelta::FromMilliseconds(2500));
  EXPECT_TRUE(Schedule(Parse(kVod), tuned).entries.empty());
}

}
}
