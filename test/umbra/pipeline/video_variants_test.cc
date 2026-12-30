#include "umbra/pipeline/video_variants.h"

#include <cstddef>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/codec_string.h"
#include "umbra/manifest/presentation.h"
#include "umbra/pipeline/video_preference.h"
#include "umbra/player/tracks.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::pipeline {
namespace {

using umbra::player::VideoCodecFamily;
using umbra::player::VideoDynamicRange;

std::vector<VideoVariantTraits> Variants() {
  return {{.codec = VideoCodecFamily::kHevc,
           .range = VideoDynamicRange::kSdr,
           .playable = true},
          {.codec = VideoCodecFamily::kHevc,
           .range = VideoDynamicRange::kPq,
           .playable = true},
          {.codec = VideoCodecFamily::kAv1,
           .range = VideoDynamicRange::kSdr,
           .playable = true},
          {.codec = VideoCodecFamily::kAv1,
           .range = VideoDynamicRange::kHlg,
           .playable = false}};
}

VideoPreference Preference(settings::VideoPreferredRange range,
                           settings::VideoPreferredCodec codec) {
  return {.range = range, .codec = codec};
}

TEST(VideoVariantsTest, NoPreferenceKeepsEveryVariant) {
  EXPECT_EQ(PreferredVariants(Variants(), {}),
            (std::vector<std::size_t>{0, 1, 2, 3}));
}

TEST(VideoVariantsTest, ARangeAndACodecNarrowTogether) {
  EXPECT_EQ(PreferredVariants(Variants(),
                              Preference(settings::VideoPreferredRange::kSdr,
                                         settings::VideoPreferredCodec::kAv1)),
            (std::vector<std::size_t>{2}));
}

TEST(VideoVariantsTest, APreferenceWithNothingPlayableIsSetAside) {
  EXPECT_EQ(PreferredVariants(Variants(),
                              Preference(settings::VideoPreferredRange::kHdr,
                                         settings::VideoPreferredCodec::kAv1)),
            (std::vector<std::size_t>{1, 3}));
  EXPECT_EQ(PreferredVariants(Variants(),
                              Preference(settings::VideoPreferredRange::kAuto,
                                         settings::VideoPreferredCodec::kVp9)),
            (std::vector<std::size_t>{0, 1, 2, 3}));
}

TEST(VideoVariantsTest, OffersAPreferenceOnlyWithAPlayableMatch) {
  EXPECT_TRUE(OffersPreference(
      Variants(), Preference(settings::VideoPreferredRange::kHdr,
                             settings::VideoPreferredCodec::kHevc)));
  EXPECT_FALSE(OffersPreference(
      Variants(), Preference(settings::VideoPreferredRange::kHdr,
                             settings::VideoPreferredCodec::kAv1)));
}

TEST(VideoVariantsTest, ReadsTheAttributesOfAManifestRendition) {
  manifest::Track source;
  manifest::VideoTrackFormat format;
  format.width = 3840;
  format.height = 2160;
  format.frame_rate = penumbra::Rational::Of(60000, 1001);
  format.range = manifest::VideoRange::kHlg;
  source.format = format;
  const auto codec = codec::ParseCodecString("av01.0.12M.10");
  ASSERT_TRUE(codec.ok());
  source.codecs.push_back(*codec);
  umbra::player::VideoTrack track;
  DescribeManifestVideo(source, track);
  EXPECT_EQ(track.width, 3840);
  EXPECT_NEAR(track.frame_rate, 59.94, 0.001);
  EXPECT_EQ(track.codec_family, VideoCodecFamily::kAv1);
  EXPECT_EQ(track.dynamic_range, VideoDynamicRange::kHlg);
}

TEST(VideoVariantsTest, ReadsTheAttributesOfADemuxedStream) {
  penumbra::VideoInfo info;
  info.display_width = 1920;
  info.display_height = 1080;
  info.color.transfer = 16;
  penumbra::StreamInfo stream;
  stream.codec = penumbra::CodecId::kHevc;
  stream.format = info;
  umbra::player::VideoTrack track;
  DescribeVideoStream(stream, track);
  EXPECT_EQ(track.width, 1920);
  EXPECT_EQ(track.frame_rate, 0);
  EXPECT_EQ(track.codec_family, VideoCodecFamily::kHevc);
  EXPECT_EQ(track.dynamic_range, VideoDynamicRange::kPq);
}

}
}
