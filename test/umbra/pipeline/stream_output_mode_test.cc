#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "output_mode_capabilities.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/pipeline/stream_configuration.h"

namespace umbra::pipeline {
namespace {

penumbra::StreamInfo Video() {
  penumbra::StreamInfo stream;
  stream.codec = penumbra::CodecId::kH264;
  stream.codec_string = "avc1.64001f";
  stream.format = penumbra::VideoInfo{};
  return stream;
}

penumbra::StreamInfo Audio() {
  penumbra::StreamInfo stream;
  stream.codec = penumbra::CodecId::kAac;
  stream.codec_string = "mp4a.40.2";
  stream.format = penumbra::AudioInfo{};
  return stream;
}

TEST(SampleOutputModeTest, PunchesOutVideoWhenThePortHasNoTexturePath) {
  const test::OutputModeCapabilities capabilities(test::kPunchOutOnly);
  EXPECT_EQ(SampleOutputMode(&capabilities, Video()),
            penumbra::OutputMode::kPunchOut);
}

TEST(SampleOutputModeTest, KeepsTexturesWhenThePortOffersBoth) {
  const test::OutputModeCapabilities capabilities(test::kEitherOutput);
  EXPECT_EQ(SampleOutputMode(&capabilities, Video()),
            penumbra::OutputMode::kTexture);
}

TEST(SampleOutputModeTest, LeavesAudioAlone) {
  const test::OutputModeCapabilities capabilities(test::kPunchOutOnly);
  EXPECT_EQ(SampleOutputMode(&capabilities, Audio()),
            penumbra::OutputMode::kTexture);
}

TEST(SampleOutputModeTest, KeepsTexturesWithoutAUsableAnswer) {
  const test::OutputModeCapabilities refused(test::kPunchOutOnly, false);
  const test::OutputModeCapabilities failed(
      test::kPunchOutOnly, true, absl::UnavailableError("no codec list"));
  EXPECT_EQ(SampleOutputMode(nullptr, Video()), penumbra::OutputMode::kTexture);
  EXPECT_EQ(SampleOutputMode(&refused, Video()),
            penumbra::OutputMode::kTexture);
  EXPECT_EQ(SampleOutputMode(&failed, Video()), penumbra::OutputMode::kTexture);
}

}
}
