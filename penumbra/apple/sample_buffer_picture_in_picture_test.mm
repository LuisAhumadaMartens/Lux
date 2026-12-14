#include "penumbra/apple/sample_buffer_picture_in_picture.h"

#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <CoreMedia/CoreMedia.h>

#include <string>
#include <vector>

#include "gtest/gtest.h"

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

AVPictureInPictureController* NoController() { return nil; }

struct Fixture {
  Fixture() : model({}, transport) {
    model.UpdateTimeline(Vod());
    delegate = [[LuxPictureInPicturePlaybackDelegate alloc] initWithModel:&model];
  }

  FakeTransport transport;
  PictureInPictureModel model;
  LuxPictureInPicturePlaybackDelegate* delegate;
};

TEST(PictureInPictureDelegateTest, ReportsTheModelTimeRangeAndPlaybackState) {
  const Fixture fixture;
  const CMTimeRange range =
      [fixture.delegate pictureInPictureControllerTimeRangeForPlayback:NoController()];
  EXPECT_DOUBLE_EQ(CMTimeGetSeconds(range.start), 0.0);
  EXPECT_DOUBLE_EQ(CMTimeGetSeconds(range.duration), 120.0);
  EXPECT_FALSE([fixture.delegate pictureInPictureControllerIsPlaybackPaused:NoController()]);
}

TEST(PictureInPictureDelegateTest, IndefiniteRangeUsesPositiveInfinity) {
  Fixture fixture;
  PictureInPictureTimeline live = Vod();
  live.live = true;
  live.seekable = false;
  fixture.model.UpdateTimeline(live);
  const CMTimeRange range =
      [fixture.delegate pictureInPictureControllerTimeRangeForPlayback:NoController()];
  EXPECT_TRUE(CMTIME_IS_POSITIVE_INFINITY(range.duration));
}

TEST(PictureInPictureDelegateTest, SetPlayingDrivesTheTransport) {
  const Fixture fixture;
  [fixture.delegate pictureInPictureController:NoController() setPlaying:NO];
  [fixture.delegate pictureInPictureController:NoController() setPlaying:YES];
  EXPECT_EQ(fixture.transport.calls, (std::vector<std::string>{"pause", "play"}));
}

TEST(PictureInPictureDelegateTest, SkipSeeksAndAlwaysCallsTheCompletionHandler) {
  Fixture fixture;
  fixture.transport.now = 30.0;
  __block int completions = 0;
  [fixture.delegate pictureInPictureController:NoController()
                                skipByInterval:CMTimeMakeWithSeconds(15.0, 600)
                             completionHandler:^{
                               ++completions;
                             }];
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 45.0);
  PictureInPictureTimeline locked = Vod();
  locked.seek_locked = true;
  fixture.model.UpdateTimeline(locked);
  [fixture.delegate pictureInPictureController:NoController()
                                skipByInterval:CMTimeMakeWithSeconds(15.0, 600)
                             completionHandler:^{
                               ++completions;
                             }];
  EXPECT_EQ(completions, 2);
  EXPECT_EQ(fixture.transport.calls.size(), 1U);
}

TEST(PictureInPictureDelegateTest, DetachedDelegateIgnoresCallbacks) {
  const Fixture fixture;
  [fixture.delegate detach];
  [fixture.delegate pictureInPictureController:NoController() setPlaying:YES];
  EXPECT_TRUE(fixture.transport.calls.empty());
  EXPECT_TRUE([fixture.delegate pictureInPictureControllerIsPlaybackPaused:NoController()]);
  const CMTimeRange range =
      [fixture.delegate pictureInPictureControllerTimeRangeForPlayback:NoController()];
  EXPECT_TRUE(CMTIME_IS_POSITIVE_INFINITY(range.duration));
}

TEST(SampleBufferPictureInPictureTest, WithoutALayerItIsNeverReady) {
  FakeTransport transport;
  PictureInPictureModel model({}, transport);
  model.UpdateTimeline(Vod());
  SampleBufferPictureInPicture pip(model, nullptr);
  EXPECT_FALSE(pip.Ready());
  EXPECT_FALSE(pip.Active());
  EXPECT_FALSE(pip.Start());
  pip.Stop();
  pip.InvalidatePlaybackState();
}

TEST(SampleBufferPictureInPictureTest, WithALayerItIsReadyOnlyWhereSupported) {
  FakeTransport transport;
  PictureInPictureModel model({}, transport);
  model.UpdateTimeline(Vod());
  AVSampleBufferDisplayLayer* const layer = [[AVSampleBufferDisplayLayer alloc] init];
  SampleBufferPictureInPicture pip(model, (__bridge const void*)layer);
  EXPECT_EQ(pip.Ready(), SampleBufferPictureInPicture::Supported());
  EXPECT_FALSE(pip.Active());
  pip.InvalidatePlaybackState();
}

}  // namespace
}  // namespace penumbra::apple
