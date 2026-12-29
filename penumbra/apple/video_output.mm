#include "penumbra/apple/video_output.h"

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include <cstdint>
#include <memory>

#include "absl/status/status.h"
#include "penumbra/interface/stream_info.h"

namespace {

using penumbra::VideoRotation;

const char kVideoRotationKey = 0;

CGAffineTransform RotationTransform(CALayer* content, VideoRotation rotation) {
  CALayer* const coordinates = content.superlayer != nil ? content.superlayer : content;
  const CGFloat direction = [coordinates contentsAreFlipped] ? 1 : -1;
  switch (rotation) {
    case VideoRotation::k90:
      return CGAffineTransformMake(0, direction, -direction, 0, 0, 0);
    case VideoRotation::k180:
      return CGAffineTransformMake(-1, 0, 0, -1, 0, 0);
    case VideoRotation::k270:
      return CGAffineTransformMake(0, -direction, direction, 0, 0, 0);
    case VideoRotation::kNone:
      return CGAffineTransformIdentity;
  }
}

void LayoutVideoLayer(CALayer* content, CGRect frame) {
  NSNumber* const value = objc_getAssociatedObject(content, &kVideoRotationKey);
  if (value == nil) {
    content.frame = frame;
    return;
  }
  const auto rotation = static_cast<VideoRotation>(value.unsignedCharValue);
  const CGSize size = frame.size;
  const CGSize bounds = penumbra::SwapsAxes(rotation) ? CGSizeMake(size.height, size.width) : size;
  [content setAffineTransform:RotationTransform(content, rotation)];
  content.bounds = CGRectMake(0, 0, bounds.width, bounds.height);
  content.position = CGPointMake(CGRectGetMidX(frame), CGRectGetMidY(frame));
}

}

@interface LuxVideoHost : NSObject
- (void)setHost:(CALayer*)host;
- (void)show:(CALayer*)content;
@end

@implementation LuxVideoHost {
  CALayer* _host;
  NSHashTable<CALayer*>* _contents;
}

- (instancetype)init {
  self = [super init];
  if (self != nil) {
    _contents = [NSHashTable weakObjectsHashTable];
  }
  return self;
}

- (void)dealloc {
  [self setHost:nil];
}

- (void)setHost:(CALayer*)host {
  @synchronized(self) {
    if (host == _host) {
      return;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    if (_host != nil) {
      [_host removeObserver:self forKeyPath:@"bounds"];
      NSEnumerator<CALayer*>* const contents = _contents.objectEnumerator;
      while (CALayer* const content = contents.nextObject) {
        @synchronized(content) {
          if (content.superlayer == _host) {
            [content removeFromSuperlayer];
          }
        }
      }
    }
    _host = host;
    if (_host != nil) {
      NSEnumerator<CALayer*>* const contents = _contents.objectEnumerator;
      while (CALayer* const content = contents.nextObject) {
        [self placeLocked:content];
      }
      [_host addObserver:self forKeyPath:@"bounds" options:0 context:nullptr];
    }
    [CATransaction commit];
  }
}

- (void)show:(CALayer*)content {
  @synchronized(self) {
    [_contents addObject:content];
    if (_host == nil) {
      return;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    [self placeLocked:content];
    [CATransaction commit];
  }
}

- (void)placeLocked:(CALayer*)content {
  @synchronized(content) {
    [_host insertSublayer:content atIndex:0];
    LayoutVideoLayer(content, _host.bounds);
    content.hidden = NO;
  }
}

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
  @synchronized(self) {
    if (object != _host) {
      [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
      return;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    NSEnumerator<CALayer*>* const contents = _contents.objectEnumerator;
    while (CALayer* const content = contents.nextObject) {
      @synchronized(content) {
        if (content.superlayer == _host) {
          LayoutVideoLayer(content, _host.bounds);
        }
      }
    }
    [CATransaction commit];
  }
}

@end

namespace penumbra::apple {

void SetVideoLayerRotation(CFTypeRef content_layer, VideoRotation rotation) {
  auto* const content = (__bridge CALayer*)content_layer;
  @synchronized(content) {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    const CGRect frame = content.frame;
    objc_setAssociatedObject(content, &kVideoRotationKey, @(static_cast<uint8_t>(rotation)),
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    LayoutVideoLayer(content, frame);
    [CATransaction commit];
  }
}

class VideoOutput::Impl {
 public:
  LuxVideoHost* host = [[LuxVideoHost alloc] init];
};

VideoOutput::VideoOutput() : impl_(std::make_unique<Impl>()) {}

VideoOutput::~VideoOutput() { [impl_->host setHost:nil]; }

absl::Status VideoOutput::SetHost(void* host_layer) {
  id const object = (__bridge id)host_layer;
  if (object != nil && ![object isKindOfClass:[CALayer class]]) {
    [impl_->host setHost:nil];
    return absl::InvalidArgumentError("the video output of the Apple port is a CALayer");
  }
  [impl_->host setHost:object];
  return absl::OkStatus();
}

void VideoOutput::Show(CFTypeRef content_layer) {
  if (content_layer != nullptr) {
    [impl_->host show:(__bridge CALayer*)content_layer];
  }
}

}
