#include "penumbra/apple/audio_session_notifications.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>

#if TARGET_OS_IPHONE
#import <AVFAudio/AVFAudio.h>
#endif

namespace penumbra::apple {

#if TARGET_OS_IPHONE
static_assert(static_cast<NSUInteger>(AVAudioSessionInterruptionTypeBegan) ==
              kInterruptionTypeBegan);
static_assert(static_cast<NSUInteger>(AVAudioSessionInterruptionTypeEnded) ==
              kInterruptionTypeEnded);
static_assert(static_cast<NSUInteger>(AVAudioSessionInterruptionOptionShouldResume) ==
              kInterruptionOptionShouldResume);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonUnknown) == 0);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonNewDeviceAvailable) == 1);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonOldDeviceUnavailable) == 2);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonCategoryChange) == 3);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonOverride) == 4);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonWakeFromSleep) == 6);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonNoSuitableRouteForCategory) ==
              7);
static_assert(static_cast<NSUInteger>(AVAudioSessionRouteChangeReasonRouteConfigurationChange) ==
              8);
#endif

NSNotificationName InterruptionNotificationName() {
#if TARGET_OS_IPHONE
  return AVAudioSessionInterruptionNotification;
#else
  return @"AVAudioSessionInterruptionNotification";
#endif
}

NSString* InterruptionTypeKey() {
#if TARGET_OS_IPHONE
  return AVAudioSessionInterruptionTypeKey;
#else
  return @"AVAudioSessionInterruptionTypeKey";
#endif
}

NSString* InterruptionOptionKey() {
#if TARGET_OS_IPHONE
  return AVAudioSessionInterruptionOptionKey;
#else
  return @"AVAudioSessionInterruptionOptionKey";
#endif
}

NSNotificationName RouteChangeNotificationName() {
#if TARGET_OS_IPHONE
  return AVAudioSessionRouteChangeNotification;
#else
  return @"AVAudioSessionRouteChangeNotification";
#endif
}

NSString* RouteChangeReasonKey() {
#if TARGET_OS_IPHONE
  return AVAudioSessionRouteChangeReasonKey;
#else
  return @"AVAudioSessionRouteChangeReasonKey";
#endif
}

RouteChangeReason RouteChangeReasonFromRaw(NSUInteger raw) {
  switch (raw) {
    case 1:
      return RouteChangeReason::kNewDeviceAvailable;
    case 2:
      return RouteChangeReason::kOldDeviceUnavailable;
    case 3:
      return RouteChangeReason::kCategoryChange;
    case 4:
      return RouteChangeReason::kOverride;
    case 6:
      return RouteChangeReason::kWakeFromSleep;
    case 7:
      return RouteChangeReason::kNoSuitableRouteForCategory;
    case 8:
      return RouteChangeReason::kRouteConfigurationChange;
    default:
      return RouteChangeReason::kUnknown;
  }
}

AudioSessionNotificationBridge::AudioSessionNotificationBridge(NSNotificationCenter* center,
                                                               NSOperationQueue* queue,
                                                               AudioSessionController& controller)
    : center_(center) {
  AudioSessionController* target = &controller;
  interruption_token_ =
      [center addObserverForName:InterruptionNotificationName()
                          object:nil
                           queue:queue
                      usingBlock:^(NSNotification* notification) {
                        NSDictionary* const info = notification.userInfo;
                        NSNumber* const type = info[InterruptionTypeKey()];
                        if (![type isKindOfClass:[NSNumber class]]) {
                          return;
                        }
                        if (type.unsignedIntegerValue == kInterruptionTypeBegan) {
                          target->OnInterruptionBegan();
                          return;
                        }
                        if (type.unsignedIntegerValue != kInterruptionTypeEnded) {
                          return;
                        }
                        NSNumber* const options = info[InterruptionOptionKey()];
                        const bool should_resume =
                            [options isKindOfClass:[NSNumber class]] &&
                            (options.unsignedIntegerValue & kInterruptionOptionShouldResume) != 0;
                        target->OnInterruptionEnded(should_resume);
                      }];
  route_token_ = [center
      addObserverForName:RouteChangeNotificationName()
                  object:nil
                   queue:queue
              usingBlock:^(NSNotification* notification) {
                NSNumber* const reason = notification.userInfo[RouteChangeReasonKey()];
                if (![reason isKindOfClass:[NSNumber class]]) {
                  return;
                }
                target->OnRouteChange(RouteChangeReasonFromRaw(reason.unsignedIntegerValue));
              }];
}

AudioSessionNotificationBridge::~AudioSessionNotificationBridge() {
  [center_ removeObserver:interruption_token_];
  [center_ removeObserver:route_token_];
}

}
