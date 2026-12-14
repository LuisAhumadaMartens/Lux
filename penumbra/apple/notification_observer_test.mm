#include "penumbra/apple/notification_observer.h"

#import <Foundation/Foundation.h>

#include <atomic>
#include <memory>

#include "gtest/gtest.h"

namespace penumbra::apple {
namespace {

TEST(NotificationObserverTest, CallbackRunsForEveryNamedNotification) {
  NSNotificationCenter* const center = [[NSNotificationCenter alloc] init];
  std::atomic<int> count = 0;
  auto observer = NotificationObserver::Create(center, @[ @"LuxRouteChanged", @"LuxModeChanged" ],
                                               [&count] { count.fetch_add(1); });
  [center postNotificationName:@"LuxRouteChanged" object:nil];
  [center postNotificationName:@"LuxModeChanged" object:nil];
  [center postNotificationName:@"LuxUnrelated" object:nil];
  EXPECT_EQ(count.load(), 2);
}

TEST(NotificationObserverTest, DestructionStopsTheCallback) {
  NSNotificationCenter* const center = [[NSNotificationCenter alloc] init];
  std::atomic<int> count = 0;
  auto observer = NotificationObserver::Create(center, @[ @"LuxRouteChanged" ],
                                               [&count] { count.fetch_add(1); });
  [center postNotificationName:@"LuxRouteChanged" object:nil];
  observer.reset();
  [center postNotificationName:@"LuxRouteChanged" object:nil];
  EXPECT_EQ(count.load(), 1);
}

TEST(NotificationObserverTest, SystemObserverCanBeCreatedAndDestroyed) {
  auto observer = NotificationObserver::CreateForOutputChanges([] {});
  EXPECT_NE(observer, nullptr);
}

}
}
