#include "penumbra/apple/system_platform_probe.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <TargetConditionals.h>
#import <VideoToolbox/VideoToolbox.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>

#include "penumbra/apple/capability_provider.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

constexpr OSStatus kDecoderNotAvailableNow = -12913;

struct CodecRecord {
  CMVideoCodecType codec_type = 0;
  NSString* atom = nil;
};

std::optional<CodecRecord> RecordFor(CodecId codec) {
  switch (codec) {
    case CodecId::kH264:
      return CodecRecord{.codec_type = kCMVideoCodecType_H264, .atom = @"avcC"};
    case CodecId::kHevc:
      return CodecRecord{.codec_type = kCMVideoCodecType_HEVC, .atom = @"hvcC"};
    case CodecId::kAv1:
      return CodecRecord{.codec_type = kCMVideoCodecType_AV1, .atom = @"av1C"};
    case CodecId::kVp9:
      return CodecRecord{.codec_type = kCMVideoCodecType_VP9, .atom = @"vpcC"};
    default:
      return std::nullopt;
  }
}

void RegisterSupplementalDecoders() {
  static std::once_flag once;
  std::call_once(once, [] {
    if (@available(macOS 11.0, iOS 26.2, tvOS 26.2, *)) {
      VTRegisterSupplementalVideoDecoderIfAvailable(kCMVideoCodecType_VP9);
    }
  });
}

void IgnoreOutput([[maybe_unused]] void* refcon, [[maybe_unused]] void* frame_refcon,
                  [[maybe_unused]] OSStatus status, [[maybe_unused]] VTDecodeInfoFlags flags,
                  [[maybe_unused]] CVImageBufferRef image, [[maybe_unused]] CMTime pts,
                  [[maybe_unused]] CMTime duration) {}

OSStatus TryCreateSession(CMVideoFormatDescriptionRef description, BOOL require_hardware) {
  NSDictionary* const specification = @{
    (__bridge NSString*)
    kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder : @(require_hardware),
    (__bridge NSString*)
    kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder : @(require_hardware),
  };
  const VTDecompressionOutputCallbackRecord callback = {.decompressionOutputCallback = IgnoreOutput,
                                                        .decompressionOutputRefCon = nullptr};
  VTDecompressionSessionRef session = nullptr;
  const OSStatus status = VTDecompressionSessionCreate(kCFAllocatorDefault, description,
                                                       (__bridge CFDictionaryRef)specification,
                                                       nullptr, &callback, &session);
  if (session != nullptr) {
    VTDecompressionSessionInvalidate(session);
    CFRelease(session);
  }
  return status;
}

}

SystemPlatformProbe::SystemPlatformProbe() { RegisterSupplementalDecoders(); }

bool SystemPlatformProbe::IsHardwareDecodeSupported(CodecId codec) const {
  const std::optional<CodecRecord> record = RecordFor(codec);
  return record.has_value() && VTIsHardwareDecodeSupported(record->codec_type) != 0;
}

DecodeSessionKind SystemPlatformProbe::ProbeDecodeSession(const StreamInfo& stream) const {
  const std::optional<CodecRecord> record = RecordFor(stream.codec);
  const auto* video = std::get_if<VideoInfo>(&stream.format);
  if (!record.has_value() || video == nullptr || stream.codec_config.empty()) {
    return DecodeSessionKind::kUnknown;
  }
  const int32_t width = video->coded_width > 0 ? video->coded_width : video->display_width;
  const int32_t height = video->coded_height > 0 ? video->coded_height : video->display_height;
  if (width <= 0 || height <= 0) {
    return DecodeSessionKind::kUnknown;
  }
  @autoreleasepool {
    NSData* const config = [NSData dataWithBytes:stream.codec_config.data()
                                          length:stream.codec_config.size()];
    NSDictionary* const extensions =
        @{@"SampleDescriptionExtensionAtoms" : @{record->atom : config}};
    CMVideoFormatDescriptionRef description = nullptr;
    const OSStatus created =
        CMVideoFormatDescriptionCreate(kCFAllocatorDefault, record->codec_type, width, height,
                                       (__bridge CFDictionaryRef)extensions, &description);
    if (created != noErr) {
      return DecodeSessionKind::kNone;
    }
    DecodeSessionKind kind = DecodeSessionKind::kNone;
    OSStatus status = kVTCouldNotFindVideoDecoderErr;
    if (VTIsHardwareDecodeSupported(record->codec_type) != 0) {
      status = TryCreateSession(description, YES);
      if (status == noErr) {
        kind = DecodeSessionKind::kHardware;
      }
    }
    if (kind == DecodeSessionKind::kNone && status != kDecoderNotAvailableNow) {
      status = TryCreateSession(description, NO);
      if (status == noErr) {
        kind = DecodeSessionKind::kSoftware;
      }
    }
    CFRelease(description);
    return status == kDecoderNotAvailableNow ? DecodeSessionKind::kUnknown : kind;
  }
}

int32_t SystemPlatformProbe::MaximumOutputChannels() const {
#if TARGET_OS_IOS || TARGET_OS_TV
  return static_cast<int32_t>([AVAudioSession sharedInstance].maximumOutputNumberOfChannels);
#else
  return 0;
#endif
}

bool SystemPlatformProbe::EligibleForHdrPlayback() const { return AVPlayer.eligibleForHDRPlayback; }

std::shared_ptr<const PlatformProbe> MakeSystemPlatformProbe() {
  return std::make_shared<SystemPlatformProbe>();
}

}
