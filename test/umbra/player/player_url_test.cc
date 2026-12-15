#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/time/time.h"
#include "fake_url_player.h"
#include "gtest/gtest.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/player/events.h"
#include "umbra/player/media_error.h"
#include "umbra/player/media_state.h"
#include "umbra/player/observability.h"
#include "umbra/player/player.h"
#include "umbra/player/statistics.h"

namespace umbra::player::test {
namespace {

constexpr std::string_view kHlsUrl = "https://example.test/vod/master.m3u8";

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

TEST_F(PlayerUrlTest, RequestingAvplayerPlaysTheUrlThroughTheUrlPlayer) {
  if (!kHonoured) {
    GTEST_SKIP() << "playback.path is an Apple setting";
  }
  Create();
  Prefer("avplayer");
  Load(std::string(kHlsUrl));
  EXPECT_EQ(port_.UrlPlayers().Created(), 1U);
  EXPECT_TRUE(resolved_.empty());
  ASSERT_NE(port_.UrlPlayers().Latest(), nullptr);
  EXPECT_EQ(port_.UrlPlayers().Latest()->Config().url, std::string(kHlsUrl));
  Do([this] {
    ASSERT_TRUE(
        port_.UrlPlayers().Latest()->Advance(absl::ZeroDuration()).ok());
  });
  Dispatch();
  EXPECT_EQ(player_->ready_state(), ReadyState::kHaveEnoughData);
  EXPECT_DOUBLE_EQ(player_->duration(), 10.0);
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

}
}
