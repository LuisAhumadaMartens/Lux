#include "penumbra/apple/sample_buffer_audio_output.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::apple {
namespace {

class SampleBufferAudioClockTest : public testing::Test {
 protected:
  void SetUp() override { Synchronizer().delaysRateChangeUntilHasSufficientMediaData = NO; }

  [[nodiscard]] bool WaitForRate(double rate) const {
    AVSampleBufferRenderSynchronizer* const synchronizer = Synchronizer();
    const dispatch_semaphore_t changed = dispatch_semaphore_create(0);
    NSNotificationCenter* const center = NSNotificationCenter.defaultCenter;
    const id observer =
        [center addObserverForName:(__bridge NSString*)kCMTimebaseNotification_EffectiveRateChanged
                            object:(__bridge id)synchronizer.timebase
                             queue:nil
                        usingBlock:^(NSNotification*) {
                          if (CMTimebaseGetRate(synchronizer.timebase) == rate) {
                            dispatch_semaphore_signal(changed);
                          }
                        }];
    const bool reached =
        output_.Rate() == rate ||
        dispatch_semaphore_wait(changed, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0;
    [center removeObserver:observer];
    return reached;
  }

  SampleBufferAudioOutput output_;

 private:
  [[nodiscard]] AVSampleBufferRenderSynchronizer* Synchronizer() const {
    return (__bridge AVSampleBufferRenderSynchronizer*)output_.Synchronizer();
  }
};

TEST(SampleBufferAudioOutputTest, StartsIdleAtFullVolume) {
  const SampleBufferAudioOutput output;
  EXPECT_TRUE(output.Status().ok());
  EXPECT_EQ(output.Rate(), 0.0);
  EXPECT_EQ(output.Volume(), 1.0);
  EXPECT_FALSE(output.Muted());
  EXPECT_TRUE(output.PreservesPitch());
}

TEST(SampleBufferAudioOutputTest, VolumeAndMuteMapOntoTheRenderer) {
  SampleBufferAudioOutput output;
  output.SetVolume(0.25);
  EXPECT_FLOAT_EQ(static_cast<float>(output.Volume()), 0.25F);
  output.SetVolume(3.0);
  EXPECT_EQ(output.Volume(), 1.0);
  output.SetVolume(-1.0);
  EXPECT_EQ(output.Volume(), 0.0);
  output.SetMuted(true);
  EXPECT_TRUE(output.Muted());
  output.SetMuted(false);
  EXPECT_FALSE(output.Muted());
}

TEST_F(SampleBufferAudioClockTest, RatesFromHalfToDoubleKeepPitchByDefault) {
  ASSERT_TRUE(output_.Play(MediaTime::Zero(), 1.0, true).ok());
  ASSERT_TRUE(WaitForRate(1.0));
  for (const double rate : {0.5, 0.75, 1.25, 1.5, 2.0}) {
    ASSERT_TRUE(output_.SetRate(rate, true).ok());
    ASSERT_TRUE(WaitForRate(rate)) << "Expected " << rate << ", got " << output_.Rate();
    EXPECT_TRUE(output_.PreservesPitch());
  }
}

TEST(SampleBufferAudioOutputTest, DisablingPitchPreservationSelectsVarispeed) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.SetRate(1.5, false).ok());
  EXPECT_FALSE(output.PreservesPitch());
  ASSERT_TRUE(output.SetRate(1.5, true).ok());
  EXPECT_TRUE(output.PreservesPitch());
}

TEST_F(SampleBufferAudioClockTest, PauseStopsTheSynchroniser) {
  ASSERT_TRUE(output_.Play(MediaTime::FromSeconds(2), 1.0, true).ok());
  ASSERT_TRUE(WaitForRate(1.0));
  output_.Pause();
  EXPECT_TRUE(WaitForRate(0.0));
}

TEST_F(SampleBufferAudioClockTest, PlayStartsFromTheRequestedTime) {
  ASSERT_TRUE(output_.Play(MediaTime::FromSeconds(10), 1.0, true).ok());
  ASSERT_TRUE(WaitForRate(1.0));
  output_.Pause();
  ASSERT_TRUE(WaitForRate(0.0));
  EXPECT_GE(output_.CurrentTime(), MediaTime::FromSeconds(10));
  EXPECT_LT(output_.CurrentTime(), MediaTime::FromSeconds(11));
}

TEST_F(SampleBufferAudioClockTest, HoldSetsTheTimeWithoutStartingTheClock) {
  ASSERT_TRUE(output_.Play(MediaTime::Zero(), 1.0, true).ok());
  ASSERT_TRUE(WaitForRate(1.0));
  output_.Hold(MediaTime::FromSeconds(30));
  ASSERT_TRUE(WaitForRate(0.0));
  EXPECT_EQ(output_.CurrentTime(), MediaTime::FromSeconds(30));
}

TEST(SampleBufferAudioOutputTest, NotifiesOnceTheRendererIsReady) {
  SampleBufferAudioOutput output;
  const auto fired = std::make_shared<std::atomic<int>>(0);
  output.NotifyWhenReady([fired] { fired->fetch_add(1); });
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (fired->load() == 0 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_EQ(fired->load(), 1);
  output.NotifyWhenReady({});
}

TEST(SampleBufferAudioOutputTest, NotifiesWhenTheClockReachesATime) {
  SampleBufferAudioOutput output;
  const auto reached = std::make_shared<std::atomic<int>>(0);
  output.NotifyWhenReached(MediaTime::FromMilliseconds(200), [reached] { reached->fetch_add(1); });
  ASSERT_TRUE(output.Play(MediaTime::Zero(), 4.0, true).ok());
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (reached->load() == 0 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  output.Pause();
  EXPECT_GE(reached->load(), 1);
  output.NotifyWhenReached(MediaTime::Unknown(), {});
}

TEST(SampleBufferAudioOutputTest, RejectsRatesTheSynchroniserCannotUse) {
  SampleBufferAudioOutput output;
  EXPECT_EQ(output.SetRate(-1.0, true).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(output.SetRate(std::nan(""), true).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(output.Play(MediaTime::Zero(), 0.0, true).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(output.Play(MediaTime::Unknown(), 1.0, true).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(SampleBufferAudioOutputTest, ExposesTheSynchroniserForVideoToShare) {
  const SampleBufferAudioOutput output;
  EXPECT_NE(output.Synchronizer(), nullptr);
}

TEST(SampleBufferAudioOutputTest, EnqueueRejectsMissingBuffers) {
  SampleBufferAudioOutput output;
  EXPECT_EQ(output.Enqueue(nullptr).code(), absl::StatusCode::kInvalidArgument);
}

}
}
