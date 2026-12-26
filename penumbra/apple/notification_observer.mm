#include "penumbra/apple/notification_observer.h"

#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>

#if TARGET_OS_IOS || TARGET_OS_TV
#import <UIKit/UIKit.h>
#endif

#include <functional>
#include <memory>
#include <utility>

namespace penumbra::apple {

struct NotificationObserver::State {
  NSNotificationCenter* center = nil;
  NSMutableArray* tokens = nil;
};

NotificationObserver::NotificationObserver(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

NotificationObserver::~NotificationObserver() {
  NSNotificationCenter* const center = state_->center;
  [state_->tokens enumerateObjectsUsingBlock:^(id token, NSUInteger, BOOL*) {
    [center removeObserver:token];
  }];
}

std::unique_ptr<NotificationObserver> NotificationObserver::Create(
    NSNotificationCenter* center, NSArray<NSNotificationName>* names,
    std::function<void()> callback) {
  auto state = std::make_unique<State>();
  state->center = center;
  state->tokens = [NSMutableArray arrayWithCapacity:names.count];
  auto shared = std::make_shared<std::function<void()>>(std::move(callback));
  NSMutableArray* const tokens = state->tokens;
  [names enumerateObjectsUsingBlock:^(NSNotificationName name, NSUInteger, BOOL*) {
    const id token = [center addObserverForName:name
                                         object:nil
                                          queue:nil
                                     usingBlock:^(NSNotification*) {
                                       (*shared)();
                                     }];
    [tokens addObject:token];
  }];
  return std::unique_ptr<NotificationObserver>(new NotificationObserver(std::move(state)));
}

std::unique_ptr<NotificationObserver> NotificationObserver::CreateForOutputChanges(
    std::function<void()> callback) {
  NSMutableArray<NSNotificationName>* const names =
      [NSMutableArray arrayWithObject:AVPlayerEligibleForHDRPlaybackDidChangeNotification];
#if TARGET_OS_IOS || TARGET_OS_TV
  [names addObject:AVAudioSessionRouteChangeNotification];
  [names addObject:UIScreenModeDidChangeNotification];
#endif
  return Create([NSNotificationCenter defaultCenter], names, std::move(callback));
}

}
