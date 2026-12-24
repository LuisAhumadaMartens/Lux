#include "penumbra/apple/video_output.h"

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>

#include <memory>

#include "absl/status/status.h"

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
        if (content.superlayer == _host) {
          [content removeFromSuperlayer];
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
  [_host insertSublayer:content atIndex:0];
  content.frame = _host.bounds;
  content.hidden = NO;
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
      if (content.superlayer == _host) {
        content.frame = _host.bounds;
      }
    }
    [CATransaction commit];
  }
}

@end

namespace penumbra::apple {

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
