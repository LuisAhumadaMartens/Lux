#ifndef PENUMBRA_APPLE_NOTIFICATION_OBSERVER_H_
#define PENUMBRA_APPLE_NOTIFICATION_OBSERVER_H_

#include <functional>
#include <memory>
#include <vector>

#ifdef __OBJC__
#import <Foundation/Foundation.h>
#endif

namespace penumbra::apple {

class NotificationObserver {
 public:
  NotificationObserver(const NotificationObserver&) = delete;
  NotificationObserver& operator=(const NotificationObserver&) = delete;
  ~NotificationObserver();

#ifdef __OBJC__
  static std::unique_ptr<NotificationObserver> Create(NSNotificationCenter* center,
                                                      NSArray<NSNotificationName>* names,
                                                      std::function<void()> callback);
#endif

  static std::unique_ptr<NotificationObserver> CreateForOutputChanges(
      std::function<void()> callback);

 private:
  struct State;
  explicit NotificationObserver(std::unique_ptr<State> state);

  std::unique_ptr<State> state_;
};

}

#endif
