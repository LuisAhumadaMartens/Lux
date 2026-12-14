#ifndef PENUMBRA_APPLE_AUDIO_SESSION_NOTIFICATIONS_H_
#define PENUMBRA_APPLE_AUDIO_SESSION_NOTIFICATIONS_H_

#import <Foundation/Foundation.h>

#include "penumbra/apple/audio_session_controller.h"

namespace penumbra::apple {

NSNotificationName InterruptionNotificationName();
NSString* InterruptionTypeKey();
NSString* InterruptionOptionKey();
NSNotificationName RouteChangeNotificationName();
NSString* RouteChangeReasonKey();

inline constexpr NSUInteger kInterruptionTypeEnded = 0;
inline constexpr NSUInteger kInterruptionTypeBegan = 1;
inline constexpr NSUInteger kInterruptionOptionShouldResume = 1;

RouteChangeReason RouteChangeReasonFromRaw(NSUInteger raw);

class AudioSessionNotificationBridge {
 public:
  AudioSessionNotificationBridge(NSNotificationCenter* center, NSOperationQueue* queue,
                                 AudioSessionController& controller);
  AudioSessionNotificationBridge(const AudioSessionNotificationBridge&) = delete;
  AudioSessionNotificationBridge& operator=(const AudioSessionNotificationBridge&) = delete;
  ~AudioSessionNotificationBridge();

 private:
  NSNotificationCenter* center_;
  id interruption_token_;
  id route_token_;
};

}

#endif
