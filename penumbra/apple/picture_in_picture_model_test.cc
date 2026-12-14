#include "penumbra/apple/picture_in_picture_model.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/apple/now_playing_controller.h"

namespace penumbra::apple {
namespace {

class FakeTransport final : public TransportControl {
 public:
  void Play() override { calls.emplace_back("play"); }
  void Pause() override { calls.emplace_back("pause"); }
  void SeekTo(double position) override {
    calls.emplace_back("seek");
    last_seek = position;
  }
  [[nodiscard]] double CurrentTimeSeconds() const override { return now; }

  std::vector<std::string> calls;
  double last_seek = -1.0;
  double now = 0.0;
};

PictureInPictureTimeline Vod() {
  PictureInPictureTimeline timeline;
  timeline.duration_seconds = 120.0;
  timeline.playing = true;
  return timeline;
}

PictureInPictureTimeline Dvr() {
  PictureInPictureTimeline timeline;
  timeline.live = true;
  timeline.seekable_start_seconds = 1000.0;
  timeline.seekable_end_seconds = 1060.0;
  timeline.playing = true;
  return timeline;
}

TEST(PictureInPictureTimeRangeTest, VodSpansZeroToDuration) {
  const PictureInPictureTimeRange range =
      ComputePictureInPictureTimeRange(Vod());
  EXPECT_DOUBLE_EQ(range.start_seconds, 0.0);
  EXPECT_DOUBLE_EQ(range.duration_seconds, 120.0);
  EXPECT_FALSE(range.indefinite);
}

TEST(PictureInPictureTimeRangeTest, DvrSpansTheSeekableWindow) {
  const PictureInPictureTimeRange range =
      ComputePictureInPictureTimeRange(Dvr());
  EXPECT_DOUBLE_EQ(range.start_seconds, 1000.0);
  EXPECT_DOUBLE_EQ(range.duration_seconds, 60.0);
  EXPECT_FALSE(range.indefinite);
}

TEST(PictureInPictureTimeRangeTest, LiveWithoutDvrIsIndefinite) {
  PictureInPictureTimeline timeline = Dvr();
  timeline.seekable = false;
  EXPECT_TRUE(ComputePictureInPictureTimeRange(timeline).indefinite);
}

TEST(PictureInPictureTimeRangeTest, EmptyLiveWindowIsIndefinite) {
  PictureInPictureTimeline timeline = Dvr();
  timeline.seekable_end_seconds = timeline.seekable_start_seconds;
  EXPECT_TRUE(ComputePictureInPictureTimeRange(timeline).indefinite);
}

TEST(PictureInPictureTimeRangeTest, UnknownDurationIsIndefinite) {
  PictureInPictureTimeline timeline = Vod();
  timeline.duration_seconds = 1.0 / 0.0;
  EXPECT_TRUE(ComputePictureInPictureTimeRange(timeline).indefinite);
  timeline.duration_seconds = 0.0;
  EXPECT_TRUE(ComputePictureInPictureTimeRange(timeline).indefinite);
}

struct Fixture {
  explicit Fixture(PictureInPictureConfig config = {})
      : model(config, transport) {}

  FakeTransport transport;
  PictureInPictureModel model;
};

TEST(PictureInPictureModelTest, CannotStartBeforeATimelineExists) {
  Fixture fixture;
  EXPECT_FALSE(fixture.model.CanStart());
  fixture.model.UpdateTimeline(Vod());
  EXPECT_TRUE(fixture.model.CanStart());
}

TEST(PictureInPictureModelTest, DisabledConfigBlocksStartAndControl) {
  PictureInPictureConfig config;
  config.enabled = false;
  Fixture fixture(config);
  fixture.model.UpdateTimeline(Vod());
  EXPECT_FALSE(fixture.model.CanStart());
  fixture.model.SetPlaying(false);
  EXPECT_TRUE(fixture.transport.calls.empty());
  EXPECT_EQ(fixture.model.SkipByInterval(10.0),
            PictureInPictureSkipResult::kRejected);
}

TEST(PictureInPictureModelTest, AutomaticStartNeedsTheSettingAndPlayback) {
  PictureInPictureConfig config;
  config.start_automatically_from_inline = true;
  Fixture fixture(config);
  fixture.model.UpdateTimeline(Vod());
  EXPECT_TRUE(fixture.model.StartsAutomaticallyFromInline());
  PictureInPictureTimeline paused = Vod();
  paused.playing = false;
  fixture.model.UpdateTimeline(paused);
  EXPECT_FALSE(fixture.model.StartsAutomaticallyFromInline());
}

TEST(PictureInPictureModelTest, AutomaticStartIsOffByDefault) {
  Fixture fixture;
  fixture.model.UpdateTimeline(Vod());
  EXPECT_FALSE(fixture.model.StartsAutomaticallyFromInline());
}

TEST(PictureInPictureModelTest, PlayPauseDrivesTheTransportAndReportsState) {
  Fixture fixture;
  PictureInPictureTimeline paused = Vod();
  paused.playing = false;
  fixture.model.UpdateTimeline(paused);
  EXPECT_TRUE(fixture.model.PlaybackPaused());
  fixture.model.SetPlaying(true);
  fixture.model.SetPlaying(false);
  EXPECT_EQ(fixture.transport.calls,
            (std::vector<std::string>{"play", "pause"}));
  fixture.model.UpdateTimeline(Vod());
  EXPECT_FALSE(fixture.model.PlaybackPaused());
}

TEST(PictureInPictureModelTest, SkipSeeksRelativeToTheEngineTime) {
  Fixture fixture;
  fixture.model.UpdateTimeline(Vod());
  fixture.transport.now = 50.0;
  EXPECT_EQ(fixture.model.SkipByInterval(15.0),
            PictureInPictureSkipResult::kSkipped);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 65.0);
  EXPECT_EQ(fixture.model.SkipByInterval(-15.0),
            PictureInPictureSkipResult::kSkipped);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 35.0);
}

TEST(PictureInPictureModelTest, SkipClampsToTheRange) {
  Fixture fixture;
  fixture.model.UpdateTimeline(Vod());
  fixture.transport.now = 115.0;
  EXPECT_EQ(fixture.model.SkipByInterval(15.0),
            PictureInPictureSkipResult::kClamped);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 120.0);
  fixture.transport.now = 5.0;
  EXPECT_EQ(fixture.model.SkipByInterval(-15.0),
            PictureInPictureSkipResult::kClamped);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 0.0);
}

TEST(PictureInPictureModelTest, DvrSkipStaysInsideTheWindow) {
  Fixture fixture;
  fixture.model.UpdateTimeline(Dvr());
  fixture.transport.now = 1010.0;
  EXPECT_EQ(fixture.model.SkipByInterval(-30.0),
            PictureInPictureSkipResult::kClamped);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 1000.0);
}

TEST(PictureInPictureModelTest, SkipIsRejectedForLiveWithoutDvrAndDuringAds) {
  Fixture fixture;
  PictureInPictureTimeline live = Dvr();
  live.seekable = false;
  fixture.model.UpdateTimeline(live);
  EXPECT_FALSE(fixture.model.SkipAllowed());
  EXPECT_EQ(fixture.model.SkipByInterval(10.0),
            PictureInPictureSkipResult::kRejected);
  PictureInPictureTimeline ad = Vod();
  ad.seek_locked = true;
  fixture.model.UpdateTimeline(ad);
  EXPECT_FALSE(fixture.model.SkipAllowed());
  EXPECT_EQ(fixture.model.SkipByInterval(10.0),
            PictureInPictureSkipResult::kRejected);
  EXPECT_TRUE(fixture.transport.calls.empty());
}

TEST(PictureInPictureModelTest, NonFiniteSkipIsRejected) {
  Fixture fixture;
  fixture.model.UpdateTimeline(Vod());
  EXPECT_EQ(fixture.model.SkipByInterval(0.0 / 0.0),
            PictureInPictureSkipResult::kRejected);
}

}  // namespace
}  // namespace penumbra::apple
