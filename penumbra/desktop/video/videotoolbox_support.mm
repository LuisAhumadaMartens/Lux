#include "penumbra/desktop/video/videotoolbox_support.h"

#import <CoreFoundation/CoreFoundation.h>
#import <CoreMedia/CMFormatDescription.h>
#import <VideoToolbox/VTDecompressionProperties.h>
#import <VideoToolbox/VTDecompressionSession.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "absl/status/statusor.h"
#include "penumbra/desktop/decoder_probe.h"
#include "penumbra/desktop/decoder_table.h"
#include "penumbra/desktop/ffmpeg_frame.h"
#include "penumbra/desktop/video/core_video_surface.h"
#include "penumbra/desktop/video/hardware_decode.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/surface_path.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/stream_info.h"

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavcodec/codec.h"
#include "libavutil/hwcontext.h"
}

namespace penumbra::desktop {
namespace {

CMVideoCodecType VideoToolboxCodecType(CodecId codec) {
  switch (codec) {
    case CodecId::kH264:
      return kCMVideoCodecType_H264;
    case CodecId::kHevc:
      return kCMVideoCodecType_HEVC;
    case CodecId::kAv1:
      return kCMVideoCodecType_AV1;
    default:
      return 0;
  }
}

bool FfmpegOffersVideoToolbox(std::string_view name) {
  const AVCodec* codec = avcodec_find_decoder_by_name(std::string(name).c_str());
  if (codec == nullptr) {
    return false;
  }
  for (int index = 0;; ++index) {
    const AVCodecHWConfig* config = avcodec_get_hw_config(codec, index);
    if (config == nullptr) {
      return false;
    }
    if (config->device_type == AV_HWDEVICE_TYPE_VIDEOTOOLBOX &&
        (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) != 0) {
      return true;
    }
  }
}

template <typename T>
struct CfReleaser {
  void operator()(T value) const {
    if (value != nullptr) {
      CFRelease(value);
    }
  }
};

template <typename T>
using CfOwned = std::unique_ptr<std::remove_pointer_t<T>, CfReleaser<T>>;

CfOwned<CFDictionaryRef> SingleEntry(const void* key, const void* value) {
  return CfOwned<CFDictionaryRef>(CFDictionaryCreate(kCFAllocatorDefault, &key, &value, 1,
                                                     &kCFTypeDictionaryKeyCallBacks,
                                                     &kCFTypeDictionaryValueCallBacks));
}

bool CreatesAv1HardwareSession() {
  static constexpr std::array<uint8_t, 16> kConfiguration = {0x81, 0x00, 0x0c, 0x00, 0x0a, 0x0a,
                                                             0x00, 0x00, 0x00, 0x03, 0xb4, 0xfd,
                                                             0xf3, 0x6b, 0xe6, 0x01};
  const CfOwned<CFDataRef> configuration(
      CFDataCreate(kCFAllocatorDefault, kConfiguration.data(), kConfiguration.size()));
  if (configuration == nullptr) {
    return false;
  }
  const CfOwned<CFDictionaryRef> atoms = SingleEntry(CFSTR("av1C"), configuration.get());
  if (atoms == nullptr) {
    return false;
  }
  const CfOwned<CFDictionaryRef> extensions =
      SingleEntry(kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms.get());
  if (extensions == nullptr) {
    return false;
  }
  CMVideoFormatDescriptionRef format = nullptr;
  if (CMVideoFormatDescriptionCreate(kCFAllocatorDefault, kCMVideoCodecType_AV1, 160, 96,
                                     extensions.get(), &format) != noErr) {
    return false;
  }
  const CfOwned<CMVideoFormatDescriptionRef> owned_format(format);
  const CfOwned<CFDictionaryRef> specification = SingleEntry(
      kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder, kCFBooleanTrue);
  if (specification == nullptr) {
    return false;
  }
  VTDecompressionSessionRef session = nullptr;
  if (VTDecompressionSessionCreate(kCFAllocatorDefault, format, specification.get(), nullptr,
                                   nullptr, &session) != noErr) {
    return false;
  }
  VTDecompressionSessionInvalidate(session);
  CFRelease(session);
  return true;
}

bool CreatesHardwareSession(CMVideoCodecType type) {
  if (type != kCMVideoCodecType_AV1) {
    return true;
  }
  static const bool kAv1 = CreatesAv1HardwareSession();
  return kAv1;
}

}

absl::StatusOr<bool> VideoToolboxProbe::IsCompiledIn(std::string_view decoder_name) const {
  return software_.IsCompiledIn(decoder_name);
}

bool VideoToolboxProbe::IsHardwareDecodeSupported(CodecId codec) const {
  const CMVideoCodecType type = VideoToolboxCodecType(codec);
  if (type == 0) {
    return false;
  }
  const DecoderEntry* entry = FindDecoderEntry(codec);
  return entry != nullptr && FfmpegOffersVideoToolbox(entry->settings_name) &&
         VTIsHardwareDecodeSupported(type) != 0 && CreatesHardwareSession(type);
}

HardwareFrameWrapper CoreVideoFrameWrapper() {
  return [](void* pixel_buffer) -> absl::StatusOr<std::shared_ptr<const void>> {
    absl::StatusOr<std::shared_ptr<const CoreVideoSurface>> surface =
        CoreVideoSurface::Create(pixel_buffer);
    if (!surface.ok()) {
      return surface.status();
    }
    return MakeOpaqueStorage(*std::move(surface));
  };
}

std::shared_ptr<const DecoderProbe> MakeDecoderProbe() {
  return std::make_shared<VideoToolboxProbe>();
}

bool HardwareDecodeOffered(HardwarePreference preference, const PresenterCapabilities& presenter) {
  return AllowsHardwareCandidate(preference, CoreVideoPathFor(presenter));
}

HardwareFrameWrapper MakeHardwareFrameWrapper() { return CoreVideoFrameWrapper(); }

}
