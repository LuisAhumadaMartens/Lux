#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/dash_callbacks.h"
#include "umbra/ads/interstitial_asset_list.h"
#include "umbra/ads/interstitial_schedule.h"
#include "umbra/ads/interstitial_session.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;
using Type = InterstitialEventType;

constexpr std::string_view kMainUrl =
    "http://localhost:8899/livesim2/sgai_p60:20/testpic_2s/"
    "Manifest.mpd?sessionId=a&interests=travel";
constexpr std::int64_t kFirstBreak = 1797213840;

std::string ReadFixture(std::string_view name) {
  std::ifstream file(std::string(LUX_ADS_FIXTURE_DIR) + "/" +
                     std::string(name));
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::vector<manifest::AdBreak> LivesimBreaks() {
  const auto parsed =
      manifest::ParseDashMpd(ReadFixture("livesim2-sgai.mpd"), kMainUrl);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() ? parsed->ad_breaks : std::vector<manifest::AdBreak>{};
}

InterstitialSessionOptions Options() {
  InterstitialSessionOptions options;
  options.mpd_url = std::string(kMainUrl);
  return options;
}

std::vector<Type> Types(const std::vector<InterstitialEvent>& events) {
  std::vector<Type> types;
  types.reserve(events.size());
  for (const InterstitialEvent& event : events) {
    types.push_back(event.type);
  }
  return types;
}

manifest::AdBreak ReplaceBreak() {
  manifest::AdBreak ad_break;
  ad_break.id = "9";
  ad_break.start = MediaTime::FromSeconds(100);
  ad_break.duration = TimeDelta::FromSeconds(20);
  manifest::DashAlternativeMpdReplace replace;
  replace.uri = "https://ads.test/pod.mpd";
  replace.max_duration = TimeDelta::FromSeconds(30);
  ad_break.alternative_mpd = replace;
  return ad_break;
}

TEST(AlternativeMpdScheduleTest, SchedulesTheLivesimBreaksAheadOfTime) {
  const std::vector<manifest::AdBreak> breaks = LivesimBreaks();
  InterstitialScheduleOptions options;
  options.join = MediaTime::FromSeconds(kFirstBreak - 70);
  const InterstitialSchedule schedule =
      ScheduleAlternativeMpdBreaks(breaks, options);
  ASSERT_EQ(schedule.entries.size(), 3U);
  const ScheduledInterstitial& first = schedule.entries[0];
  EXPECT_EQ(first.ad_break.id, "29953565");
  EXPECT_EQ(first.start, MediaTime::FromSeconds(kFirstBreak));
  EXPECT_EQ(first.resolve_at, MediaTime::FromSeconds(kFirstBreak - 60));
  EXPECT_EQ(first.resume_at, MediaTime::FromSeconds(kFirstBreak + 20));
  EXPECT_EQ(schedule.entries[1].start,
            MediaTime::FromSeconds(kFirstBreak + 60));
  EXPECT_TRUE(schedule.warnings.empty());
}

TEST(AlternativeMpdScheduleTest, JoiningInsideABreakStartsItAtTheJoin) {
  InterstitialScheduleOptions options;
  options.join = MediaTime::FromSeconds(kFirstBreak + 5);
  options.played_once = {"29953566"};
  const InterstitialSchedule schedule =
      ScheduleAlternativeMpdBreaks(LivesimBreaks(), options);
  ASSERT_EQ(schedule.entries.size(), 2U);
  EXPECT_EQ(schedule.entries[0].start, MediaTime::FromSeconds(kFirstBreak + 5));
  EXPECT_EQ(schedule.entries[0].resume_at,
            MediaTime::FromSeconds(kFirstBreak + 20));
  EXPECT_EQ(schedule.entries[1].ad_break.id, "29953567");
}

TEST(AlternativeMpdScheduleTest, TheSettingTurnsSchedulingOff) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  EXPECT_TRUE(AlternativeMpdScheduleOptionsFrom(store).enabled);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsDashAlternativeMpdEnabled, false)
                  .ok());
  EXPECT_TRUE(ScheduleAlternativeMpdBreaks(
                  LivesimBreaks(), AlternativeMpdScheduleOptionsFrom(store))
                  .entries.empty());
}

TEST(AlternativeMpdScheduleTest, ReturnOffsetAndMissingUriAreHonoured) {
  manifest::AdBreak returned = ReplaceBreak();
  returned.alternative_mpd->return_offset = TimeDelta::FromSeconds(5);
  manifest::AdBreak empty = ReplaceBreak();
  empty.id = "10";
  empty.alternative_mpd->uri.clear();
  const std::vector<manifest::AdBreak> breaks = {returned, empty};
  const InterstitialSchedule schedule =
      ScheduleAlternativeMpdBreaks(breaks, InterstitialScheduleOptions{});
  ASSERT_EQ(schedule.entries.size(), 1U);
  EXPECT_EQ(schedule.entries[0].resume_at, MediaTime::FromSeconds(105));
  EXPECT_EQ(schedule.entries[0].resolve_at, MediaTime::FromSeconds(90));
  EXPECT_EQ(schedule.warnings.size(), 1U);
}

TEST(AlternativeMpdSessionTest, PlaysTheLivesimPodAndResumes) {
  InterstitialScheduleOptions schedule_options;
  schedule_options.join = MediaTime::FromSeconds(kFirstBreak - 70);
  const InterstitialSchedule schedule =
      ScheduleAlternativeMpdBreaks(LivesimBreaks(), schedule_options);
  ASSERT_FALSE(schedule.entries.empty());
  InterstitialSession session(schedule.entries[0], Options());

  const std::vector<InterstitialEvent> requested =
      session.Start(MediaTime::FromSeconds(kFirstBreak - 60));
  ASSERT_EQ(Types(requested), (std::vector<Type>{Type::kAssetListRequested}));
  EXPECT_EQ(requested[0].uri,
            "http://localhost:8899/sgai/ads.mpd?break=29953565&dur=20"
            "&prta_29953565=0&apda_29953565=20&count_29953565=0"
            "&prta_29953566=&apda_29953566=&count_29953566="
            "&prta_29953567=&apda_29953567=&count_29953567="
            "&sessionId=a&interests=travel");

  const auto list = manifest::ParseDashListMpd(
      ReadFixture("livesim2-sgai-list.mpd"), requested[0].uri);
  ASSERT_TRUE(list.ok()) << list.status();
  const std::vector<InterstitialEvent> started =
      session.AssetListLoaded(InterstitialAssetListFromDashList(*list));
  ASSERT_EQ(Types(started),
            (std::vector<Type>{Type::kBreakStarted, Type::kAssetStarted,
                               Type::kAssetPreload}));
  EXPECT_EQ(started[1].uri,
            "http://localhost:8899/vod/ads/train_ad/manifest.mpd");
  EXPECT_FALSE(started[1].asset_duration.is_finite());

  EXPECT_EQ(Types(session.AssetEnded()),
            (std::vector<Type>{Type::kAssetEnded, Type::kAssetStarted}));
  EXPECT_TRUE(session.Progress(TimeDelta::FromSeconds(19)).empty());
  const std::vector<InterstitialEvent> clipped =
      session.Progress(TimeDelta::FromSeconds(20));
  ASSERT_EQ(Types(clipped), (std::vector<Type>{Type::kBreakEnded}));
  EXPECT_EQ(clipped[0].resume_at, MediaTime::FromSeconds(kFirstBreak + 20));
}

TEST(AlternativeMpdSessionTest, ALateJoinReportsTheDelayAndRemainingTime) {
  InterstitialScheduleOptions schedule_options;
  schedule_options.join =
      MediaTime::FromMilliseconds(((kFirstBreak + 7) * 1000) + 250);
  const InterstitialSchedule schedule =
      ScheduleAlternativeMpdBreaks(LivesimBreaks(), schedule_options);
  ASSERT_FALSE(schedule.entries.empty());
  InterstitialSessionOptions options = Options();
  options.execution_count = 2;
  InterstitialSession session(schedule.entries[0], options);
  const std::vector<InterstitialEvent> requested =
      session.Start(schedule_options.join);
  ASSERT_EQ(requested.size(), 1U);
  EXPECT_NE(requested[0].uri.find(
                "prta_29953565=7.25&apda_29953565=12.75&count_29953565=2&"),
            std::string::npos)
      << requested[0].uri;
  InterstitialAssetList list;
  list.assets = {{"https://ads.test/a.mpd", TimeDelta::Unknown()}};
  static_cast<void>(session.AssetListLoaded(list));
  EXPECT_EQ(session.BreakElapsed(), TimeDelta::FromMilliseconds(7250));
}

TEST(AlternativeMpdSessionTest, AFailedAdEndpointKeepsTheMainContent) {
  const InterstitialSchedule schedule = ScheduleAlternativeMpdBreaks(
      std::vector<manifest::AdBreak>{ReplaceBreak()},
      InterstitialScheduleOptions{});
  ASSERT_EQ(schedule.entries.size(), 1U);
  InterstitialSession session(schedule.entries[0], Options());
  static_cast<void>(session.Start(MediaTime::FromSeconds(95)));
  const std::vector<InterstitialEvent> events =
      session.AssetListLoaded(absl::StatusOr<InterstitialAssetList>(
          absl::UnavailableError("HTTP 404")));
  ASSERT_EQ(Types(events), (std::vector<Type>{Type::kBreakCancelled}));
  EXPECT_EQ(events[0].resume_at, MediaTime::FromSeconds(100));
}

TEST(AlternativeMpdSessionTest, SkipAfterShowsTheSkipControl) {
  manifest::AdBreak ad_break = ReplaceBreak();
  ad_break.alternative_mpd->skip_after = TimeDelta::FromSeconds(5);
  ad_break.alternative_mpd->clip = false;
  const InterstitialSchedule schedule = ScheduleAlternativeMpdBreaks(
      std::vector<manifest::AdBreak>{ad_break}, InterstitialScheduleOptions{});
  ASSERT_EQ(schedule.entries.size(), 1U);
  InterstitialSession session(schedule.entries[0], Options());
  static_cast<void>(session.Start(MediaTime::FromSeconds(95)));
  InterstitialAssetList list;
  list.assets = {{"https://ads.test/a.mpd", TimeDelta::FromSeconds(25)}};
  static_cast<void>(session.AssetListLoaded(list));
  EXPECT_EQ(Types(session.Progress(TimeDelta::FromSeconds(5))),
            (std::vector<Type>{Type::kSkipShown}));
  EXPECT_TRUE(session.Progress(TimeDelta::FromSeconds(24)).empty());
  EXPECT_EQ(Types(session.AssetEnded()),
            (std::vector<Type>{Type::kAssetEnded, Type::kSkipHidden,
                               Type::kBreakEnded}));
}

TEST(DashCallbackTrackerTest, SendsLivesimBeaconsOnceWithTheSession) {
  constexpr std::string_view kListUrl =
      "http://localhost:8899/sgai/ads.mpd?break=29953565&dur=20&sessionId=a";
  const auto list = manifest::ParseDashListMpd(
      ReadFixture("livesim2-sgai-list.mpd"), kListUrl);
  ASSERT_TRUE(list.ok()) << list.status();
  DashCallbackTracker tracker(list->periods[0].callbacks,
                              std::string(kListUrl));
  EXPECT_EQ(tracker.Advance(MediaTime::FromMilliseconds(0)),
            (std::vector<std::string>{
                "http://localhost:8899/sgai/beacon/train_ad/impression"
                "?sessionId=a&sid=&break=29953565"}));
  EXPECT_TRUE(tracker.Advance(MediaTime::FromMilliseconds(2499)).empty());
  EXPECT_EQ(tracker.Advance(MediaTime::FromSeconds(6)).size(), 2U);
  EXPECT_TRUE(tracker.Advance(MediaTime::FromSeconds(6)).empty());
  EXPECT_EQ(tracker.Remaining(), 2U);
  tracker.Seek(MediaTime::FromSeconds(9));
  EXPECT_EQ(tracker.Remaining(), 1U);
  const std::vector<std::string> complete =
      tracker.Advance(MediaTime::FromSeconds(10));
  ASSERT_EQ(complete.size(), 1U);
  EXPECT_TRUE(complete[0].starts_with(
      "http://localhost:8899/sgai/beacon/train_ad/complete?"));
  tracker.Seek(MediaTime::FromSeconds(0));
  EXPECT_EQ(tracker.Remaining(), 5U);
}

}
}
