#ifndef PENUMBRA_APPLE_SAMPLE_BUFFER_PICTURE_IN_PICTURE_H_
#define PENUMBRA_APPLE_SAMPLE_BUFFER_PICTURE_IN_PICTURE_H_

#include <memory>

#include "penumbra/apple/picture_in_picture_model.h"

#ifdef __OBJC__
#import <AVKit/AVKit.h>
#import <Foundation/Foundation.h>

@interface LuxPictureInPicturePlaybackDelegate
    : NSObject <AVPictureInPictureSampleBufferPlaybackDelegate>
- (instancetype)initWithModel:(penumbra::apple::PictureInPictureModel*)model;
- (void)detach;
@end
#endif

namespace penumbra::apple {

class SampleBufferPictureInPicture {
 public:
  [[nodiscard]] static bool Supported();

  SampleBufferPictureInPicture(PictureInPictureModel& model, const void* display_layer);
  SampleBufferPictureInPicture(const SampleBufferPictureInPicture&) = delete;
  SampleBufferPictureInPicture& operator=(const SampleBufferPictureInPicture&) = delete;
  ~SampleBufferPictureInPicture();

  [[nodiscard]] bool Ready() const;
  [[nodiscard]] bool Active() const;
  bool Start();
  void Stop();
  void InvalidatePlaybackState();

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
