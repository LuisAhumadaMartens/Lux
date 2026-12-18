#include "penumbra/apple/sample_buffer_audio_output.h"

#import <AVFoundation/AVFoundation.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <utility>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "penumbra/apple/core_media_convert.h"

namespace penumbra::apple {

class SampleBufferAudioOutput::Impl {
 public:
  Impl() {
    synchronizer = [[AVSampleBufferRenderSynchronizer alloc] init];
    renderer = [[AVSampleBufferAudioRenderer alloc] init];
    renderer.audioTimePitchAlgorithm = AVAudioTimePitchAlgorithmSpectral;
    [synchronizer addRenderer:renderer];
    queue = dispatch_queue_create("lux.apple.audio_output", DISPATCH_QUEUE_SERIAL);
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void DropObserver() {
    if (observer != nil) {
      [synchronizer removeTimeObserver:observer];
      observer = nil;
    }
  }

  ~Impl() {
    DropObserver();
    [renderer stopRequestingMediaData];
  }

  AVSampleBufferRenderSynchronizer* synchronizer;
  AVSampleBufferAudioRenderer* renderer;
  dispatch_queue_t queue;
  id observer = nil;
};

SampleBufferAudioOutput::SampleBufferAudioOutput() : impl_(std::make_unique<Impl>()) {}

SampleBufferAudioOutput::~SampleBufferAudioOutput() = default;

absl::Status SampleBufferAudioOutput::Enqueue(CMSampleBufferRef buffer) {
  if (buffer == nullptr) {
    return absl::InvalidArgumentError("A sample buffer is required");
  }
  if (absl::Status failure = Status(); !failure.ok()) {
    return failure;
  }
  [impl_->renderer enqueueSampleBuffer:buffer];
  return absl::OkStatus();
}

bool SampleBufferAudioOutput::ReadyForMoreMediaData() const {
  return impl_->renderer.readyForMoreMediaData;
}

absl::Status SampleBufferAudioOutput::Status() const {
  if (impl_->renderer.status != AVQueuedSampleBufferRenderingStatusFailed) {
    return absl::OkStatus();
  }
  const char* description = impl_->renderer.error.localizedDescription.UTF8String;
  return absl::InternalError(absl::StrCat("The audio renderer failed: ",
                                          description != nullptr ? description : "unknown"));
}

void SampleBufferAudioOutput::Flush() { [impl_->renderer flush]; }

void SampleBufferAudioOutput::SetVolume(double volume) {
  impl_->renderer.volume = static_cast<float>(std::clamp(volume, 0.0, 1.0));
}

double SampleBufferAudioOutput::Volume() const { return impl_->renderer.volume; }

void SampleBufferAudioOutput::SetMuted(bool muted) { impl_->renderer.muted = muted; }

bool SampleBufferAudioOutput::Muted() const { return impl_->renderer.muted; }

absl::Status SampleBufferAudioOutput::SetRate(double rate, bool preserve_pitch) {
  if (!std::isfinite(rate) || rate < 0.0) {
    return absl::InvalidArgumentError("The playback rate must be finite and not negative");
  }
  impl_->renderer.audioTimePitchAlgorithm =
      preserve_pitch ? AVAudioTimePitchAlgorithmSpectral : AVAudioTimePitchAlgorithmVarispeed;
  impl_->synchronizer.rate = static_cast<float>(rate);
  return absl::OkStatus();
}

absl::Status SampleBufferAudioOutput::Play(MediaTime at, double rate, bool preserve_pitch) {
  if (!std::isfinite(rate) || rate <= 0.0) {
    return absl::InvalidArgumentError("The playback rate must be finite and positive");
  }
  if (!at.is_finite()) {
    return absl::InvalidArgumentError("The start time must be finite");
  }
  impl_->renderer.audioTimePitchAlgorithm =
      preserve_pitch ? AVAudioTimePitchAlgorithmSpectral : AVAudioTimePitchAlgorithmVarispeed;
  [impl_->synchronizer setRate:static_cast<float>(rate) time:ToCoreMediaTime(at)];
  return absl::OkStatus();
}

void SampleBufferAudioOutput::Pause() { impl_->synchronizer.rate = 0.0F; }

void SampleBufferAudioOutput::Hold(MediaTime at) {
  [impl_->synchronizer setRate:0.0F time:ToCoreMediaTime(at)];
}

void SampleBufferAudioOutput::NotifyWhenReady(std::function<void()> callback) {
  AVSampleBufferAudioRenderer* const renderer = impl_->renderer;
  [renderer stopRequestingMediaData];
  if (!callback) {
    return;
  }
  auto shared = std::make_shared<std::function<void()>>(std::move(callback));
  __weak AVSampleBufferAudioRenderer* const weak_renderer = renderer;
  [renderer requestMediaDataWhenReadyOnQueue:impl_->queue
                                  usingBlock:^{
                                    [weak_renderer stopRequestingMediaData];
                                    (*shared)();
                                  }];
}

void SampleBufferAudioOutput::NotifyWhenReached(MediaTime time, std::function<void()> callback) {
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

double SampleBufferAudioOutput::Rate() const {
  return CMTimebaseGetRate(impl_->synchronizer.timebase);
}

bool SampleBufferAudioOutput::PreservesPitch() const {
  return
      [impl_->renderer.audioTimePitchAlgorithm isEqualToString:AVAudioTimePitchAlgorithmSpectral];
}

MediaTime SampleBufferAudioOutput::CurrentTime() const {
  return FromCoreMediaTime(impl_->synchronizer.currentTime);
}

CFTypeRef SampleBufferAudioOutput::Synchronizer() const {
  return (__bridge CFTypeRef)impl_->synchronizer;
}

}
