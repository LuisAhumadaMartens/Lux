#ifndef UMBRA_PIPELINE_VIDEO_VARIANTS_H_
#define UMBRA_PIPELINE_VIDEO_VARIANTS_H_

#include <cstddef>
#include <span>
#include <vector>

#include "penumbra/interface/stream_info.h"
#include "umbra/manifest/presentation.h"
#include "umbra/pipeline/video_preference.h"
#include "umbra/player/tracks.h"

namespace umbra::pipeline {

struct VideoVariantTraits {
  umbra::player::VideoCodecFamily codec =
      umbra::player::VideoCodecFamily::kUnknown;
  umbra::player::VideoDynamicRange range =
      umbra::player::VideoDynamicRange::kSdr;
  bool playable = true;
};

[[nodiscard]] umbra::player::VideoCodecFamily VideoCodecFamilyOf(
    penumbra::CodecId codec);

[[nodiscard]] VideoVariantTraits TraitsOf(const manifest::Track& track,
                                          bool playable);

void DescribeManifestVideo(const manifest::Track& source,
                           umbra::player::VideoTrack& track);

void DescribeVideoStream(const penumbra::StreamInfo& stream,
                         umbra::player::VideoTrack& track);

[[nodiscard]] bool OffersPreference(
    std::span<const VideoVariantTraits> variants,
    const VideoPreference& preference);

[[nodiscard]] std::vector<std::size_t> PreferredVariants(
    std::span<const VideoVariantTraits> variants,
    const VideoPreference& preference);

}

#endif
