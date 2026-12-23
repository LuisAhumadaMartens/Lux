#import <Foundation/Foundation.h>
#import <MediaAccessibility/MediaAccessibility.h>

#include <atomic>

#include "gtest/gtest.h"
#include "penumbra/apple/caption_preferences.h"

namespace penumbra::apple {
namespace {

CaptionDisplay Expected(MACaptionAppearanceDisplayType type) {
  switch (type) {
    case kMACaptionAppearanceDisplayTypeAlwaysOn:
      return CaptionDisplay::kAlwaysOn;
    case kMACaptionAppearanceDisplayTypeAutomatic:
      return CaptionDisplay::kAutomatic;
    case kMACaptionAppearanceDisplayTypeForcedOnly:
      return CaptionDisplay::kForcedOnly;
    default:
      return CaptionDisplay::kUnknown;
  }
}

TEST(SystemCaptionDisplaySourceTest, ReadsTheUserDisplayType) {
  const auto source = MakeSystemCaptionDisplaySource();
  ASSERT_NE(source, nullptr);
  EXPECT_EQ(source->Read(),
            Expected(MACaptionAppearanceGetDisplayType(kMACaptionAppearanceDomainUser)));
}

TEST(SystemCaptionDisplaySourceTest, SettingsChangesReachTheCallback) {
  const auto source = MakeSystemCaptionDisplaySource();
  std::atomic<int> count = 0;
  source->Observe([&count] { count.fetch_add(1); });
  [[NSNotificationCenter defaultCenter]
      postNotificationName:(__bridge NSString*)kMACaptionAppearanceSettingsChangedNotification
                    object:nil];
  EXPECT_EQ(count.load(), 1);
}

TEST(SystemCaptionDisplaySourceTest, ObservingAgainReplacesTheCallback) {
  const auto source = MakeSystemCaptionDisplaySource();
  std::atomic<int> first = 0;
  std::atomic<int> second = 0;
  source->Observe([&first] { first.fetch_add(1); });
  source->Observe([&second] { second.fetch_add(1); });
  [[NSNotificationCenter defaultCenter]
      postNotificationName:(__bridge NSString*)kMACaptionAppearanceSettingsChangedNotification
                    object:nil];
  EXPECT_EQ(first.load(), 0);
  EXPECT_EQ(second.load(), 1);
}

TEST(SystemCaptionDisplaySourceTest, DestroyingTheSourceStopsTheCallback) {
  std::atomic<int> count = 0;
  {
    const auto source = MakeSystemCaptionDisplaySource();
    source->Observe([&count] { count.fetch_add(1); });
  }
  [[NSNotificationCenter defaultCenter]
      postNotificationName:(__bridge NSString*)kMACaptionAppearanceSettingsChangedNotification
                    object:nil];
  EXPECT_EQ(count.load(), 0);
}

}
}
