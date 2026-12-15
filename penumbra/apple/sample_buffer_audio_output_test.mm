#include "penumbra/apple/sample_buffer_audio_output.h"

#include <cmath>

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
