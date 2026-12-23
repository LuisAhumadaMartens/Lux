#import <Foundation/Foundation.h>
#import <MediaAccessibility/MediaAccessibility.h>

#include <functional>
#include <memory>
#include <utility>

#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/notification_observer.h"

namespace penumbra::apple {
namespace {

class SystemCaptionDisplaySource final : public CaptionDisplaySource {
 public:
  [[nodiscard]] CaptionDisplay Read() const override {
    switch (MACaptionAppearanceGetDisplayType(kMACaptionAppearanceDomainUser)) {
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

  void Observe(std::function<void()> changed) override {
    observer_.reset();
    observer_ = NotificationObserver::Create(
        [NSNotificationCenter defaultCenter],
        @[ (__bridge NSString*)kMACaptionAppearanceSettingsChangedNotification ],
        std::move(changed));
  }

 private:
  std::unique_ptr<NotificationObserver> observer_;
};

}

std::shared_ptr<CaptionDisplaySource> MakeSystemCaptionDisplaySource() {
  return std::make_shared<SystemCaptionDisplaySource>();
}

}
