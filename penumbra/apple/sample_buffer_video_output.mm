#include "penumbra/apple/sample_buffer_video_output.h"

#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "penumbra/apple/core_media_convert.h"

namespace penumbra::apple {
namespace {

constexpr NSInteger kSessionWasInterrupted = -11818;
constexpr NSInteger kMediaServicesWereReset = -11819;

}

class SampleBufferVideoOutput::Impl {
 public:
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  explicit Impl(CFTypeRef shared) {
    layer = [[AVSampleBufferDisplayLayer alloc] init];
    synchronizer = shared != nullptr ? (__bridge AVSampleBufferRenderSynchronizer*)shared
                                     : [[AVSampleBufferRenderSynchronizer alloc] init];
    [synchronizer addRenderer:layer.sampleBufferRenderer];
    queue = dispatch_queue_create("lux.apple.video_output", DISPATCH_QUEUE_SERIAL);
  }

  void DropObserver() {
    if (observer != nil) {
      [synchronizer removeTimeObserver:observer];
      observer = nil;
    }
  }

  ~Impl() {
    DropObserver();
    [layer removeFromSuperlayer];
    [layer.sampleBufferRenderer stopRequestingMediaData];
    [synchronizer removeRenderer:layer.sampleBufferRenderer
                          atTime:kCMTimeZero
               completionHandler:nil];
  }

  AVSampleBufferDisplayLayer* layer;
  AVSampleBufferRenderSynchronizer* synchronizer;
  dispatch_queue_t queue;
  id observer = nil;
};

SampleBufferVideoOutput::SampleBufferVideoOutput(CFTypeRef synchronizer)
    : impl_(std::make_unique<Impl>(synchronizer)) {}

SampleBufferVideoOutput::~SampleBufferVideoOutput() = default;

void SampleBufferVideoOutput::Enqueue(CMSampleBufferRef buffer) {
  [impl_->layer.sampleBufferRenderer enqueueSampleBuffer:buffer];
}

bool SampleBufferVideoOutput::ReadyForMoreMediaData() const {
  return impl_->layer.sampleBufferRenderer.readyForMoreMediaData;
}

absl::Status SampleBufferVideoOutput::Status() const {
  AVSampleBufferVideoRenderer* const renderer = impl_->layer.sampleBufferRenderer;
  if (renderer.status != AVQueuedSampleBufferRenderingStatusFailed) {
    return absl::OkStatus();
  }
  NSError* const error = renderer.error;
  const char* description = error.localizedDescription.UTF8String;
  const std::string message =
      absl::StrCat("The video renderer failed: ", description != nullptr ? description : "unknown");
  if (error != nil && [error.domain isEqualToString:AVFoundationErrorDomain]) {
    if (error.code == AVErrorDecodeFailed) {
      return absl::DataLossError(message);
    }
    if (error.code == kMediaServicesWereReset || error.code == kSessionWasInterrupted) {
      return absl::UnavailableError(message);
    }
  }
  return absl::InternalError(message);
}

bool SampleBufferVideoOutput::RequiresFlushToResumeDecoding() const {
  return impl_->layer.sampleBufferRenderer.requiresFlushToResumeDecoding;
}

void SampleBufferVideoOutput::Flush() { [impl_->layer.sampleBufferRenderer flush]; }

void SampleBufferVideoOutput::SetReadyCallback(std::function<void()> callback) {
  AVSampleBufferVideoRenderer* const renderer = impl_->layer.sampleBufferRenderer;
  [renderer stopRequestingMediaData];
  if (!callback) {
    return;
  }
  auto shared = std::make_shared<std::function<void()>>(std::move(callback));
  [renderer requestMediaDataWhenReadyOnQueue:impl_->queue
                                  usingBlock:^{
                                    (*shared)();
                                  }];
}

void SampleBufferVideoOutput::NotifyWhenReady(std::function<void()> callback) {
  AVSampleBufferVideoRenderer* const renderer = impl_->layer.sampleBufferRenderer;
  [renderer stopRequestingMediaData];
  if (!callback) {
    return;
  }
  auto shared = std::make_shared<std::function<void()>>(std::move(callback));
  __weak AVSampleBufferVideoRenderer* const weak_renderer = renderer;
  [renderer requestMediaDataWhenReadyOnQueue:impl_->queue
                                  usingBlock:^{
                                    [weak_renderer stopRequestingMediaData];
                                    (*shared)();
                                  }];
}

void SampleBufferVideoOutput::ClearReadyCallback() {
  [impl_->layer.sampleBufferRenderer stopRequestingMediaData];
}

void SampleBufferVideoOutput::NotifyWhenReached(MediaTime time, std::function<void()> callback) {
  impl_->DropObserver();
  if (!callback || !time.is_finite()) {
    return;
  }
  auto shared = std::make_shared<std::function<void()>>(std::move(callback));
  NSValue* const boundary = [NSValue valueWithCMTime:ToCoreMediaTime(time)];
  impl_->observer = [impl_->synchronizer addBoundaryTimeObserverForTimes:@[ boundary ]
                                                                   queue:impl_->queue
                                                              usingBlock:^{
                                                                (*shared)();
                                                              }];
}

CFTypeRef SampleBufferVideoOutput::DisplayLayer() const { return (__bridge CFTypeRef)impl_->layer; }

absl::Status SampleBufferVideoOutput::Play(MediaTime at, double rate) {
  if (!std::isfinite(rate) || rate <= 0.0) {
    return absl::InvalidArgumentError("The playback rate must be finite and positive");
  }
  if (!at.is_finite()) {
    return absl::InvalidArgumentError("The start time must be finite");
  }
  [impl_->synchronizer setRate:static_cast<float>(rate) time:ToCoreMediaTime(at)];
  return absl::OkStatus();
}

void SampleBufferVideoOutput::Pause() { impl_->synchronizer.rate = 0.0F; }

void SampleBufferVideoOutput::Hold(MediaTime at) {
  [impl_->synchronizer setRate:0.0F time:ToCoreMediaTime(at)];
}

MediaTime SampleBufferVideoOutput::CurrentTime() const {
  return FromCoreMediaTime(impl_->synchronizer.currentTime);
}

}
