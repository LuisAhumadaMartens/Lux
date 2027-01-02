#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/time/time.h"
#include "fake_url_player.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/url_player_types.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/player/events.h"
#include "umbra/player/media_error.h"
#include "umbra/player/media_state.h"
#include "umbra/player/observability.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings.h"
#include "umbra/player/statistics.h"
#include "umbra/player/text_track.h"

namespace umbra::player::test {
namespace {

constexpr std::string_view kHlsUrl = "https://example.test/vod/master.m3u8";

constexpr std::array<std::string_view, 3> kFixtureSettings{
    "buffer.forward_goal_ms", "buffer.start_threshold_ms",
    "buffer.rebuffer_threshold_ms"};

#ifdef __APPLE__
constexpr bool kHonoured = true;
#else
constexpr bool kHonoured = false;
#endif

class PlayerUrlTest : public PlayerFixture {
 protected:
  void SetUp() override {
    port_.UrlPlayers().SetCapabilities(
        penumbra::test::FullFakeUrlPlayerCapabilities());
    port_.UrlPlayers().Serve(std::string(kHlsUrl),
                             penumbra::test::FakeUrlMedia{});
    port_.UrlPlayers().Serve("https://example.test/vod/stream",
                             penumbra::test::FakeUrlMedia{});
  }

  [[nodiscard]] UnstableDebugStatistics Debug() const {
    const StatisticsSnapshot snapshot = player_->Statistics(true);
    EXPECT_TRUE(snapshot.unstable_debug.has_value());
    return snapshot.unstable_debug.value_or(UnstableDebugStatistics{});
  }

  [[nodiscard]] const LogRecord* PathLog() const {
    for (const LogRecord& record : logs_) {
      if (record.message == "playback path selected") {
        return &record;
      }
    }
    return nullptr;
  }

  void CaptureLogs() {
    options_.log_sink = [this](const LogRecord& record) {
      logs_.push_back(record);
    };
  }

  std::vector<LogRecord> logs_;
  std::vector<base::ErrorDetail> warnings_;
  Subscription warning_listener_;

  void CollectWarnings() {
    Do([this] {
      warning_listener_ = player_->AddEventListener<WarningEvent>(
          [this](const WarningEvent& event) {
            warnings_.push_back(event.detail);
          });
    });
  }

  [[nodiscard]] std::vector<std::string> Gaps() const {
    std::vector<std::string> gaps;
    for (const base::ErrorDetail& warning : warnings_) {
      if (warning.code != base::ErrorCode::kUrlPlayerApiGap) {
        continue;
      }
      const auto setting = warning.context.find("setting");
      if (setting == warning.context.end()) {
        gaps.push_back(warning.context.at("member"));
      } else if (std::ranges::find(kFixtureSettings, setting->second) ==
                 kFixtureSettings.end()) {
        gaps.push_back(setting->second);
      }
    }
    return gaps;
  }

  void Set(std::string_view key, const SettingValue& value) {
    Do([this, key, &value] {
      ASSERT_FALSE(player_->settings().Set(key, value).has_value());
    });
  }

  void Prefer(const std::string& path) {
    Do([this, &path] {
      ASSERT_FALSE(player_->settings().Set("playback.path", path).has_value());
    });
  }

  void Load(const std::string& url) {
    Do([this, &url] { player_->set_src(url); });
  }
};

TEST_F(PlayerUrlTest, AutoKeepsTheSamplePipelineForAnHlsSource) {
  Create();
  Prefer("auto");
  SetSrc(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  ASSERT_EQ(resolved_.size(), 1U);
  EXPECT_EQ(resolved_.front(), std::string(kHlsUrl));
}

TEST_F(PlayerUrlTest, PlaybackHistoryUsesTheUrlPlayersBufferedRange) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  Do([this] {
    auto* latest = port_.UrlPlayers().Latest();
    ASSERT_NE(latest, nullptr);
    ASSERT_TRUE(latest->Advance(absl::ZeroDuration()).ok());
  });
  Do([this] {
    bandwidth_estimate_ = {.bits_per_second = 3'000'000, .measured = true};
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 1U);
    EXPECT_EQ(history.front().sample.buffer_ahead_ms, 4000);
    EXPECT_FALSE(history.front().sample.bandwidth_bps.has_value());
  });
}

TEST_F(PlayerUrlTest, RequestingAvplayerPlaysTheUrlThroughTheUrlPlayer) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  penumbra::test::FakeUrlMedia media;
  media.interstitials = {{.id = "midroll",
                          .start = penumbra::MediaTime::FromSeconds(1),
                          .duration = penumbra::TimeDelta::FromSeconds(3),
                          .restrict_skip = true,
                          .restrict_jump = true}};
  port_.UrlPlayers().Serve(std::string(kHlsUrl), std::move(media));
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
  EXPECT_TRUE(resolved_.empty());
  ASSERT_NE(port_.UrlPlayers().Latest(), nullptr);
  EXPECT_EQ(port_.UrlPlayers().Latest()->Config().url, std::string(kHlsUrl));
  EXPECT_FALSE(port_.UrlPlayers().Latest()->Config().present_interstitials);
  Do([this] {
    ASSERT_TRUE(
        port_.UrlPlayers().Latest()->Advance(absl::ZeroDuration()).ok());
  });
  Dispatch();
  EXPECT_EQ(player_->ready_state(), ReadyState::kHaveEnoughData);
  EXPECT_DOUBLE_EQ(player_->duration(), 10.0);
  StartPlayback();
  Do([this] {
    ASSERT_TRUE(port_.UrlPlayers().Latest()->Advance(absl::Seconds(2)).ok());
  });
  Dispatch();
  Do([this] {
    EXPECT_DOUBLE_EQ(player_->current_time(), 2.0);
    EXPECT_DOUBLE_EQ(player_->content_time(), 2.0);
    EXPECT_TRUE(player_->ad_breaks().empty());
    EXPECT_FALSE(player_->current_ad_break().has_value());
    EXPECT_TRUE(std::isnan(player_->current_ad_break_time()));
  });
}

TEST_F(PlayerUrlTest, SeeksLeaveAnInterruptedMandatoryBreakUnplayed) {
  using penumbra::MediaTime;
  using penumbra::TimeDelta;
  penumbra::test::FakeUrlMedia media;
  media.interstitials = {{.id = "midroll",
                          .start = MediaTime::FromSeconds(2),
                          .duration = TimeDelta::FromSeconds(3),
                          .resume_offset = TimeDelta::Zero(),
                          .restrict_skip = true,
                          .restrict_jump = true}};
  port_.UrlPlayers().Serve(std::string(kHlsUrl), std::move(media));
  Create();
  Set("ads.seek.play_skipped_breaks", std::string("none"));
  Do([this] {
    internal::PlayerAccess::SetSrcWithUrlInterstitials(*player_,
                                                       std::string(kHlsUrl));
  });
  auto* fake = port_.UrlPlayers().Latest();
  ASSERT_NE(fake, nullptr);
  ASSERT_TRUE(fake->Config().present_interstitials);
  Do([this] { ASSERT_TRUE(player_->set_current_time(7.0)); });
  EXPECT_TRUE(fake->Seeks().empty());
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::ZeroDuration()).ok()); });
  Dispatch();
  EXPECT_EQ(fake->Seeks(), (std::vector{MediaTime::FromSeconds(2)}));
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::ZeroDuration()).ok()); });
  StartPlayback();
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::Seconds(1)).ok()); });
  Dispatch();
  Do([this] {
    ASSERT_TRUE(player_->current_ad_break());
    EXPECT_EQ(player_->current_ad_break()->id, "midroll");
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 1.0);
    ASSERT_TRUE(player_->set_current_time(2.0));
    ASSERT_TRUE(player_->set_current_time(7.0));
  });
  EXPECT_EQ(fake->Seeks(),
            (std::vector{MediaTime::FromSeconds(2), MediaTime::FromSeconds(2),
                         MediaTime::FromSeconds(2)}));
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::ZeroDuration()).ok()); });
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::Seconds(1)).ok()); });
  Dispatch();
  Do([this] {
    ASSERT_TRUE(player_->current_ad_break());
    EXPECT_EQ(player_->current_ad_break()->id, "midroll");
    ASSERT_TRUE(player_->set_current_time(1.0));
  });
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::ZeroDuration()).ok()); });
  Dispatch();
  Do([this] {
    EXPECT_FALSE(player_->current_ad_break());
    ASSERT_TRUE(player_->set_current_time(7.0));
  });
  EXPECT_EQ(fake->Seeks(),
            (std::vector{MediaTime::FromSeconds(2), MediaTime::FromSeconds(2),
                         MediaTime::FromSeconds(2), MediaTime::FromSeconds(1),
                         MediaTime::FromSeconds(2)}));
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::ZeroDuration()).ok()); });
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::Seconds(1)).ok()); });
  Dispatch();
  Do([this] {
    ASSERT_TRUE(player_->current_ad_break());
    EXPECT_EQ(player_->current_ad_break()->id, "midroll");
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), 1.0);
  });
  Do([fake] { ASSERT_TRUE(fake->Advance(absl::Seconds(2)).ok()); });
  Dispatch();
  EXPECT_EQ(
      fake->Seeks(),
      (std::vector{MediaTime::FromSeconds(2), MediaTime::FromSeconds(2),
                   MediaTime::FromSeconds(2), MediaTime::FromSeconds(1),
                   MediaTime::FromSeconds(2), MediaTime::FromSeconds(7)}));
}

TEST_F(PlayerUrlTest, ASourceTypeHintMakesAnExtensionlessUrlHls) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Do([this] {
    ASSERT_FALSE(player_->settings()
                     .Set("source.type_hint", std::string("hls"))
                     .has_value());
  });
  Load("https://example.test/vod/stream");
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
}

TEST_F(PlayerUrlTest, AnUnknownSourceTypeIsNotSentToTheUrlPlayer) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load("https://example.test/vod/stream");
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->detail().code,
            base::ErrorCode::kPlaybackPathUnavailable);
  EXPECT_EQ(player_->error()->detail().context.at("reason"),
            "unsupported_source");
}

TEST_F(PlayerUrlTest, ASourceThatIsNotHlsFailsTheLoadWhenAvplayerIsRequired) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load("https://example.test/vod/movie.mp4");
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->code(), MediaErrorCode::kSrcNotSupported);
  EXPECT_EQ(player_->error()->detail().code,
            base::ErrorCode::kPlaybackPathUnavailable);
}

TEST_F(PlayerUrlTest,
       APortWithoutAUrlPlayerFailsTheLoadWhenAvplayerIsRequired) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  port_.UrlPlayers().SetCapabilities({});
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  EXPECT_TRUE(resolved_.empty());
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->detail().context.at("reason"), "no_url_player");
}

TEST_F(PlayerUrlTest, ExplicitSettingsThePlatformIgnoresAreWarnings) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  std::vector<base::ErrorDetail> warnings;
  Subscription listener;
  Do([&] {
    listener = player_->AddEventListener<WarningEvent>(
        [&warnings](const WarningEvent& event) {
          warnings.push_back(event.detail);
        });
    player_->set_src(std::string(kHlsUrl));
  });
  Dispatch();
  ASSERT_EQ(warnings.size(), 3U);
  for (const base::ErrorDetail& warning : warnings) {
    EXPECT_EQ(warning.code, base::ErrorCode::kUrlPlayerApiGap);
    EXPECT_EQ(warning.context.at("gap"), "unhonoured_setting");
    EXPECT_EQ(warning.context.at("setting").rfind("buffer.", 0), 0U);
  }
}

TEST_F(PlayerUrlTest, ConfiguredClearKeyLicenceSessionsReportTheDrmEventGaps) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Set("drm.servers.org_w3_clearkey", "https://licence.example.test/clearkey");
  CollectWarnings();
  Load(std::string(kHlsUrl));
  Dispatch();
  EXPECT_EQ(Gaps(),
            (std::vector<std::string>{"drm.servers.org_w3_clearkey",
                                      "keystatuschange", "drmsessionupdate"}));
}

TEST_F(PlayerUrlTest, LocalClearKeyKeysDoNotReportTheDrmEventGaps) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Set("drm.servers.org_w3_clearkey", "https://licence.example.test/clearkey");
  Set("drm.clearkey.keys",
      std::vector<std::string>{"00112233445566778899aabbccddeeff:"
                               "ffeeddccbbaa99887766554433221100"});
  CollectWarnings();
  Load(std::string(kHlsUrl));
  Dispatch();
  EXPECT_EQ(Gaps(), (std::vector<std::string>{"drm.clearkey.keys",
                                              "drm.servers.org_w3_clearkey"}));
}

TEST_F(PlayerUrlTest, ALiveSettingSetDuringASessionIsReportedOnce) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  Dispatch();
  CollectWarnings();
  Set("buffer.back_goal_ms", std::int64_t{20000});
  Dispatch();
  Set("buffer.back_goal_ms", std::int64_t{30000});
  Dispatch();
  EXPECT_EQ(Gaps(), (std::vector<std::string>{"buffer.back_goal_ms"}));
  EXPECT_EQ(warnings_.size(), 1U);
}

TEST_F(PlayerUrlTest, ASettingSetBetweenTheLoadAndLoadstartFollowsLoadstart) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  CollectWarnings();
  std::vector<std::string> order;
  Subscription load_start;
  Subscription warning;
  Do([&] {
    load_start = player_->AddEventListener<LoadStartEvent>(
        [&order](const LoadStartEvent&) { order.emplace_back("loadstart"); });
    warning = player_->AddEventListener<WarningEvent>(
        [&order](const WarningEvent& event) {
          order.push_back(event.detail.context.at("setting"));
        });
    player_->set_src(std::string(kHlsUrl));
    ASSERT_FALSE(player_->settings()
                     .Set("buffer.back_goal_ms", std::int64_t{20000})
                     .has_value());
  });
  Dispatch();
  ASSERT_FALSE(order.empty());
  EXPECT_EQ(order.front(), "loadstart");
  EXPECT_EQ(std::ranges::count(order, "buffer.back_goal_ms"), 1);
}

TEST_F(PlayerUrlTest, ANextLoadSettingSetDuringASessionWaitsForTheNextLoad) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  Dispatch();
  CollectWarnings();
  Set("live.target_latency_ms", std::int64_t{4000});
  Dispatch();
  EXPECT_TRUE(Gaps().empty());
  Load(std::string(kHlsUrl));
  Dispatch();
  EXPECT_EQ(Gaps(), (std::vector<std::string>{"live.target_latency_ms"}));
}

TEST_F(PlayerUrlTest, ALiveSettingSetOnThePipelinePathIsNotAGap) {
  Create();
  SetSrc("https://example.test/vod/movie.mp4");
  CollectWarnings();
  Set("buffer.back_goal_ms", std::int64_t{20000});
  Dispatch();
  EXPECT_TRUE(Gaps().empty());
}

TEST_F(PlayerUrlTest, ASettingTheUrlPlayerHonoursIsNotAWarning) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Do([this] {
    ASSERT_FALSE(player_->settings()
                     .Set("qoe.snapshot_interval_ms", std::int64_t{500})
                     .has_value());
  });
  std::vector<base::ErrorDetail> warnings;
  Subscription listener;
  Do([&] {
    listener = player_->AddEventListener<WarningEvent>(
        [&warnings](const WarningEvent& event) {
          warnings.push_back(event.detail);
        });
    player_->set_src(std::string(kHlsUrl));
  });
  Dispatch();
  for (const base::ErrorDetail& warning : warnings) {
    EXPECT_NE(warning.context.at("setting"), "qoe.snapshot_interval_ms");
  }
}

TEST_F(PlayerUrlTest, ALaterLoadOfAnotherSourceTypeReturnsToThePipeline) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
  Prefer("pipeline");
  SetSrc("https://example.test/vod/movie.mp4");
  EXPECT_EQ(port_.UrlPlayers().Active(), 0U);
  ASSERT_EQ(resolved_.size(), 1U);
  EXPECT_EQ(resolved_.front(), "https://example.test/vod/movie.mp4");
}

TEST_F(PlayerUrlTest, AutoReportsThePipelineAndTheDefaultReason) {
  CaptureLogs();
  Create();
  Prefer("auto");
  EXPECT_FALSE(Debug().playback_path.value.has_value());
  SetSrc(std::string(kHlsUrl));
  const UnstableDebugStatistics debug = Debug();
  EXPECT_EQ(debug.playback_path.value, PlaybackPathKind::kPipeline);
  EXPECT_EQ(debug.playback_path_reason.value, PlaybackPathReason::kDefault);
  EXPECT_EQ(debug.playback_path.stability, MetricStability::kUnstable);
  const LogRecord* record = PathLog();
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->fields.at("path"), "pipeline");
  EXPECT_EQ(record->fields.at("reason"), "default");
}

TEST_F(PlayerUrlTest, RequestingAvplayerReportsTheUrlPlayerAndWhy) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  CaptureLogs();
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  const UnstableDebugStatistics debug = Debug();
  EXPECT_EQ(debug.playback_path.value, PlaybackPathKind::kUrlPlayer);
  EXPECT_EQ(debug.playback_path_reason.value, PlaybackPathReason::kRequested);
  const LogRecord* record = PathLog();
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->fields.at("path"), "url_player");
  EXPECT_EQ(record->fields.at("reason"), "requested");
}

TEST_F(PlayerUrlTest, EveryLoadReplacesThePreviousDecision) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  ASSERT_EQ(Debug().playback_path.value, PlaybackPathKind::kUrlPlayer);
  Prefer("pipeline");
  SetSrc("https://example.test/vod/other.m3u8");
  EXPECT_EQ(Debug().playback_path.value, PlaybackPathKind::kPipeline);
  EXPECT_EQ(Debug().playback_path_reason.value, PlaybackPathReason::kRequested);
}

TEST_F(PlayerUrlTest, AFailedPathDecisionLeavesNoPathReported) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("auto");
  SetSrc(std::string(kHlsUrl));
  ASSERT_TRUE(Debug().playback_path.value.has_value());
  Prefer("avplayer");
  Load("https://example.test/vod/movie.mp4");
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_FALSE(Debug().playback_path.value.has_value());
  EXPECT_FALSE(Debug().playback_path_reason.value.has_value());
}

TEST_F(PlayerUrlTest, ClearingTheSourceClearsThePath) {
  Create();
  Prefer("auto");
  SetSrc(std::string(kHlsUrl));
  ASSERT_TRUE(Debug().playback_path.value.has_value());
  Load("");
  EXPECT_FALSE(Debug().playback_path.value.has_value());
}

class PlayerUrlTextTrackTest : public PlayerUrlTest {
 protected:
  void SetUp() override {
    if (!kHonoured) {
      GTEST_SKIP() << "playback.path is an Apple setting";
    }
    PlayerUrlTest::SetUp();
    penumbra::test::FakeUrlMedia media;
    media.text_tracks = {{.id = "en",
                          .label = "English",
                          .language = "en",
                          .descriptive = false,
                          .selected = true},
                         {.id = "es",
                          .label = "Spanish",
                          .language = "es",
                          .descriptive = false,
                          .selected = false}};
    port_.UrlPlayers().Serve(std::string(kHlsUrl), media);
  }

  void Start() {
    Create();
    Prefer("avplayer");
    Do([this] {
      added_ = player_->AddEventListener<TextTrackAddEvent>(
          [this](const TextTrackAddEvent&) { ++additions_; });
      removed_ = player_->AddEventListener<TextTrackRemoveEvent>(
          [this](const TextTrackRemoveEvent&) { ++removals_; });
      changed_ = player_->AddEventListener<TextTracksChangeEvent>(
          [this](const TextTracksChangeEvent&) { ++changes_; });
      warned_ = player_->AddEventListener<WarningEvent>(
          [this](const WarningEvent& event) {
            const auto member = event.detail.context.find("member");
            if (member != event.detail.context.end() &&
                member->second == "textTracks") {
              warnings_.push_back(event.detail.code);
            }
          });
    });
    Load(std::string(kHlsUrl));
    Settle();
  }

  void Settle() {
    Do([this] {
      ASSERT_TRUE(
          port_.UrlPlayers().Latest()->Advance(absl::ZeroDuration()).ok());
    });
    Dispatch();
  }

  void SetMode(size_t index, TextTrackMode mode) {
    Do([this, index, mode] {
      player_->text_tracks().item(index)->set_mode(mode);
    });
    Dispatch();
  }

  [[nodiscard]] std::vector<bool> Selected() {
    std::vector<bool> selected;
    const auto description = port_.UrlPlayers().Latest()->GetMediaDescription();
    EXPECT_TRUE(description.ok());
    if (description.ok()) {
      for (const penumbra::UrlTrack& track : description->text_tracks) {
        selected.push_back(track.selected);
      }
    }
    return selected;
  }

  [[nodiscard]] TextTrackMode Mode(size_t index) const {
    return player_->text_tracks().item(index)->mode();
  }

  Subscription added_;
  Subscription removed_;
  Subscription changed_;
  Subscription warned_;
  int additions_ = 0;
  int removals_ = 0;
  int changes_ = 0;
  std::vector<base::ErrorCode> warnings_;
};

TEST_F(PlayerUrlTextTrackTest, ListsTheStreamsTextTracksAsTextTracks) {
  Start();
  ASSERT_EQ(player_->text_tracks().length(), 2U);
  EXPECT_EQ(player_->text_tracks().item(0)->label(), "English");
  EXPECT_EQ(player_->text_tracks().item(1)->language(), "es");
  EXPECT_EQ(Mode(0), TextTrackMode::kShowing);
  EXPECT_EQ(Mode(1), TextTrackMode::kDisabled);
  EXPECT_EQ(additions_, 2);
}

TEST_F(PlayerUrlTextTrackTest, ShowingAndDisablingDriveThePlatformSelection) {
  Start();
  changes_ = 0;
  SetMode(1, TextTrackMode::kShowing);
  EXPECT_EQ(Selected(), (std::vector<bool>{false, true}));
  EXPECT_EQ(Mode(0), TextTrackMode::kDisabled);
  EXPECT_EQ(changes_, 2);
  SetMode(1, TextTrackMode::kDisabled);
  EXPECT_EQ(Selected(), (std::vector<bool>{false, false}));
  Settle();
  EXPECT_EQ(Mode(0), TextTrackMode::kDisabled);
  EXPECT_EQ(Mode(1), TextTrackMode::kDisabled);
  EXPECT_TRUE(warnings_.empty());
}

TEST_F(PlayerUrlTextTrackTest, WithoutTextSelectionAModeChangeIsAnApiGap) {
  auto capabilities = penumbra::test::FullFakeUrlPlayerCapabilities();
  capabilities.features.text_selection = false;
  port_.UrlPlayers().SetCapabilities(capabilities);
  Start();
  SetMode(1, TextTrackMode::kShowing);
  EXPECT_EQ(Mode(0), TextTrackMode::kShowing);
  EXPECT_EQ(Mode(1), TextTrackMode::kDisabled);
  EXPECT_EQ(Selected(), (std::vector<bool>{true, false}));
  EXPECT_EQ(warnings_,
            std::vector<base::ErrorCode>{base::ErrorCode::kUrlPlayerApiGap});
}

TEST_F(PlayerUrlTextTrackTest, ANewLoadRemovesTheStreamsTextTracks) {
  Start();
  Do([this] { player_->AddTextTrack(TextTrackKind::kCaptions, "app", "en"); });
  Do([this] { player_->set_src("https://example.test/vod/movie.mp4"); });
  Dispatch();
  ASSERT_EQ(player_->text_tracks().length(), 1U);
  EXPECT_EQ(player_->text_tracks().item(0)->label(), "app");
  EXPECT_EQ(removals_, 2);
}

TEST_F(PlayerUrlTest, TheUrlPlayerRefusesServerGuidedAndClientSideBreaks) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  ASSERT_EQ(port_.UrlPlayers().Created(), 1U);
  Do([this] {
    EXPECT_FALSE(
        player_->SetServerGuidedAdBreaks({{.id = "guided",
                                           .content_start = 10.0,
                                           .duration = 5.0,
                                           .resume_offset = std::nullopt}}));
    EXPECT_FALSE(
        player_->SetClientSideAdBreaks({{.id = "pre", .content_start = 0.0}}));
    EXPECT_FALSE(player_->SetStitchedAdBreaks(
        {{.id = "table", .start = 10.0, .duration = 5.0}}));
    EXPECT_TRUE(player_->ad_breaks().empty());
    EXPECT_FALSE(player_->error().has_value());
  });
}

TEST_F(PlayerUrlTest, StitchedBreaksPlayOnTheUrlPlayer) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  ASSERT_EQ(port_.UrlPlayers().Created(), 1U);
  Do([this] {
    EXPECT_TRUE(player_->SetStitchedAdBreaks(
        {{.id = "table", .start = 10.0, .duration = 5.0}}));
    EXPECT_FALSE(
        player_->SetServerGuidedAdBreaks({{.id = "guided",
                                           .content_start = 10.0,
                                           .duration = 5.0,
                                           .resume_offset = std::nullopt}}));
    EXPECT_EQ(player_->ad_breaks().size(), 1U);
  });
}

TEST_F(PlayerUrlTest, AnEarlyUnsupportedSignalPreventsUrlPlayerCreation) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  options_.log_sink = [this](const LogRecord& record) {
    if (record.message == "load requested") {
      EXPECT_TRUE(player_->SetClientSideAdBreaks(
          {{.id = "pre", .content_start = 0.0}}));
    }
  };
  Create();
  Prefer("avplayer");
  Set("ads.unsupported_model", std::string("fail"));
  std::vector<std::string> events;
  Subscription load_start;
  Subscription error;
  Do([&] {
    load_start = player_->AddEventListener<LoadStartEvent>(
        [&](const LoadStartEvent&) { events.emplace_back("loadstart"); });
    error = player_->AddEventListener<ErrorEvent>(
        [&](const ErrorEvent&) { events.emplace_back("error"); });
  });
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  Dispatch();
  EXPECT_EQ(events, (std::vector<std::string>{"loadstart", "error"}));
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->detail().code,
            base::ErrorCode::kAdModelUnavailable);
  EXPECT_EQ(player_->error()->detail().context.at("abandoned"),
            "client_side:playback_path");
}

TEST_F(PlayerUrlTest, ServerGuidedBreaksOnTheUrlPlayerFailTheLoadUnderFail) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Set("ads.unsupported_model", std::string("fail"));
  Load(std::string(kHlsUrl));
  ASSERT_EQ(port_.UrlPlayers().Created(), 1U);
  Do([this] {
    EXPECT_FALSE(
        player_->SetServerGuidedAdBreaks({{.id = "guided",
                                           .content_start = 10.0,
                                           .duration = 5.0,
                                           .resume_offset = std::nullopt}}));
  });
  Dispatch();
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->detail().code,
            base::ErrorCode::kAdModelUnavailable);
  EXPECT_EQ(player_->error()->detail().context.at("abandoned"),
            "server_guided:playback_path");
}

TEST_F(PlayerUrlTest, AFatalAdSignalCancelsTheDeferredUrlPlayerOpen) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Set("ads.unsupported_model", std::string("fail"));
  Do([this] { player_->set_preload(Preload::kNone); });
  Load(std::string(kHlsUrl));
  ASSERT_EQ(port_.UrlPlayers().Created(), 0U);
  Do([this] {
    EXPECT_FALSE(
        player_->SetClientSideAdBreaks({{.id = "pre", .content_start = 0.0}}));
    player_->set_preload(Preload::kAuto);
  });
  ASSERT_TRUE(player_->error().has_value());
  EXPECT_EQ(player_->error()->detail().code,
            base::ErrorCode::kAdModelUnavailable);
  EXPECT_EQ(port_.UrlPlayers().Created(), 0U);
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
}

}
}
