#include "videotoolbox_session_observer.h"

#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFDictionary.h>
#include <CoreFoundation/CFNumber.h>
#include <CoreMedia/CMFormatDescription.h>
#include <MacTypes.h>
#include <VideoToolbox/VTDecompressionProperties.h>
#include <VideoToolbox/VTDecompressionSession.h>
#include <VideoToolbox/VTSession.h>

#include <atomic>
#include <cstddef>

namespace penumbra::desktop::decode_test {
namespace {

struct AtomicSessionCounts {
  std::atomic<size_t> created{0};
  std::atomic<size_t> hardware{0};
};

AtomicSessionCounts& SessionCounts() {
  static AtomicSessionCounts counts;
  return counts;
}

OSStatus ObserveDecompressionSessionCreate(
    CFAllocatorRef allocator, CMVideoFormatDescriptionRef format,
    CFDictionaryRef specification, CFDictionaryRef buffer_attributes,
    const VTDecompressionOutputCallbackRecord* callback,
    VTDecompressionSessionRef* session) {
  const OSStatus status = VTDecompressionSessionCreate(
      allocator, format, specification, buffer_attributes, callback, session);
  if (status == noErr &&
      CMFormatDescriptionGetMediaSubType(format) == kCMVideoCodecType_HEVC) {
    auto& counts = SessionCounts();
    ++counts.created;
    CFTypeRef hardware = nullptr;
    if (VTSessionCopyProperty(
            *session,
            kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder,
            kCFAllocatorDefault, static_cast<void*>(&hardware)) == noErr &&
        hardware == kCFBooleanTrue) {
      ++counts.hardware;
    }
    if (hardware != nullptr) {
      CFRelease(hardware);
    }
  }
  return status;
}

struct SessionCreateInterposition {
  decltype(&VTDecompressionSessionCreate) observer;
  decltype(&VTDecompressionSessionCreate) original;
};

[[gnu::used, gnu::section("__DATA,__interpose")]]
constinit const SessionCreateInterposition kSessionCreateInterposition{
    .observer = ObserveDecompressionSessionCreate,
    .original = VTDecompressionSessionCreate};

}

HevcSessionCounts ObservedHevcSessions() {
  const auto& counts = SessionCounts();
  return {.created = counts.created.load(), .hardware = counts.hardware.load()};
}

}
