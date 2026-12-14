#include "umbra/ads/interstitial_session.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/interstitial_asset_list.h"
#include "umbra/ads/interstitial_schedule.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;
using Type = InterstitialEventType;

ScheduledInterstitial UriBreak() {
  ScheduledInterstitial entry;
  entry.ad_break.id = "ad1";
  entry.ad_break.start = MediaTime::FromSeconds(30);
  entry.ad_break.duration = TimeDelta::FromSeconds(15);
  manifest::HlsInterstitial interstitial;
  interstitial.asset_uri = "https://ads.test/one.m3u8";
  entry.ad_break.interstitial = interstitial;
  entry.start = MediaTime::FromSeconds(30);
  entry.resume_at = MediaTime::FromSeconds(30);
  return entry;
}

ScheduledInterstitial ListBreak() {
  ScheduledInterstitial entry = UriBreak();
  entry.ad_break.id = "pod";
  entry.ad_break.interstitial->asset_uri.reset();
  entry.ad_break.interstitial->asset_list = "https://ads.test/list.json";
  return entry;
}

InterstitialAssetList ThreeAssets() {
  InterstitialAssetList list;
  list.assets = {{"https://ads.test/a.m3u8", TimeDelta::FromSeconds(10)},
                 {"https://ads.test/b.m3u8", TimeDelta::FromSeconds(10)},
                 {"https://ads.test/c.m3u8", TimeDelta::FromSeconds(10)}};
  return list;
}

InterstitialSessionOptions Options(std::string primary_id,
                                   TimeDelta join_offset = TimeDelta::Zero()) {
  InterstitialSessionOptions options;
  options.primary_id = std::move(primary_id);
  options.join_offset = join_offset;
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

TEST(InterstitialSessionTest, PlaysASingleAssetUriAndResumes) {
  InterstitialSession session(UriBreak(), Options("main"));
  const std::vector<InterstitialEvent> started =
      session.Start(MediaTime::FromSeconds(30));
  ASSERT_EQ(Types(started),
            (std::vector<Type>{Type::kBreakStarted, Type::kAssetStarted}));
  EXPECT_EQ(started[1].uri,
            AddInterstitialQuery("https://ads.test/one.m3u8",
                                 {.interstitial_id = "ad1",
                                  .primary_id = "main",
                                  .start_offset = std::nullopt}));
  EXPECT_EQ(started[1].asset_duration, TimeDelta::FromSeconds(15));
  EXPECT_EQ(session.State(), InterstitialSessionState::kPlaying);

  const std::vector<InterstitialEvent> ended = session.AssetEnded();
  ASSERT_EQ(Types(ended),
            (std::vector<Type>{Type::kAssetEnded, Type::kBreakEnded}));
  EXPECT_EQ(ended[1].resume_at, MediaTime::FromSeconds(30));
  EXPECT_EQ(session.State(), InterstitialSessionState::kEnded);
  EXPECT_TRUE(session.AssetEnded().empty());
}

TEST(InterstitialSessionTest, RequestsTheListThenPlaysEachAssetInOrder) {
  InterstitialSession session(ListBreak(), Options("main"));
  const std::vector<InterstitialEvent> requested =
      session.Start(MediaTime::FromSeconds(30));
  ASSERT_EQ(Types(requested), (std::vector<Type>{Type::kAssetListRequested}));
  EXPECT_EQ(requested[0].uri,
            AddInterstitialQuery("https://ads.test/list.json",
                                 {.interstitial_id = "pod",
                                  .primary_id = "main",
                                  .start_offset = std::nullopt}));
  EXPECT_EQ(session.State(), InterstitialSessionState::kResolving);

  const std::vector<InterstitialEvent> loaded =
      session.AssetListLoaded(ThreeAssets());
  ASSERT_EQ(Types(loaded),
            (std::vector<Type>{Type::kBreakStarted, Type::kAssetStarted,
                               Type::kAssetPreload}));
  EXPECT_EQ(loaded[1].asset_index, 0U);
  EXPECT_EQ(loaded[1].asset_count, 3U);
  EXPECT_EQ(loaded[2].asset_index, 1U);

  EXPECT_EQ(Types(session.AssetEnded()),
            (std::vector<Type>{Type::kAssetEnded, Type::kAssetStarted,
                               Type::kAssetPreload}));
  EXPECT_EQ(session.BreakElapsed(), TimeDelta::FromSeconds(10));
  EXPECT_EQ(Types(session.AssetEnded()),
            (std::vector<Type>{Type::kAssetEnded, Type::kAssetStarted}));
  EXPECT_EQ(Types(session.AssetEnded()),
            (std::vector<Type>{Type::kAssetEnded, Type::kBreakEnded}));
  EXPECT_EQ(session.BreakElapsed(), TimeDelta::FromSeconds(30));
}

TEST(InterstitialSessionTest, AListErrorCancelsTheBreakWithNoResumeOffset) {
  ScheduledInterstitial entry = ListBreak();
  entry.resume_at = MediaTime::FromSeconds(45);
  InterstitialSession session(entry, {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  const std::vector<InterstitialEvent> events = session.AssetListLoaded(
      absl::StatusOr<InterstitialAssetList>(absl::DataLossError("bad json")));
  ASSERT_EQ(Types(events), (std::vector<Type>{Type::kBreakCancelled}));
  EXPECT_EQ(events[0].resume_at, MediaTime::FromSeconds(30));
  EXPECT_EQ(events[0].message, "bad json");
}

TEST(InterstitialSessionTest, AListTimeoutCancelsTheBreak) {
  InterstitialSessionOptions options;
  options.asset_list_timeout = TimeDelta::FromSeconds(5);
  InterstitialSession session(ListBreak(), options);
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  EXPECT_TRUE(session.Tick(MediaTime::FromMilliseconds(34999)).empty());
  const std::vector<InterstitialEvent> events =
      session.Tick(MediaTime::FromSeconds(35));
  ASSERT_EQ(Types(events), (std::vector<Type>{Type::kBreakCancelled}));
  EXPECT_EQ(events[0].resume_at, MediaTime::FromSeconds(30));
  EXPECT_TRUE(session.AssetListLoaded(ThreeAssets()).empty());
}

TEST(InterstitialSessionTest, AFailedAssetInAListMovesToTheNextOne) {
  InterstitialSession session(ListBreak(), {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  static_cast<void>(session.AssetListLoaded(ThreeAssets()));
  static_cast<void>(session.Progress(TimeDelta::FromSeconds(2)));
  const std::vector<InterstitialEvent> events = session.AssetFailed("404");
  ASSERT_EQ(Types(events),
            (std::vector<Type>{Type::kAssetFailed, Type::kAssetStarted,
                               Type::kAssetPreload}));
  EXPECT_EQ(events[0].asset_index, 0U);
  EXPECT_EQ(events[0].message, "404");
  EXPECT_EQ(events[1].asset_index, 1U);
  EXPECT_EQ(session.BreakElapsed(), TimeDelta::FromSeconds(2));
}

TEST(InterstitialSessionTest, AFailedSingleAssetCancelsTheBreak) {
  InterstitialSession session(UriBreak(), {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  const std::vector<InterstitialEvent> events = session.AssetFailed("decode");
  ASSERT_EQ(Types(events),
            (std::vector<Type>{Type::kAssetFailed, Type::kBreakCancelled}));
  EXPECT_EQ(events[1].resume_at, MediaTime::FromSeconds(30));
}

TEST(InterstitialSessionTest, ThePlayoutLimitEndsTheBreakEarly) {
  ScheduledInterstitial entry = ListBreak();
  entry.ad_break.playout_limit = TimeDelta::FromSeconds(15);
  entry.resume_at = MediaTime::FromSeconds(45);
  InterstitialSession session(entry, {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  static_cast<void>(session.AssetListLoaded(ThreeAssets()));
  static_cast<void>(session.AssetEnded());
  EXPECT_TRUE(session.Progress(TimeDelta::FromSeconds(4)).empty());
  const std::vector<InterstitialEvent> events =
      session.Progress(TimeDelta::FromSeconds(5));
  ASSERT_EQ(Types(events), (std::vector<Type>{Type::kBreakEnded}));
  EXPECT_EQ(events[0].resume_at, MediaTime::FromSeconds(45));
}

TEST(InterstitialSessionTest, ShowsAndHidesTheSkipButtonInItsWindow) {
  ScheduledInterstitial entry = UriBreak();
  entry.ad_break.interstitial->skip_control_offset = TimeDelta::FromSeconds(5);
  entry.ad_break.interstitial->skip_control_duration =
      TimeDelta::FromSeconds(5);
  entry.ad_break.interstitial->skip_control_label_id = "skip-label";
  InterstitialSession session(entry, {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  EXPECT_TRUE(session.Skip().empty());
  EXPECT_TRUE(session.Progress(TimeDelta::FromSeconds(4)).empty());

  const std::vector<InterstitialEvent> shown =
      session.Progress(TimeDelta::FromSeconds(5));
  ASSERT_EQ(Types(shown), (std::vector<Type>{Type::kSkipShown}));
  EXPECT_EQ(shown[0].skip_label_id, "skip-label");
  EXPECT_TRUE(session.SkipVisible());
  EXPECT_EQ(Types(session.Progress(TimeDelta::FromSeconds(10))),
            (std::vector<Type>{Type::kSkipHidden}));
  EXPECT_TRUE(session.Skip().empty());
}

TEST(InterstitialSessionTest, SkippingEndsTheBreakAtTheResumePoint) {
  ScheduledInterstitial entry = ListBreak();
  entry.resume_at = MediaTime::FromSeconds(45);
  InterstitialAssetList list = ThreeAssets();
  list.skip_control =
      InterstitialSkipControl{.offset = TimeDelta::FromSeconds(3),
                              .duration = std::nullopt,
                              .label_id = std::nullopt};
  InterstitialSession session(entry, {});
  static_cast<void>(session.Start(MediaTime::FromSeconds(30)));
  static_cast<void>(session.AssetListLoaded(list));
  static_cast<void>(session.Progress(TimeDelta::FromSeconds(3)));
  const std::vector<InterstitialEvent> events = session.Skip();
  ASSERT_EQ(Types(events), (std::vector<Type>{Type::kSkipped, Type::kSkipHidden,
                                              Type::kBreakEnded}));
  EXPECT_EQ(events[2].resume_at, MediaTime::FromSeconds(45));
  EXPECT_FALSE(session.SkipVisible());
}

TEST(InterstitialSessionTest, AJoinOffsetSkipsWholeAssetsAndStartsMidAsset) {
  InterstitialSession session(ListBreak(),
                              Options("main", TimeDelta::FromSeconds(12)));
  const std::vector<InterstitialEvent> requested =
      session.Start(MediaTime::FromSeconds(42));
  ASSERT_EQ(requested.size(), 1U);
  EXPECT_EQ(requested[0].uri,
            AddInterstitialQuery("https://ads.test/list.json",
                                 {.interstitial_id = "pod",
                                  .primary_id = "main",
                                  .start_offset = TimeDelta::FromSeconds(12)}));
  const std::vector<InterstitialEvent> loaded =
      session.AssetListLoaded(ThreeAssets());
  ASSERT_EQ(Types(loaded),
            (std::vector<Type>{Type::kBreakStarted, Type::kAssetStarted,
                               Type::kAssetPreload}));
  EXPECT_EQ(loaded[1].asset_index, 1U);
  EXPECT_EQ(loaded[1].asset_start, TimeDelta::FromSeconds(2));
  EXPECT_EQ(session.BreakElapsed(), TimeDelta::FromSeconds(12));
}

TEST(InterstitialSessionTest, AJoinPastEveryAssetEndsTheBreakAtOnce) {
  ScheduledInterstitial entry = ListBreak();
  entry.resume_at = MediaTime::FromSeconds(60);
  InterstitialSession session(entry, Options("", TimeDelta::FromSeconds(40)));
  static_cast<void>(session.Start(MediaTime::FromSeconds(70)));
  const std::vector<InterstitialEvent> events =
      session.AssetListLoaded(ThreeAssets());
  ASSERT_EQ(Types(events),
            (std::vector<Type>{Type::kBreakStarted, Type::kBreakEnded}));
  EXPECT_EQ(events[1].resume_at, MediaTime::FromSeconds(60));
}

TEST(InterstitialSessionTest, LanguagesCarryAcrossTenBreaks) {
  TrackLanguages languages{.audio = "es", .text = "en"};
  for (int i = 0; i < 10; ++i) {
    InterstitialSessionOptions options;
    options.languages = languages;
    InterstitialSession session(UriBreak(), options);
    const std::vector<InterstitialEvent> started =
        session.Start(MediaTime::FromSeconds(30));
    ASSERT_FALSE(started.empty());
    EXPECT_EQ(started.back().languages, languages) << "break " << i;
    if (i == 4) {
      session.SelectLanguages({.audio = "pt", .text = "pt"});
    }
    const std::vector<InterstitialEvent> ended = session.AssetEnded();
    ASSERT_FALSE(ended.empty());
    EXPECT_EQ(ended.back().languages, session.Languages());
    languages = session.Languages();
  }
  EXPECT_EQ(languages, (TrackLanguages{.audio = "pt", .text = "pt"}));
}

TEST(InterstitialSessionTest, ABreakWithoutOneAssetSourceIsCancelled) {
  ScheduledInterstitial entry = UriBreak();
  entry.ad_break.interstitial->asset_list = "https://ads.test/list.json";
  InterstitialSession session(entry, {});
  EXPECT_EQ(Types(session.Start(MediaTime::FromSeconds(30))),
            (std::vector<Type>{Type::kBreakCancelled}));
}

TEST(InterstitialForSeekTest, FindsTheBreakThatCoversTheTarget) {
  InterstitialSchedule schedule;
  ScheduledInterstitial replacing = UriBreak();
  replacing.start = MediaTime::FromSeconds(60);
  replacing.resume_at = MediaTime::FromSeconds(75);
  schedule.entries = {UriBreak(), replacing};
  EXPECT_FALSE(
      InterstitialForSeek(schedule, MediaTime::FromSeconds(30)).has_value());
  EXPECT_EQ(InterstitialForSeek(schedule, MediaTime::FromSeconds(60)),
            replacing);
  EXPECT_EQ(InterstitialForSeek(schedule, MediaTime::FromSeconds(74)),
            replacing);
  EXPECT_FALSE(
      InterstitialForSeek(schedule, MediaTime::FromSeconds(75)).has_value());
  EXPECT_FALSE(InterstitialForSeek(schedule, MediaTime::Unknown()).has_value());
}

TEST(InterstitialStrategyTest, UsesASecondPipelineOnlyWhenAllowedAndCapable) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  EXPECT_EQ(ResolveInterstitialStrategy(store, true),
            InterstitialStrategy::kInPlace);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsInterstitialsStrategy,
                       settings::AdsInterstitialsStrategy::kSecondPipeline)
                  .ok());
  EXPECT_EQ(ResolveInterstitialStrategy(store, true),
            InterstitialStrategy::kSecondPipeline);
  EXPECT_EQ(ResolveInterstitialStrategy(store, false),
            InterstitialStrategy::kInPlace);
}

TEST(InterstitialStrategyTest, SettingsSetTheListTimeout) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator,
                       settings::kAdsInterstitialsAssetListTimeoutMs, 8000)
                  .ok());
  EXPECT_EQ(InterstitialSessionOptionsFrom(store).asset_list_timeout,
            TimeDelta::FromSeconds(8));
}

}
}
