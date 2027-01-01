#include <string>

#include "fake_port.h"
#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/observability/metrics.h"
#include "umbra/observability/playback_history.h"
#include "umbra/player/player_access.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::player::test {
namespace {

class PlaybackHistoryPlayerTest : public PlayerFixture {};

TEST_F(PlaybackHistoryPlayerTest, SamplesStopAtGapsInVideoCoverage) {
  Create();
  SetSrc("https://example.test/gapped.mp4", 400);
  source_->Hold();
  Open();
  DeliverBatch(kVideoTrack, 1);
  Do([this] { source_->cursor_ms[kVideoTrack] = 300; });
  DeliverBatch(kVideoTrack, 1);
  DeliverBatch(kAudioTrack, 3);
  DeliverBatch(kAudioTrack, 1);
  ASSERT_FALSE(player_->error().has_value());
  PortState(penumbra::PlayerState::kReady);

  Do([&] {
    Fake()->SetMediaTime(penumbra::MediaTime::FromMilliseconds(50));
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 1U);
    EXPECT_EQ(history.back().sample.buffer_ahead_ms, 50);
    Fake()->SetMediaTime(penumbra::MediaTime::FromMilliseconds(200));
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 2U);
    EXPECT_EQ(history.back().sample.buffer_ahead_ms, 0);
  });
}

TEST_F(PlaybackHistoryPlayerTest, BufferedEndOfStreamHasFiniteSamples) {
  Create();
  SetSrc("https://example.test/short.mp4");
  Open();
  Preroll();
  Do([this] {
    source_->sink->OnEndOfStream(Fake()->Ticket(), kVideoTrack);
    source_->sink->OnEndOfStream(Fake()->Ticket(), kAudioTrack);
  });

  Do([&] {
    Fake()->SetMediaTime(penumbra::MediaTime::FromMilliseconds(100));
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 1U);
    ASSERT_TRUE(history.back().sample.buffer_ahead_ms.has_value());
    EXPECT_GT(*history.back().sample.buffer_ahead_ms, 0);
    EXPECT_LT(*history.back().sample.buffer_ahead_ms, 3'000);
    Fake()->SetMediaTime(penumbra::MediaTime::FromMilliseconds(3'000));
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 2U);
    EXPECT_EQ(history.back().sample.buffer_ahead_ms, 0);
  });
}

TEST_F(PlaybackHistoryPlayerTest, FatalErrorLeavesThePriorHistoryToAge) {
  Create();
  SetSrc("https://example.test/failure.mp4");
  Open();
  Preroll();

  Do([&] {
    bandwidth_estimate_ = {.bits_per_second = 2'000'000, .measured = true};
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
    ASSERT_EQ(internal::PlayerAccess::ReadPlaybackHistory(*player_).size(), 1U);
    source_->sink->OnSourceError(
        test::DetailFor(base::ErrorCode::kMediaCorrupt));
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 1U);
    EXPECT_EQ(history.front().age, observability::kPlaybackHistoryPeriod);
    EXPECT_EQ(history.front().sample.bandwidth_bps, 2'000'000U);
  });
}

TEST_F(PlaybackHistoryPlayerTest,
       CollectionIsIndependentOfQoeAndClearsOnReload) {
  Create();
  SetSrc("https://example.test/history.mp4");
  Open();
  Preroll();
  ASSERT_TRUE(
      settings_.Set(settings::Layer::kUser, settings::kQoeEnabled, false).ok());

  Do([&] {
    EXPECT_TRUE(internal::PlayerAccess::ReadPlaybackHistory(*player_).empty());
    bandwidth_estimate_ = {.bits_per_second = 1'000'000, .measured = false};
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 1U);
    ASSERT_TRUE(history.front().sample.buffer_ahead_ms.has_value());
    EXPECT_GT(*history.front().sample.buffer_ahead_ms, 0);
    EXPECT_FALSE(history.front().sample.bandwidth_bps.has_value());
    internal::PlayerAccess::ReportMetric(*player_,
                                         observability::PlaybackStart{500});
    EXPECT_FALSE(
        player_->Statistics().average_initial_startup_time_s.value.has_value());
    bandwidth_estimate_ = {.bits_per_second = 2'000'000, .measured = true};
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_EQ(history.size(), 2U);
    EXPECT_EQ(history.front().age, observability::kPlaybackHistoryPeriod);
    EXPECT_EQ(history.back().sample.bandwidth_bps, 2'000'000U);
    ASSERT_TRUE(
        settings_.Set(settings::Layer::kUser, settings::kQoeEnabled, true)
            .ok());
    EXPECT_EQ(internal::PlayerAccess::ReadPlaybackHistory(*player_).size(), 2U);
  });

  SetSrc("https://example.test/next.mp4");
  Do([&] {
    EXPECT_TRUE(internal::PlayerAccess::ReadPlaybackHistory(*player_).empty());
    internal::PlayerAccess::EnablePlaybackHistory(*player_, false);
    internal::PlayerAccess::ReportMetric(*player_,
                                         observability::PlaybackStart{600});
    EXPECT_EQ(player_->Statistics().average_initial_startup_time_s.value, 0.6);
  });
  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    EXPECT_TRUE(internal::PlayerAccess::ReadPlaybackHistory(*player_).empty());
  });
}

TEST_F(PlaybackHistoryPlayerTest, ReportTotalsTheSessionWithoutQoe) {
  Create();
  ASSERT_TRUE(
      settings_.Set(settings::Layer::kUser, settings::kQoeEnabled, false).ok());
  Do([&] {
    EXPECT_TRUE(internal::PlayerAccess::ReadPlaybackReport(*player_)
                    .session_id.empty());
    internal::PlayerAccess::EnablePlaybackHistory(*player_, true);
  });
  SetSrc("https://example.test/report.mp4");
  Open();
  Preroll();

  std::string session;
  Do([&] {
    internal::PlayerAccess::ReportMetric(*player_,
                                         observability::PlaybackStart{800});
    internal::PlayerAccess::ReportMetric(*player_,
                                         observability::PlaybackStall{2'500});
    internal::PlayerAccess::ReportMetric(*player_,
                                         observability::FramesDropped{3});
    const auto report = internal::PlayerAccess::ReadPlaybackReport(*player_);
    EXPECT_EQ(report.startup_ms, 800);
    EXPECT_EQ(report.stalls.count, 1U);
    EXPECT_EQ(report.stalls.total_ms, 2'500);
    EXPECT_EQ(report.dropped_frames, 3U);
    EXPECT_EQ(report.session_id.size(), 8U);
    ASSERT_TRUE(report.video.has_value());
    ASSERT_TRUE(report.audio.has_value());
    EXPECT_EQ(report.video->type(), penumbra::StreamType::kVideo);
    EXPECT_EQ(report.audio->type(), penumbra::StreamType::kAudio);
    EXPECT_FALSE(
        player_->Statistics().average_initial_startup_time_s.value.has_value());
    session = report.session_id;
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_FALSE(history.empty());
    EXPECT_EQ(history.back().sample.dropped_frames, 3U);
    EXPECT_TRUE(history.back().sample.stalled);
  });

  env_.FastForwardBy(observability::kPlaybackHistoryPeriod);
  Do([&] {
    const auto history = internal::PlayerAccess::ReadPlaybackHistory(*player_);
    ASSERT_FALSE(history.empty());
    EXPECT_EQ(history.back().sample.dropped_frames, 0U);
    EXPECT_FALSE(history.back().sample.stalled);
  });

  SetSrc("https://example.test/again.mp4");
  Do([&] {
    const auto report = internal::PlayerAccess::ReadPlaybackReport(*player_);
    EXPECT_EQ(report.stalls.count, 0U);
    EXPECT_EQ(report.dropped_frames, 0U);
    EXPECT_FALSE(report.startup_ms.has_value());
    EXPECT_NE(report.session_id, session);
    internal::PlayerAccess::EnablePlaybackHistory(*player_, false);
    EXPECT_TRUE(internal::PlayerAccess::ReadPlaybackReport(*player_)
                    .session_id.empty());
  });
}

}
}
