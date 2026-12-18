#include "penumbra/apple/sample_buffer_audio_output.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::apple {
namespace {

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

TEST(SampleBufferAudioOutputTest, RatesFromHalfToDoubleKeepPitchByDefault) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.Play(MediaTime::Zero(), 1.0, true).ok());
  for (const double rate : {0.5, 0.75, 1.25, 1.5, 2.0}) {
    ASSERT_TRUE(output.SetRate(rate, true).ok());
    EXPECT_FLOAT_EQ(static_cast<float>(output.Rate()), static_cast<float>(rate));
    EXPECT_TRUE(output.PreservesPitch());
  }
}

TEST(SampleBufferAudioOutputTest, DisablingPitchPreservationSelectsVarispeed) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.SetRate(1.5, false).ok());
  EXPECT_FALSE(output.PreservesPitch());
  ASSERT_TRUE(output.SetRate(1.5, true).ok());
  EXPECT_TRUE(output.PreservesPitch());
}

TEST(SampleBufferAudioOutputTest, PauseStopsTheSynchroniser) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.Play(MediaTime::FromSeconds(2), 1.0, true).ok());
  EXPECT_EQ(output.Rate(), 1.0);
  output.Pause();
  EXPECT_EQ(output.Rate(), 0.0);
}

TEST(SampleBufferAudioOutputTest, PlayStartsFromTheRequestedTime) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.Play(MediaTime::FromSeconds(10), 1.0, true).ok());
  output.Pause();
  EXPECT_GE(output.CurrentTime(), MediaTime::FromSeconds(10));
  EXPECT_LT(output.CurrentTime(), MediaTime::FromSeconds(11));
}

TEST(SampleBufferAudioOutputTest, HoldSetsTheTimeWithoutStartingTheClock) {
  SampleBufferAudioOutput output;
  ASSERT_TRUE(output.Play(MediaTime::Zero(), 1.0, true).ok());
  output.Hold(MediaTime::FromSeconds(30));
  EXPECT_EQ(output.Rate(), 0.0);
  EXPECT_EQ(output.CurrentTime(), MediaTime::FromSeconds(30));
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
