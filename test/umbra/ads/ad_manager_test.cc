#include "umbra/ads/ad_manager.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/manifest_bridge.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"

namespace umbra::ads {
namespace {

class FakeContent final : public ContentController {
 public:
  [[nodiscard]] ContentSnapshot Snapshot() const override {
    return {.position = position, .selected_tracks = tracks};
  }
  void BeginContent() override { ++begins; }
  void PauseContent() override { ++pauses; }
  void SeekContent(penumbra::MediaTime target) override { position = target; }
  void ResumeContent(const ContentSnapshot& snapshot) override {
    position = snapshot.position;
    tracks = snapshot.selected_tracks;
    restored.push_back(snapshot);
  }
  void DispatchEnded() override { ++ended; }

  penumbra::MediaTime position = penumbra::MediaTime::FromSeconds(3);
  std::vector<std::string> tracks = {"audio-en", "video-main"};
  std::vector<ContentSnapshot> restored;
  int begins = 0;
  int pauses = 0;
  int ended = 0;
};

class FakeProvider final : public AdProvider {
 public:
  ProviderResult Prepare(const AdBreak& ad_break) override {
    prepared.push_back(ad_break.id);
    return fail_stage == ProviderStage::kPrepare
               ? ProviderResult{.ok = false,
                                .provider_code = "prepare",
                                .message = "prepare failed"}
               : ProviderResult{};
  }
  ProviderResult Start(const Ad& ad) override {
    started.push_back(ad.id);
    return fail_stage == ProviderStage::kStart
               ? ProviderResult{.ok = false,
                                .provider_code = "start",
                                .message = "start failed"}
               : ProviderResult{};
  }
  ProviderResult StartScheduledAd(const AdBreak& ad_break,
                                  std::size_t pod_index) override {
    scheduled.emplace_back(ad_break.id, pod_index);
    return AdProvider::StartScheduledAd(ad_break, pod_index);
  }
  std::optional<ProviderMediaProgress> AdvanceMedia(
      penumbra::MediaTime now) override {
    if (!media_watchdog) {
      return std::nullopt;
    }
    return ProviderMediaProgress{.progress = Advance(now),
                                 .media_time = media_time,
                                 .paused = paused,
                                 .resumed = std::exchange(resumed, false)};
  }
  ProviderProgress Advance(penumbra::MediaTime now) override {
    static_cast<void>(now);
    ++polls;
    if (fail_stage == ProviderStage::kAdvance) {
      return {.ok = false,
              .complete = false,
              .provider_code = "advance",
              .message = "advance failed"};
    }
    return ProviderProgress{.ok = true,
                            .complete = complete_on_advance,
                            .provider_code = {},
                            .message = {}};
  }

  ProviderStage fail_stage = ProviderStage::kTimeout;
  bool complete_on_advance = true;
  bool media_watchdog = false;
  bool paused = false;
  bool resumed = false;
  int polls = 0;
  penumbra::TimeDelta media_time = penumbra::TimeDelta::Unknown();
  std::vector<std::string> prepared;
  std::vector<std::string> started;
  std::vector<std::pair<std::string, std::size_t>> scheduled;
};

AdBreak Break(std::string id, AdOffset offset) {
  AdBreak ad_break;
  ad_break.id = std::move(id);
  ad_break.offset = offset;
  ad_break.pod.ads.push_back({.id = ad_break.id + "-ad",
                              .duration = penumbra::TimeDelta::FromSeconds(2),
                              .skippable = false,
                              .skip_offset = penumbra::TimeDelta::Unknown(),
                              .played = false,
                              .click_through_url = {}});
  return ad_break;
}

class AdManagerTest : public testing::Test {
 protected:
  void SetUp() override { ResetManager(); }

  void ResetManager() {
    content = FakeContent();
    provider = FakeProvider();
    errors.clear();
    manager = std::make_unique<AdManager>(
        options, content, provider,
        [this](const AdErrorEvent& event) { errors.push_back(event); });
  }

  void SetBreaks(std::vector<AdBreak> breaks) {
    ASSERT_TRUE(
        manager
            ->SetBreaks(std::move(breaks), penumbra::TimeDelta::FromSeconds(10))
            .ok);
  }

  void CompleteActive(
      penumbra::MediaTime now = penumbra::MediaTime::FromSeconds(1)) {
    manager->Tick(now);
  }

  AdManagerOptions options;
  FakeContent content;
  FakeProvider provider;
  std::vector<AdErrorEvent> errors;
  std::unique_ptr<AdManager> manager;
};

TEST(AdOffsetTest, ResolvesStartEndAbsoluteAndPercentageOffsets) {
  const penumbra::TimeDelta duration = penumbra::TimeDelta::FromSeconds(10);
  const std::vector<std::pair<AdOffset, int64_t>> cases = {
      {{.kind = OffsetKind::kStart, .value = 0.0}, 0},
      {{.kind = OffsetKind::kEnd, .value = 0.0}, 10'000'000},
      {{.kind = OffsetKind::kAbsolute, .value = 3.5}, 3'500'000},
      {{.kind = OffsetKind::kPercentage, .value = 25.0}, 2'500'000},
      {{.kind = OffsetKind::kPercentage, .value = 100.0}, 10'000'000},
  };
  for (const auto& [offset, expected] : cases) {
    const auto resolved = ResolveOffset(offset, duration);
    ASSERT_TRUE(resolved.has_value());
    EXPECT_EQ(resolved->InMicroseconds(), expected);
  }
  EXPECT_FALSE(
      ResolveOffset({.kind = OffsetKind::kPercentage, .value = 101.0}, duration)
          .has_value());
}

TEST(AdOffsetTest, BridgesManifestBreaksWithoutCopyingTheirType) {
  umbra::manifest::AdBreak cue;
  cue.id = "manifest-mid";
  cue.start = penumbra::MediaTime::FromSeconds(8);
  cue.duration = penumbra::TimeDelta::FromSeconds(12);
  const auto converted = FromManifestCue(cue);
  ASSERT_TRUE(converted.has_value());
  EXPECT_EQ(converted->id, "manifest-mid");
  EXPECT_EQ(converted->offset.kind, OffsetKind::kAbsolute);
  EXPECT_DOUBLE_EQ(converted->offset.value, 8.0);
  ASSERT_TRUE(converted->scheduled_duration.has_value());
  EXPECT_EQ(converted->scheduled_duration->InMicroseconds(), 12'000'000);
}

TEST_F(AdManagerTest, PrefetchesAtLeadAndDispatchesBreakTrackingInOrder) {
  std::vector<std::string> calls;
  options.prefetch_lead = penumbra::TimeDelta::FromSeconds(5);
  options.on_prefetch = [&calls](const AdBreak& ad_break) {
    calls.push_back("prefetch:" + ad_break.id);
  };
  options.on_tracking_event = [&calls](std::string_view event,
                                       std::string_view uri,
                                       const AdBreak& ad_break) {
    calls.push_back(ad_break.id + ":" + std::string(event) + ":" +
                    std::string(uri));
  };
  ResetManager();
  AdBreak ad_break = Break("mid", {.kind = OffsetKind::kAbsolute, .value = 10});
  ad_break.sources.push_back({.kind = AdSourceKind::kAdTagUri,
                              .uri = "https://ads.test/mid",
                              .template_type = {},
                              .allow_multiple_ads = false,
                              .follow_redirects = true});
  ad_break.tracking_events = {{"breakStart", "start-uri"},
                              {"breakEnd", "end-uri"}};
  ASSERT_TRUE(
      manager->SetBreaks({ad_break}, penumbra::TimeDelta::FromSeconds(20)).ok);
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->OnContentTime(penumbra::MediaTime::Zero(),
                         penumbra::MediaTime::FromSeconds(4),
                         penumbra::MediaTime::FromSeconds(4));
  EXPECT_TRUE(calls.empty());
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(4),
                         penumbra::MediaTime::FromSeconds(5),
                         penumbra::MediaTime::FromSeconds(5));
  EXPECT_EQ(calls, std::vector<std::string>{"prefetch:mid"});
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(5),
                         penumbra::MediaTime::FromSeconds(10),
                         penumbra::MediaTime::FromSeconds(10));
  ASSERT_EQ(calls.size(), 2U);
  EXPECT_EQ(calls[1], "mid:breakStart:start-uri");
  CompleteActive(penumbra::MediaTime::FromSeconds(11));
  ASSERT_EQ(calls.size(), 3U);
  EXPECT_EQ(calls[2], "mid:breakEnd:end-uri");
}

TEST_F(AdManagerTest, ManifestFixtureBreakFlowsThroughDesktopScheduler) {
  std::ifstream file(std::string(LUX_ADS_FIXTURE_DIR) + "/live-events.mpd");
  const std::string xml{std::istreambuf_iterator<char>(file),
                        std::istreambuf_iterator<char>()};
  auto presentation = umbra::manifest::ParseDashMpd(xml);
  ASSERT_TRUE(presentation.ok()) << presentation.status();
  ASSERT_EQ(presentation->ad_breaks.size(), 1U);
  std::optional<AdBreak> ad_break =
      FromManifestCue(presentation->ad_breaks.front());
  ASSERT_TRUE(ad_break.has_value());
  ad_break->pod.ads.push_back({.id = "fixture-ad",
                               .duration = penumbra::TimeDelta::FromSeconds(1),
                               .skippable = false,
                               .skip_offset = penumbra::TimeDelta::Unknown(),
                               .played = false,
                               .click_through_url = {}});
  const int64_t cue_time_us =
      presentation->ad_breaks.front().start.InMicroseconds();
  const penumbra::MediaTime cue_time =
      penumbra::MediaTime::FromMicroseconds(cue_time_us);
  ASSERT_TRUE(manager
                  ->SetBreaks({std::move(*ad_break)},
                              penumbra::TimeDelta::FromMicroseconds(
                                  cue_time_us + 10'000'000))
                  .ok);
  const std::vector<penumbra::MediaTime> cue_points = manager->CuePoints();
  ASSERT_EQ(cue_points.size(), 1U);
  EXPECT_EQ(cue_points.front(), cue_time);
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->OnContentTime(cue_time - penumbra::TimeDelta::FromSeconds(1),
                         cue_time, cue_time);
  ASSERT_TRUE(manager->InAdBreak());
  ASSERT_EQ(provider.started.size(), 1U);
  EXPECT_EQ(provider.started.front(), "fixture-ad");
  manager->Tick(penumbra::MediaTime::FromSeconds(3));
  ASSERT_EQ(content.restored.size(), 1U);
  EXPECT_EQ(content.position.InMicroseconds(), 3'000'000);
}

TEST_F(AdManagerTest, TableDrivenRollsTriggerAndRestoreContent) {
  enum class Trigger { kPreRoll, kMidRoll, kPostRoll };
  struct RollCase {
    std::string id;
    AdOffset offset;
    Trigger trigger;
  };
  const std::vector<RollCase> cases = {
      {"pre", {.kind = OffsetKind::kStart, .value = 0.0}, Trigger::kPreRoll},
      {"mid",
       {.kind = OffsetKind::kPercentage, .value = 50.0},
       Trigger::kMidRoll},
      {"post", {.kind = OffsetKind::kEnd, .value = 0.0}, Trigger::kPostRoll},
  };
  for (const RollCase& test_case : cases) {
    ResetManager();
    SetBreaks({Break(test_case.id, test_case.offset)});
    manager->StartContent(penumbra::MediaTime::Zero());
    if (test_case.trigger == Trigger::kMidRoll) {
      manager->OnContentTime(penumbra::MediaTime::FromSeconds(4),
                             penumbra::MediaTime::FromSeconds(5),
                             penumbra::MediaTime::FromSeconds(5));
    } else if (test_case.trigger == Trigger::kPostRoll) {
      manager->ContentEnded(penumbra::MediaTime::FromSeconds(10));
      EXPECT_TRUE(manager->EndedPending());
      EXPECT_EQ(content.ended, 0);
    }
    EXPECT_TRUE(manager->InAdBreak());
    CompleteActive(penumbra::MediaTime::FromSeconds(11));
    EXPECT_FALSE(manager->InAdBreak());
    ASSERT_EQ(content.restored.size(), 1U);
    EXPECT_EQ(content.position.InMicroseconds(), 3'000'000);
    EXPECT_EQ(content.tracks,
              (std::vector<std::string>{"audio-en", "video-main"}));
    EXPECT_EQ(content.begins, 1);
    EXPECT_EQ(content.ended, test_case.trigger == Trigger::kPostRoll ? 1 : 0);
    EXPECT_FALSE(manager->EndedPending());
  }
}

TEST_F(AdManagerTest, EndedDispatchesOnceWhenThereIsNoPostRoll) {
  SetBreaks({Break("mid", {.kind = OffsetKind::kAbsolute, .value = 2.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->ContentEnded(penumbra::MediaTime::FromSeconds(10));
  EXPECT_FALSE(manager->EndedPending());
  EXPECT_EQ(content.ended, 1);
}

TEST_F(AdManagerTest, SeekPolicySelectsBreaksCrossedBySeek) {
  const std::vector<SeekPolicy> policies = {SeekPolicy::kLast, SeekPolicy::kAll,
                                            SeekPolicy::kNone};
  const std::vector<std::size_t> expected_starts = {1, 3, 0};
  for (std::size_t case_index = 0; case_index < policies.size(); ++case_index) {
    options.seek_policy = policies[case_index];
    ResetManager();
    SetBreaks({Break("one", {.kind = OffsetKind::kAbsolute, .value = 2.0}),
               Break("two", {.kind = OffsetKind::kAbsolute, .value = 4.0}),
               Break("three", {.kind = OffsetKind::kAbsolute, .value = 6.0})});
    manager->StartContent(penumbra::MediaTime::Zero());
    manager->Seek(penumbra::MediaTime::Zero(),
                  penumbra::MediaTime::FromSeconds(8),
                  penumbra::MediaTime::FromSeconds(8));
    for (int index = 0; index < 4 && manager->InAdBreak(); ++index) {
      CompleteActive(penumbra::MediaTime::FromSeconds(8 + index));
    }
    EXPECT_EQ(provider.started.size(), expected_starts[case_index]);
    if (policies[case_index] == SeekPolicy::kLast) {
      ASSERT_EQ(provider.started.size(), 1U);
      EXPECT_EQ(provider.started.front(), "three-ad");
    }
  }
}

TEST_F(AdManagerTest, PlayedBreaksReplayOnlyWhenEnabled) {
  SetBreaks({Break("mid", {.kind = OffsetKind::kAbsolute, .value = 2.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                         penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(2));
  CompleteActive(penumbra::MediaTime::FromSeconds(3));
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                         penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(4));
  EXPECT_EQ(provider.started.size(), 1U);

  options.replay_played_breaks = true;
  ResetManager();
  SetBreaks({Break("mid", {.kind = OffsetKind::kAbsolute, .value = 2.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                         penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(2));
  CompleteActive(penumbra::MediaTime::FromSeconds(3));
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                         penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(4));
  EXPECT_EQ(provider.started.size(), 2U);

  ResetManager();
  SetBreaks({Break("post", {.kind = OffsetKind::kEnd, .value = 0.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->ContentEnded(penumbra::MediaTime::FromSeconds(10));
  CompleteActive(penumbra::MediaTime::FromSeconds(11));
  EXPECT_EQ(content.ended, 1);
  EXPECT_FALSE(manager->InAdBreak());
  manager->ContentEnded(penumbra::MediaTime::FromSeconds(12));
  EXPECT_EQ(content.ended, 1);
}

TEST_F(AdManagerTest, ProviderFailuresAndTimeoutRestoreContentAndEmitAdErrors) {
  const std::vector<std::pair<ProviderStage, penumbra::MediaTime>> cases = {
      {ProviderStage::kPrepare, penumbra::MediaTime::FromSeconds(1)},
      {ProviderStage::kStart, penumbra::MediaTime::FromSeconds(1)},
      {ProviderStage::kAdvance, penumbra::MediaTime::FromSeconds(1)},
      {ProviderStage::kTimeout, penumbra::MediaTime::FromSeconds(32)},
  };
  for (const auto& [stage, now] : cases) {
    options.seek_policy = SeekPolicy::kLast;
    ResetManager();
    provider.fail_stage = stage;
    provider.complete_on_advance = false;
    SetBreaks({Break("mid", {.kind = OffsetKind::kAbsolute, .value = 2.0})});
    manager->StartContent(penumbra::MediaTime::Zero());
    manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                           penumbra::MediaTime::FromSeconds(2),
                           penumbra::MediaTime::FromSeconds(1));
    if (manager->InAdBreak()) {
      manager->Tick(now);
    }
    EXPECT_FALSE(manager->InAdBreak());
    EXPECT_EQ(content.restored.size(), 1U);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors.front().break_id, "mid");
    EXPECT_EQ(errors.front().code, umbra::base::ErrorCode::kAdsUnavailable);
  }
}

TEST_F(AdManagerTest, StartsEachCreativeWithItsScheduledBreakAndPodIndex) {
  AdBreak first = Break("first", {.kind = OffsetKind::kStart});
  AdBreak second = first;
  second.id = "second";
  second.pod.ads.push_back(first.pod.ads.front());
  SetBreaks({first, second});
  manager->StartContent(penumbra::MediaTime::Zero());
  CompleteActive();
  CompleteActive();
  CompleteActive();
  const std::vector<std::pair<std::string, std::size_t>> expected = {
      {"first", 0}, {"second", 0}, {"second", 1}};
  EXPECT_EQ(provider.scheduled, expected);
  EXPECT_EQ(provider.started, std::vector<std::string>(3, "first-ad"));
}

TEST_F(AdManagerTest, OnlyTheMediaWatchdogPollsAtTheDeadline) {
  for (const bool media_watchdog : {false, true}) {
    ResetManager();
    provider.media_watchdog = media_watchdog;
    SetBreaks({Break("pre", {.kind = OffsetKind::kStart})});
    manager->StartContent(penumbra::MediaTime::Zero());
    manager->Tick(penumbra::MediaTime::FromSeconds(30));
    EXPECT_FALSE(manager->InAdBreak());
    EXPECT_EQ(content.restored.size(), 1U);
    EXPECT_EQ(provider.polls, media_watchdog ? 1 : 0);
    if (media_watchdog) {
      EXPECT_TRUE(errors.empty());
    } else {
      ASSERT_EQ(errors.size(), 1U);
      EXPECT_EQ(errors.front().stage, ProviderStage::kTimeout);
    }
  }
}

TEST_F(AdManagerTest, MediaWatchdogTracksCreativeTimeAcrossAPod) {
  std::vector<penumbra::TimeDelta> reported;
  options.on_break_progress = [&reported](const AdBreak&,
                                          penumbra::TimeDelta elapsed) {
    reported.push_back(elapsed);
  };
  ResetManager();
  provider.media_watchdog = true;
  provider.complete_on_advance = false;
  AdBreak pod = Break("pod", {.kind = OffsetKind::kStart});
  pod.pod.ads.push_back(Break("second", {}).pod.ads.front());
  SetBreaks({pod});
  manager->StartContent(penumbra::MediaTime::Zero());
  provider.media_time = penumbra::TimeDelta::FromSeconds(1);
  manager->Tick(penumbra::MediaTime::FromSeconds(30));
  provider.media_time = penumbra::TimeDelta::FromSeconds(2);
  provider.complete_on_advance = true;
  manager->Tick(penumbra::MediaTime::FromSeconds(60));
  provider.complete_on_advance = false;
  provider.media_time = penumbra::TimeDelta::FromSeconds(1);
  manager->Tick(penumbra::MediaTime::FromSeconds(90));
  ASSERT_TRUE(manager->InAdBreak());
  provider.media_time = penumbra::TimeDelta::Zero();
  manager->Tick(penumbra::MediaTime::FromSeconds(119));
  provider.media_time = penumbra::TimeDelta::FromSeconds(1);
  manager->Tick(penumbra::MediaTime::FromSeconds(120));
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors.front().stage, ProviderStage::kTimeout);
  EXPECT_EQ(errors.front().ad_id, "second-ad");
  EXPECT_EQ(content.restored.size(), 1U);
  using penumbra::TimeDelta;
  const std::vector<TimeDelta> expected = {
      TimeDelta::Zero(), TimeDelta::FromSeconds(1), TimeDelta::FromSeconds(2),
      TimeDelta::FromSeconds(3), TimeDelta::FromSeconds(3)};
  EXPECT_EQ(reported, expected);
}

TEST_F(AdManagerTest, MediaWatchdogRearmsAfterExplicitPause) {
  for (const bool poll_while_paused : {false, true}) {
    ResetManager();
    provider.media_watchdog = true;
    provider.complete_on_advance = false;
    SetBreaks({Break("pre", {.kind = OffsetKind::kStart})});
    manager->StartContent(penumbra::MediaTime::Zero());
    if (poll_while_paused) {
      provider.paused = true;
      manager->Tick(penumbra::MediaTime::FromSeconds(60));
      manager->Tick(penumbra::MediaTime::FromSeconds(120));
      provider.paused = false;
    } else {
      provider.resumed = true;
    }
    manager->Tick(penumbra::MediaTime::FromSeconds(180));
    manager->Tick(penumbra::MediaTime::FromSeconds(209));
    ASSERT_TRUE(manager->InAdBreak());
    manager->Tick(penumbra::MediaTime::FromSeconds(210));
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors.front().stage, ProviderStage::kTimeout);
    EXPECT_EQ(content.restored.size(), 1U);
  }
}

TEST_F(AdManagerTest, ReportsEachTerminalMediaSampleBeforeLeavingItsCreative) {
  using penumbra::TimeDelta;
  std::vector<std::pair<std::size_t, TimeDelta>> reported;
  options.on_break_progress = [this, &reported](const AdBreak& ad_break,
                                                TimeDelta elapsed) {
    reported.emplace_back(ad_break.pod.position, elapsed);
    if (reported.size() <= 2) {
      manager->Tick(penumbra::MediaTime::FromSeconds(30));
    }
  };
  ResetManager();
  provider.media_watchdog = true;
  AdBreak pod = Break("pod", {.kind = OffsetKind::kStart});
  pod.pod.ads.push_back(Break("second", {}).pod.ads.front());
  SetBreaks({pod});
  manager->StartContent(penumbra::MediaTime::Zero());
  provider.media_time = TimeDelta::FromSeconds(2);
  CompleteActive(penumbra::MediaTime::FromSeconds(30));
  CompleteActive(penumbra::MediaTime::FromSeconds(60));

  const std::vector<std::pair<std::size_t, TimeDelta>> expected = {
      {0, TimeDelta::Zero()},
      {0, TimeDelta::FromSeconds(2)},
      {1, TimeDelta::FromSeconds(4)}};
  EXPECT_EQ(reported, expected);
  EXPECT_EQ(provider.polls, 2);
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_TRUE(errors.empty());
}

TEST_F(AdManagerTest, ReportsEachBreakFromItsStartToItsEnd) {
  std::vector<std::pair<std::string, std::int64_t>> progress;
  std::vector<std::string> ended;
  std::vector<std::size_t> resumed_before_end;
  options.on_break_progress = [&](const AdBreak& ad_break,
                                  penumbra::TimeDelta elapsed) {
    progress.emplace_back(ad_break.id, elapsed.InMicroseconds());
  };
  options.on_break_end = [&](const AdBreak& ad_break) {
    ended.push_back(ad_break.id);
    resumed_before_end.push_back(content.restored.size());
  };
  ResetManager();
  provider.complete_on_advance = false;
  SetBreaks({Break("pre", {.kind = OffsetKind::kStart, .value = 0.0}),
             Break("mid", {.kind = OffsetKind::kAbsolute, .value = 5.0})});
  manager->StartContent(penumbra::MediaTime::FromSeconds(100));
  manager->Tick(penumbra::MediaTime::FromMicroseconds(101'500'000));
  provider.complete_on_advance = true;
  manager->Tick(penumbra::MediaTime::FromSeconds(102));
  EXPECT_FALSE(manager->InAdBreak());
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(4),
                         penumbra::MediaTime::FromSeconds(5),
                         penumbra::MediaTime::FromSeconds(110));
  EXPECT_TRUE(manager->InAdBreak());
  manager->Tick(penumbra::MediaTime::FromSeconds(112));
  EXPECT_EQ(progress, (std::vector<std::pair<std::string, std::int64_t>>{
                          {"pre", 0}, {"pre", 1'500'000}, {"mid", 0}}));
  EXPECT_EQ(ended, (std::vector<std::string>{"pre", "mid"}));
  EXPECT_EQ(resumed_before_end, (std::vector<std::size_t>{0, 1}));
}

TEST_F(AdManagerTest, AFailedBreakStillReportsItsEnd) {
  std::vector<std::string> started;
  std::vector<std::string> ended;
  options.on_break_progress = [&](const AdBreak& ad_break,
                                  penumbra::TimeDelta elapsed) {
    EXPECT_EQ(elapsed, penumbra::TimeDelta::Zero());
    started.push_back(ad_break.id);
  };
  options.on_break_end = [&](const AdBreak& ad_break) {
    ended.push_back(ad_break.id);
  };
  ResetManager();
  provider.fail_stage = ProviderStage::kPrepare;
  SetBreaks({Break("pre", {.kind = OffsetKind::kStart, .value = 0.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_EQ(started, (std::vector<std::string>{"pre"}));
  EXPECT_EQ(ended, (std::vector<std::string>{"pre"}));
}

TEST_F(AdManagerTest, RejectsReplacementDuringPrerollAndPreservesQueue) {
  SetBreaks({Break("first", {.kind = OffsetKind::kStart}),
             Break("second", {.kind = OffsetKind::kStart})});
  manager->StartContent(penumbra::MediaTime::Zero());
  ASSERT_TRUE(manager->InAdBreak());
  EXPECT_EQ(content.begins, 0);

  EXPECT_FALSE(
      manager
          ->SetBreaks({Break("replacement", {.kind = OffsetKind::kEnd})},
                      penumbra::TimeDelta::FromSeconds(10))
          .ok);
  EXPECT_EQ(manager->CuePoints().size(), 2U);
  CompleteActive(penumbra::MediaTime::FromSeconds(1));
  ASSERT_TRUE(manager->InAdBreak());
  ASSERT_EQ(provider.started.size(), 2U);
  EXPECT_EQ(provider.started.back(), "second-ad");
  EXPECT_EQ(content.begins, 0);
  CompleteActive(penumbra::MediaTime::FromSeconds(2));
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_EQ(content.restored.size(), 2U);
  EXPECT_EQ(content.begins, 1);
  EXPECT_TRUE(errors.empty());
  EXPECT_TRUE(
      manager
          ->SetBreaks({Break("replacement", {.kind = OffsetKind::kEnd})},
                      penumbra::TimeDelta::FromSeconds(10))
          .ok);
}

TEST_F(AdManagerTest, RejectsReplacementDuringMidrollAndRestoresSnapshot) {
  SetBreaks({Break("mid", {.kind = OffsetKind::kAbsolute, .value = 2.0})});
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->OnContentTime(penumbra::MediaTime::FromSeconds(1),
                         penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(2));
  ASSERT_TRUE(manager->InAdBreak());
  content.position = penumbra::MediaTime::FromSeconds(8);
  content.tracks.clear();
  EXPECT_FALSE(manager->SetBreaks({}, penumbra::TimeDelta::FromSeconds(10)).ok);
  ASSERT_EQ(manager->CuePoints().size(), 1U);
  CompleteActive(penumbra::MediaTime::FromSeconds(3));
  EXPECT_FALSE(manager->InAdBreak());
  ASSERT_EQ(content.restored.size(), 1U);
  EXPECT_EQ(content.position, penumbra::MediaTime::FromSeconds(3));
  EXPECT_EQ(content.tracks,
            (std::vector<std::string>{"audio-en", "video-main"}));
}

TEST_F(AdManagerTest, EmptyPodCompletesWithoutPausingContent) {
  AdBreak empty;
  empty.id = "empty";
  empty.offset = {.kind = OffsetKind::kStart, .value = 0.0};
  SetBreaks({empty});
  manager->StartContent(penumbra::MediaTime::Zero());
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_EQ(content.pauses, 0);
  EXPECT_TRUE(errors.empty());
}

class AdRestrictionTest : public AdManagerTest {
 protected:
  void SetUp() override {
    options.on_restriction = [this](const AdRestrictionEvent& event) {
      restrictions.push_back(event);
    };
    ResetManager();
    provider.complete_on_advance = false;
  }

  void EnterBreak(AdBreak ad_break, int64_t offset_seconds) {
    ad_break.offset = {.kind = OffsetKind::kAbsolute,
                       .value = static_cast<double>(offset_seconds)};
    SetBreaks({std::move(ad_break)});
    manager->StartContent(penumbra::MediaTime::Zero());
    manager->OnContentTime(penumbra::MediaTime::FromSeconds(offset_seconds - 1),
                           penumbra::MediaTime::FromSeconds(offset_seconds),
                           penumbra::MediaTime::FromSeconds(offset_seconds));
    ASSERT_TRUE(manager->InAdBreak());
  }

  std::vector<AdRestrictionEvent> restrictions;
};

TEST_F(AdRestrictionTest, SkipRestrictedAdRejectsForwardSeekWithTypedEvent) {
  AdBreak ad_break = Break("mid", {});
  ad_break.restrict_skip = true;
  EnterBreak(std::move(ad_break), 2);
  content.position = penumbra::MediaTime::FromSeconds(2);
  const SeekOutcome outcome = manager->Seek(
      penumbra::MediaTime::FromSeconds(2), penumbra::MediaTime::FromSeconds(8),
      penumbra::MediaTime::FromSeconds(3));
  EXPECT_FALSE(outcome.accepted);
  EXPECT_TRUE(outcome.queued_break_ids.empty());
  EXPECT_EQ(content.position, penumbra::MediaTime::FromSeconds(2));
  ASSERT_EQ(restrictions.size(), 1U);
  EXPECT_EQ(restrictions[0].kind, RestrictionKind::kSeekDuringAd);
  EXPECT_EQ(restrictions[0].break_id, "mid");
  EXPECT_EQ(restrictions[0].ad_id, "mid-ad");
  EXPECT_TRUE(manager->InAdBreak());
}

TEST_F(AdRestrictionTest, SkipRestrictedAdAllowsBackwardSeek) {
  AdBreak ad_break = Break("mid", {});
  ad_break.restrict_skip = true;
  EnterBreak(std::move(ad_break), 2);
  const SeekOutcome outcome = manager->Seek(
      penumbra::MediaTime::FromSeconds(2), penumbra::MediaTime::FromSeconds(1),
      penumbra::MediaTime::FromSeconds(3));
  EXPECT_TRUE(outcome.accepted);
  EXPECT_TRUE(restrictions.empty());
  EXPECT_EQ(content.position, penumbra::MediaTime::FromSeconds(1));
}

TEST_F(AdRestrictionTest, SkipRestrictedAdRejectsRatesAboveOne) {
  AdBreak ad_break = Break("mid", {});
  ad_break.restrict_skip = true;
  EnterBreak(std::move(ad_break), 2);
  EXPECT_FALSE(manager->AllowRate(2.0));
  EXPECT_FALSE(manager->AllowRate(1.25));
  EXPECT_TRUE(manager->AllowRate(1.0));
  EXPECT_TRUE(manager->AllowRate(0.5));
  ASSERT_EQ(restrictions.size(), 2U);
  EXPECT_EQ(restrictions[0].kind, RestrictionKind::kRateDuringAd);
  EXPECT_EQ(restrictions[1].break_id, "mid");
}

TEST_F(AdRestrictionTest, UnrestrictedAdAndContentAllowSeekAndRate) {
  EXPECT_TRUE(manager->AllowRate(2.0));
  EnterBreak(Break("mid", {}), 2);
  EXPECT_TRUE(manager->AllowRate(2.0));
  EXPECT_TRUE(manager
                  ->Seek(penumbra::MediaTime::FromSeconds(2),
                         penumbra::MediaTime::FromSeconds(8),
                         penumbra::MediaTime::FromSeconds(3))
                  .accepted);
  EXPECT_TRUE(restrictions.empty());
}

TEST_F(AdRestrictionTest, RestrictionLiftsWhenTheBreakEnds) {
  AdBreak ad_break = Break("mid", {});
  ad_break.restrict_skip = true;
  EnterBreak(std::move(ad_break), 2);
  provider.complete_on_advance = true;
  manager->Tick(penumbra::MediaTime::FromSeconds(3));
  ASSERT_FALSE(manager->InAdBreak());
  EXPECT_TRUE(manager->AllowRate(2.0));
  EXPECT_TRUE(manager
                  ->Seek(penumbra::MediaTime::FromSeconds(3),
                         penumbra::MediaTime::FromSeconds(8),
                         penumbra::MediaTime::FromSeconds(4))
                  .accepted);
  EXPECT_TRUE(restrictions.empty());
}

TEST_F(AdRestrictionTest, SeekOverTwoBreaksPlaysOnlyTheLaterOne) {
  const AdBreak first =
      Break("first", {.kind = OffsetKind::kAbsolute, .value = 2.0});
  const AdBreak second =
      Break("second", {.kind = OffsetKind::kAbsolute, .value = 4.0});
  SetBreaks({first, second});
  manager->StartContent(penumbra::MediaTime::Zero());
  const SeekOutcome outcome = manager->Seek(
      penumbra::MediaTime::FromSeconds(1), penumbra::MediaTime::FromSeconds(6),
      penumbra::MediaTime::FromSeconds(1));
  EXPECT_TRUE(outcome.accepted);
  EXPECT_EQ(outcome.queued_break_ids, (std::vector<std::string>{"second"}));
  EXPECT_EQ(provider.prepared, (std::vector<std::string>{"second"}));
  provider.complete_on_advance = true;
  manager->Tick(penumbra::MediaTime::FromSeconds(2));
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_EQ(content.position, penumbra::MediaTime::FromSeconds(6));
  EXPECT_EQ(provider.prepared, (std::vector<std::string>{"second"}));
}

TEST_F(AdRestrictionTest,
       JumpRestrictedBreakIsPlayedEvenWhenPolicyWouldSkipIt) {
  AdBreak first = Break("first", {.kind = OffsetKind::kAbsolute, .value = 2.0});
  first.restrict_jump = true;
  const AdBreak second =
      Break("second", {.kind = OffsetKind::kAbsolute, .value = 4.0});
  SetBreaks({first, second});
  manager->StartContent(penumbra::MediaTime::Zero());
  const SeekOutcome outcome = manager->Seek(
      penumbra::MediaTime::FromSeconds(1), penumbra::MediaTime::FromSeconds(6),
      penumbra::MediaTime::FromSeconds(1));
  EXPECT_EQ(outcome.queued_break_ids,
            (std::vector<std::string>{"first", "second"}));
  provider.complete_on_advance = true;
  manager->Tick(penumbra::MediaTime::FromSeconds(2));
  manager->Tick(penumbra::MediaTime::FromSeconds(3));
  EXPECT_EQ(provider.prepared, (std::vector<std::string>{"first", "second"}));
  EXPECT_FALSE(manager->InAdBreak());
  EXPECT_EQ(content.position, penumbra::MediaTime::FromSeconds(6));
}

TEST_F(AdRestrictionTest, JumpRestrictedBreakIgnoresNoneSeekPolicy) {
  options.seek_policy = SeekPolicy::kNone;
  ResetManager();
  AdBreak ad_break =
      Break("gate", {.kind = OffsetKind::kAbsolute, .value = 2.0});
  ad_break.restrict_jump = true;
  SetBreaks({ad_break});
  manager->StartContent(penumbra::MediaTime::Zero());
  const SeekOutcome outcome = manager->Seek(
      penumbra::MediaTime::FromSeconds(1), penumbra::MediaTime::FromSeconds(6),
      penumbra::MediaTime::FromSeconds(1));
  EXPECT_EQ(outcome.queued_break_ids, (std::vector<std::string>{"gate"}));
  EXPECT_TRUE(manager->InAdBreak());
}

TEST_F(AdRestrictionTest, MarkersFollowTimelineOccupiesAndStyle) {
  AdBreak point = Break("point", {.kind = OffsetKind::kAbsolute, .value = 2.0});
  AdBreak range = Break("range", {.kind = OffsetKind::kAbsolute, .value = 5.0});
  range.timeline_occupies = TimelineOccupies::kRange;
  range.timeline_style = TimelineStyle::kPrimary;
  range.scheduled_duration = penumbra::TimeDelta::FromSeconds(30);
  AdBreak open_range =
      Break("open", {.kind = OffsetKind::kAbsolute, .value = 8.0});
  open_range.timeline_occupies = TimelineOccupies::kRange;
  point.scheduled_duration = penumbra::TimeDelta::FromSeconds(10);
  SetBreaks({range, open_range, point});
  const std::vector<AdMarker> markers = manager->Markers();
  ASSERT_EQ(markers.size(), 3U);
  EXPECT_EQ(markers[0].break_id, "point");
  EXPECT_EQ(markers[0].start, penumbra::MediaTime::FromSeconds(2));
  EXPECT_EQ(markers[0].occupies, TimelineOccupies::kPoint);
  EXPECT_FALSE(markers[0].duration.is_finite());
  EXPECT_EQ(markers[0].style, TimelineStyle::kHighlight);
  EXPECT_EQ(markers[1].break_id, "range");
  EXPECT_EQ(markers[1].occupies, TimelineOccupies::kRange);
  EXPECT_EQ(markers[1].style, TimelineStyle::kPrimary);
  EXPECT_EQ(markers[1].duration, penumbra::TimeDelta::FromSeconds(30));
  EXPECT_FALSE(markers[2].duration.is_finite());
  EXPECT_FALSE(markers[2].played);
}

TEST_F(AdRestrictionTest, MarkersReportPlayedBreaks) {
  SetBreaks({Break("pre", {.kind = OffsetKind::kStart})});
  provider.complete_on_advance = true;
  manager->StartContent(penumbra::MediaTime::Zero());
  manager->Tick(penumbra::MediaTime::FromSeconds(1));
  const std::vector<AdMarker> markers = manager->Markers();
  ASSERT_EQ(markers.size(), 1U);
  EXPECT_TRUE(markers[0].played);
}

TEST(AdManifestBridgeTest, InterstitialRestrictionsAndTimelineReachTheBreak) {
  umbra::manifest::AdBreak cue;
  cue.id = "interstitial";
  cue.start = penumbra::MediaTime::FromSeconds(5);
  cue.duration = penumbra::TimeDelta::FromSeconds(15);
  umbra::manifest::HlsInterstitial interstitial;
  interstitial.restrict_skip = true;
  interstitial.restrict_jump = true;
  interstitial.timeline_occupies =
      umbra::manifest::InterstitialTimelineOccupies::kRange;
  interstitial.timeline_style =
      umbra::manifest::InterstitialTimelineStyle::kPrimary;
  cue.interstitial = interstitial;
  const std::optional<AdBreak> ad_break = FromManifestCue(cue);
  ASSERT_TRUE(ad_break.has_value());
  EXPECT_TRUE(ad_break->restrict_skip);
  EXPECT_TRUE(ad_break->restrict_jump);
  EXPECT_EQ(ad_break->timeline_occupies, TimelineOccupies::kRange);
  EXPECT_EQ(ad_break->timeline_style, TimelineStyle::kPrimary);

  cue.interstitial.reset();
  const std::optional<AdBreak> plain = FromManifestCue(cue);
  ASSERT_TRUE(plain.has_value());
  EXPECT_FALSE(plain->restrict_skip);
  EXPECT_FALSE(plain->restrict_jump);
  EXPECT_EQ(plain->timeline_occupies, TimelineOccupies::kPoint);
}

}
}
