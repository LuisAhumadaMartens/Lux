#ifndef PENUMBRA_APPLE_CORE_MEDIA_CONVERT_H_
#define PENUMBRA_APPLE_CORE_MEDIA_CONVERT_H_

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>

#include <cstdint>
#include <memory>
#include <type_traits>

#include "absl/status/statusor.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

struct CoreFoundationRelease {
  void operator()(const void* object) const {
    if (object != nullptr) {
      CFRelease(object);
    }
  }
};

template <typename Ref>
using CoreFoundationOwned =
    std::unique_ptr<std::remove_pointer_t<Ref>, CoreFoundationRelease>;

using VideoFormatDescription = CoreFoundationOwned<CMVideoFormatDescriptionRef>;
using AudioFormatDescription = CoreFoundationOwned<CMAudioFormatDescriptionRef>;
using SampleBuffer = CoreFoundationOwned<CMSampleBufferRef>;

inline constexpr int32_t kCoreMediaMicrosecondTimescale = 1'000'000;

CMTime ToCoreMediaTime(MediaTime time);

MediaTime FromCoreMediaTime(CMTime time);

CMTime ToCoreMediaTime(Timestamp timestamp);

absl::StatusOr<VideoFormatDescription> CreateVideoFormatDescription(
    const StreamInfo& info);

absl::StatusOr<SampleBuffer> CreateVideoSampleBuffer(
    const EncodedSample& sample, const StreamInfo& info,
    CMVideoFormatDescriptionRef format);

class DecodedVideoSampleFactory {
 public:
  DecodedVideoSampleFactory() = default;
  DecodedVideoSampleFactory(const DecodedVideoSampleFactory&) = delete;
  DecodedVideoSampleFactory& operator=(const DecodedVideoSampleFactory&) =
      delete;
  ~DecodedVideoSampleFactory() = default;

  absl::StatusOr<SampleBuffer> Create(const DecodedVideoFrame& frame,
                                      Rational pixel_aspect_ratio);

 private:
  CoreFoundationOwned<CVPixelBufferPoolRef> pool_;
  OSType pool_format_ = 0;
  int32_t pool_width_ = 0;
  int32_t pool_height_ = 0;
  VideoFormatDescription format_;
};

absl::StatusOr<AudioFormatDescription> CreateAudioFormatDescription(
    const StreamInfo& info);

absl::StatusOr<SampleBuffer> CreateAudioSampleBuffer(
    const EncodedSample& sample, const StreamInfo& info,
    CMAudioFormatDescriptionRef format);

}

#endif
