#include "penumbra/apple/tvos_display_manager.h"

#if TARGET_OS_TV

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>

#include <memory>
#include <optional>
#include <utility>

#include "penumbra/apple/display_criteria.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

CMVideoCodecType CodecTypeOf(const DisplayCriteria& criteria) {
  if (criteria.dynamic_range == DynamicRange::kDolbyVision) {
    return kCMVideoCodecType_DolbyVisionHEVC;
  }
  switch (criteria.codec) {
    case CodecId::kH264:
      return kCMVideoCodecType_H264;
    case CodecId::kAv1:
      return kCMVideoCodecType_AV1;
    case CodecId::kVp9:
      return kCMVideoCodecType_VP9;
    default:
      return kCMVideoCodecType_HEVC;
  }
}

NSDictionary* ExtensionsOf(DynamicRange range) {
  switch (range) {
    case DynamicRange::kSdr:
      return nil;
    case DynamicRange::kHlg:
      return @{
        (__bridge NSString*)kCMFormatDescriptionExtension_ColorPrimaries :
            (__bridge NSString*)kCMFormatDescriptionColorPrimaries_ITU_R_2020,
        (__bridge NSString*)kCMFormatDescriptionExtension_TransferFunction :
            (__bridge NSString*)kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG,
        (__bridge NSString*)kCMFormatDescriptionExtension_YCbCrMatrix :
            (__bridge NSString*)kCMFormatDescriptionYCbCrMatrix_ITU_R_2020,
      };
    case DynamicRange::kHdr10:
    case DynamicRange::kDolbyVision:
      return @{
        (__bridge NSString*)kCMFormatDescriptionExtension_ColorPrimaries :
            (__bridge NSString*)kCMFormatDescriptionColorPrimaries_ITU_R_2020,
        (__bridge NSString*)kCMFormatDescriptionExtension_TransferFunction :
            (__bridge NSString*)kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ,
        (__bridge NSString*)kCMFormatDescriptionExtension_YCbCrMatrix :
            (__bridge NSString*)kCMFormatDescriptionYCbCrMatrix_ITU_R_2020,
      };
  }
  return nil;
}

AVDisplayCriteria* MakeCriteria(const DisplayCriteria& criteria) {
  CMVideoFormatDescriptionRef description = nullptr;
  const OSStatus status = CMVideoFormatDescriptionCreate(
      kCFAllocatorDefault, CodecTypeOf(criteria), criteria.width > 0 ? criteria.width : 1920,
      criteria.height > 0 ? criteria.height : 1080,
      (__bridge CFDictionaryRef)ExtensionsOf(criteria.dynamic_range), &description);
  if (status != noErr) {
    return nil;
  }
  AVDisplayCriteria* result =
      [[AVDisplayCriteria alloc] initWithRefreshRate:static_cast<float>(criteria.refresh_rate_hz)
                                   formatDescription:description];
  CFRelease(description);
  return result;
}

class TvosDisplayManager : public DisplayManager {
 public:
  explicit TvosDisplayManager(AVDisplayManager* manager) : manager_(manager) {}

  bool IsCriteriaMatchingEnabled() const override {
    return manager_.displayCriteriaMatchingEnabled;
  }

  void SetPreferredCriteria(const std::optional<DisplayCriteria>& criteria) override {
    manager_.preferredDisplayCriteria = criteria.has_value() ? MakeCriteria(*criteria) : nil;
  }

 private:
  AVDisplayManager* manager_;
};

}

std::shared_ptr<DisplayManager> MakeTvosDisplayManager(AVDisplayManager* manager) {
  return std::make_shared<TvosDisplayManager>(manager);
}

}

#endif
