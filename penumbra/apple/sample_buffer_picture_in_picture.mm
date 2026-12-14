#include "penumbra/apple/sample_buffer_picture_in_picture.h"

#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <CoreMedia/CoreMedia.h>

#include <TargetConditionals.h>

#include <memory>

namespace {

CMTimeRange ToCoreMediaRange(const penumbra::apple::PictureInPictureTimeRange& range) {
  const CMTime start = CMTimeMakeWithSeconds(range.start_seconds, 1000000);
  if (range.indefinite) {
    return CMTimeRangeMake(start, kCMTimePositiveInfinity);
  }
  return CMTimeRangeMake(start, CMTimeMakeWithSeconds(range.duration_seconds, 1000000));
}

}  // namespace

@implementation LuxPictureInPicturePlaybackDelegate {
  penumbra::apple::PictureInPictureModel* _model;
}

- (instancetype)initWithModel:(penumbra::apple::PictureInPictureModel*)model {
  self = [super init];
  if (self != nil) {
    _model = model;
  }
  return self;
}

- (void)detach {
  _model = nullptr;
}

- (void)pictureInPictureController:(AVPictureInPictureController*)controller
                        setPlaying:(BOOL)playing {
  if (_model != nullptr) {
    _model->SetPlaying(playing);
  }
}

- (CMTimeRange)pictureInPictureControllerTimeRangeForPlayback:
    (AVPictureInPictureController*)controller {
  if (_model == nullptr) {
    return CMTimeRangeMake(kCMTimeZero, kCMTimePositiveInfinity);
  }
  return ToCoreMediaRange(_model->TimeRange());
}

- (BOOL)pictureInPictureControllerIsPlaybackPaused:(AVPictureInPictureController*)controller {
  return _model == nullptr ? YES : _model->PlaybackPaused();
}

- (void)pictureInPictureController:(AVPictureInPictureController*)controller
         didTransitionToRenderSize:(CMVideoDimensions)newRenderSize {
}

- (void)pictureInPictureController:(AVPictureInPictureController*)controller
                    skipByInterval:(CMTime)skipInterval
                 completionHandler:(void (^)(void))completionHandler {
  if (_model != nullptr) {
    _model->SkipByInterval(CMTimeGetSeconds(skipInterval));
  }
  completionHandler();
}

@end

namespace penumbra::apple {

class SampleBufferPictureInPicture::Impl {
 public:
  Impl(PictureInPictureModel& model, const void* display_layer) : model_(&model) {
    if (![AVPictureInPictureController isPictureInPictureSupported] || display_layer == nullptr) {
      return;
    }
    delegate_ = [[LuxPictureInPicturePlaybackDelegate alloc] initWithModel:&model];
    auto* const layer = (__bridge AVSampleBufferDisplayLayer*)display_layer;
    AVPictureInPictureControllerContentSource* const source =
        [[AVPictureInPictureControllerContentSource alloc]
            initWithSampleBufferDisplayLayer:layer
                            playbackDelegate:delegate_];
    controller_ = [[AVPictureInPictureController alloc] initWithContentSource:source];
#if TARGET_OS_IOS
    controller_.canStartPictureInPictureAutomaticallyFromInline =
        model.StartsAutomaticallyFromInline();
#endif
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  ~Impl() {
    [controller_ stopPictureInPicture];
    [delegate_ detach];
  }

  [[nodiscard]] AVPictureInPictureController* Controller() const { return controller_; }

  void RefreshAutomaticStart() {
#if TARGET_OS_IOS
    controller_.canStartPictureInPictureAutomaticallyFromInline =
        model_->StartsAutomaticallyFromInline();
#endif
  }

 private:
  [[maybe_unused]] PictureInPictureModel* model_;
  LuxPictureInPicturePlaybackDelegate* delegate_ = nil;
  AVPictureInPictureController* controller_ = nil;
};

bool SampleBufferPictureInPicture::Supported() {
  return [AVPictureInPictureController isPictureInPictureSupported];
}

SampleBufferPictureInPicture::SampleBufferPictureInPicture(PictureInPictureModel& model,
                                                           const void* display_layer)
    : impl_(std::make_unique<Impl>(model, display_layer)) {}

SampleBufferPictureInPicture::~SampleBufferPictureInPicture() = default;

bool SampleBufferPictureInPicture::Ready() const { return impl_->Controller() != nil; }

bool SampleBufferPictureInPicture::Active() const {
  return impl_->Controller() != nil && impl_->Controller().pictureInPictureActive;
}

bool SampleBufferPictureInPicture::Start() {
  AVPictureInPictureController* const controller = impl_->Controller();
  if (controller == nil || !controller.pictureInPicturePossible) {
    return false;
  }
  [controller startPictureInPicture];
  return true;
}

void SampleBufferPictureInPicture::Stop() { [impl_->Controller() stopPictureInPicture]; }

void SampleBufferPictureInPicture::InvalidatePlaybackState() {
  impl_->RefreshAutomaticStart();
  [impl_->Controller() invalidatePlaybackState];
}

}
