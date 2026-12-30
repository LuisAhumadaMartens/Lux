#include "umbra/pipeline/video_variants.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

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

constexpr std::uint8_t kPqTransfer = 16;
constexpr std::uint8_t kHlgTransfer = 18;

VideoCodecFamily FamilyOfTrack(const manifest::Track& track) {
  for (const codec::CodecDescription& description : track.codecs) {
    const VideoCodecFamily family =
        VideoCodecFamilyOf(codec::CodecIdOf(description));
    if (family != VideoCodecFamily::kUnknown) {
      return family;
    }
  }
  return VideoCodecFamily::kUnknown;
}

VideoDynamicRange RangeOf(const manifest::VideoTrackFormat& format) {
  if (format.dolby_vision.has_value()) {
    return VideoDynamicRange::kDolbyVision;
  }
  switch (format.range) {
    case manifest::VideoRange::kPq:
      return VideoDynamicRange::kPq;
    case manifest::VideoRange::kHlg:
      return VideoDynamicRange::kHlg;
    case manifest::VideoRange::kUnspecified:
    case manifest::VideoRange::kSdr:
      return VideoDynamicRange::kSdr;
  }
  return VideoDynamicRange::kSdr;
}

bool MatchesRange(VideoDynamicRange range,
                  settings::VideoPreferredRange preferred) {
  switch (preferred) {
    case settings::VideoPreferredRange::kAuto:
      return true;
    case settings::VideoPreferredRange::kHdr:
      return range != VideoDynamicRange::kSdr;
    case settings::VideoPreferredRange::kSdr:
      return range == VideoDynamicRange::kSdr;
  }
  return true;
}

bool MatchesCodec(VideoCodecFamily codec,
                  settings::VideoPreferredCodec preferred) {
  switch (preferred) {
    case settings::VideoPreferredCodec::kAuto:
      return true;
    case settings::VideoPreferredCodec::kH264:
      return codec == VideoCodecFamily::kH264;
    case settings::VideoPreferredCodec::kHevc:
      return codec == VideoCodecFamily::kHevc;
    case settings::VideoPreferredCodec::kAv1:
      return codec == VideoCodecFamily::kAv1;
    case settings::VideoPreferredCodec::kVp9:
      return codec == VideoCodecFamily::kVp9;
  }
  return true;
}

template <typename Match>
void Narrow(std::span<const VideoVariantTraits> variants,
            std::vector<std::size_t>& indices, Match match) {
  const auto playable_match = [&variants, &match](std::size_t index) {
    return variants[index].playable && match(variants[index]);
  };
  if (std::ranges::none_of(indices, playable_match)) {
    return;
  }
  std::erase_if(indices, [&variants, &match](std::size_t index) {
    return !match(variants[index]);
  });
}

}

VideoCodecFamily VideoCodecFamilyOf(penumbra::CodecId codec) {
  switch (codec) {
    case penumbra::CodecId::kH264:
      return VideoCodecFamily::kH264;
    case penumbra::CodecId::kHevc:
      return VideoCodecFamily::kHevc;
    case penumbra::CodecId::kAv1:
      return VideoCodecFamily::kAv1;
    case penumbra::CodecId::kVp9:
      return VideoCodecFamily::kVp9;
    case penumbra::CodecId::kVp8:
      return VideoCodecFamily::kVp8;
    case penumbra::CodecId::kTheora:
      return VideoCodecFamily::kTheora;
    case penumbra::CodecId::kUnknown:
    case penumbra::CodecId::kAac:
    case penumbra::CodecId::kVorbis:
    case penumbra::CodecId::kOpus:
    case penumbra::CodecId::kAc3:
    case penumbra::CodecId::kEac3:
    case penumbra::CodecId::kFlac:
    case penumbra::CodecId::kMp3:
    case penumbra::CodecId::kPcm:
    case penumbra::CodecId::kAlac:
      return VideoCodecFamily::kUnknown;
  }
  return VideoCodecFamily::kUnknown;
}

VideoVariantTraits TraitsOf(const manifest::Track& track, bool playable) {
  const auto* format = std::get_if<manifest::VideoTrackFormat>(&track.format);
  return VideoVariantTraits{
      .codec = FamilyOfTrack(track),
      .range = format == nullptr ? VideoDynamicRange::kSdr : RangeOf(*format),
      .playable = playable};
}

void DescribeManifestVideo(const manifest::Track& source,
                           umbra::player::VideoTrack& track) {
  const VideoVariantTraits traits = TraitsOf(source, track.playable);
  track.codec_family = traits.codec;
  track.dynamic_range = traits.range;
  const auto* format = std::get_if<manifest::VideoTrackFormat>(&source.format);
  if (format == nullptr) {
    return;
  }
  track.width = format->width;
  if (format->frame_rate.has_value() && format->frame_rate->is_positive()) {
    track.frame_rate = static_cast<double>(format->frame_rate->numerator()) /
                       static_cast<double>(format->frame_rate->denominator());
  }
}

void DescribeVideoStream(const penumbra::StreamInfo& stream,
                         umbra::player::VideoTrack& track) {
  const auto* format = std::get_if<penumbra::VideoInfo>(&stream.format);
  if (format == nullptr) {
    return;
  }
  const std::int32_t upright = penumbra::UprightWidth(*format);
  if (upright > 0) {
    track.width = upright;
  } else {
    track.width = penumbra::SwapsAxes(format->rotation) ? format->coded_height
                                                        : format->coded_width;
  }
  if (format->frame_rate.is_positive()) {
    track.frame_rate = static_cast<double>(format->frame_rate.numerator()) /
                       static_cast<double>(format->frame_rate.denominator());
  }
  track.codec_family = VideoCodecFamilyOf(stream.codec);
  if (format->dolby_vision.has_value()) {
    track.dynamic_range = VideoDynamicRange::kDolbyVision;
  } else if (format->color.transfer == kPqTransfer) {
    track.dynamic_range = VideoDynamicRange::kPq;
  } else if (format->color.transfer == kHlgTransfer) {
    track.dynamic_range = VideoDynamicRange::kHlg;
  }
}

bool OffersPreference(std::span<const VideoVariantTraits> variants,
                      const VideoPreference& preference) {
  return std::ranges::any_of(
      variants, [&preference](const VideoVariantTraits& variant) {
        return variant.playable &&
               MatchesRange(variant.range, preference.range) &&
               MatchesCodec(variant.codec, preference.codec);
      });
}

std::vector<std::size_t> PreferredVariants(
    std::span<const VideoVariantTraits> variants,
    const VideoPreference& preference) {
  std::vector<std::size_t> indices(variants.size());
  for (std::size_t index = 0; index < indices.size(); ++index) {
    indices[index] = index;
  }
  Narrow(variants, indices, [&preference](const VideoVariantTraits& variant) {
    return MatchesRange(variant.range, preference.range);
  });
  Narrow(variants, indices, [&preference](const VideoVariantTraits& variant) {
    return MatchesCodec(variant.codec, preference.codec);
  });
  return indices;
}

}
