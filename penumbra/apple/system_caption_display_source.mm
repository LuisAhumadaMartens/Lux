#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <MediaAccessibility/MediaAccessibility.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/notification_observer.h"
#include "penumbra/apple/system_caption_appearance.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {
namespace {

constexpr auto kDomain = kMACaptionAppearanceDomainUser;
constexpr std::size_t kRgbaComponents = 4;
constexpr double kChannelMaximum = 255;

bool Overrides(MACaptionAppearanceBehavior behavior) {
  return behavior == kMACaptionAppearanceBehaviorUseValue;
}

std::optional<double> ReadFraction(const CaptionAppearanceApi::Scalar& read) {
  MACaptionAppearanceBehavior behavior = kMACaptionAppearanceBehaviorUseContentIfAvailable;
  const double value = read(&behavior);
  if (!Overrides(behavior) || !std::isfinite(value) || value < 0 || value > 1) {
    return std::nullopt;
  }
  return value;
}

std::uint8_t Channel(CGFloat component) {
  return static_cast<std::uint8_t>(std::lround(component * kChannelMaximum));
}

std::optional<CaptionColor> ReadColor(const CaptionAppearanceApi::Color& read) {
  MACaptionAppearanceBehavior behavior = kMACaptionAppearanceBehaviorUseContentIfAvailable;
  CGColorRef color = read(&behavior);
  if (color == nullptr) {
    return std::nullopt;
  }
  std::optional<CaptionColor> result;
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGColorRef converted =
      CGColorCreateCopyByMatchingToColorSpace(space, kCGRenderingIntentDefault, color, nullptr);
  if (Overrides(behavior) && converted != nullptr &&
      CGColorGetNumberOfComponents(converted) == kRgbaComponents) {
    const std::span<const CGFloat, kRgbaComponents> components(CGColorGetComponents(converted),
                                                               kRgbaComponents);
    bool valid = true;
    for (const CGFloat component : components) {
      valid = valid && std::isfinite(component) && component >= 0 && component <= 1;
    }
    if (valid) {
      result = CaptionColor{.red = Channel(components[0]),
                            .green = Channel(components[1]),
                            .blue = Channel(components[2])};
    }
  }
  CGColorRelease(converted);
  CGColorSpaceRelease(space);
  CGColorRelease(color);
  return result;
}

std::optional<CaptionEdgeStyle> ReadEdge(const CaptionAppearanceApi::Edge& read) {
  MACaptionAppearanceBehavior behavior = kMACaptionAppearanceBehaviorUseContentIfAvailable;
  const MACaptionAppearanceTextEdgeStyle edge = read(&behavior);
  if (!Overrides(behavior)) {
    return std::nullopt;
  }
  switch (edge) {
    case kMACaptionAppearanceTextEdgeStyleNone:
      return CaptionEdgeStyle::kNone;
    case kMACaptionAppearanceTextEdgeStyleRaised:
      return CaptionEdgeStyle::kRaised;
    case kMACaptionAppearanceTextEdgeStyleDepressed:
      return CaptionEdgeStyle::kDepressed;
    case kMACaptionAppearanceTextEdgeStyleUniform:
      return CaptionEdgeStyle::kUniform;
    case kMACaptionAppearanceTextEdgeStyleDropShadow:
      return CaptionEdgeStyle::kDropShadow;
    default:
      return std::nullopt;
  }
}

class SystemCaptionDisplaySource final : public CaptionDisplaySource {
 public:
  explicit SystemCaptionDisplaySource(CaptionAppearanceApi api) : api_(std::move(api)) {}

  [[nodiscard]] CaptionPreferences ReadStyle() const override {
    CaptionPreferences result;
    MACaptionAppearanceBehavior behavior = kMACaptionAppearanceBehaviorUseContentIfAvailable;
    const double size = api_.size(&behavior);
    if (Overrides(behavior) && std::isfinite(size) && size > 0) {
      result.font_size_scale = size;
    }
    result.text_color = ReadColor(api_.foreground);
    result.text_opacity = ReadFraction(api_.foreground_opacity);
    result.background_color = ReadColor(api_.background);
    result.background_opacity = ReadFraction(api_.background_opacity);
    result.window_color = ReadColor(api_.window);
    result.window_opacity = ReadFraction(api_.window_opacity);
    result.edge_style = ReadEdge(api_.edge);
    return result;
  }

  [[nodiscard]] CaptionDisplay Read() const override {
    switch (MACaptionAppearanceGetDisplayType(kDomain)) {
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
  CaptionAppearanceApi api_;
  std::unique_ptr<NotificationObserver> observer_;
};

}

CaptionAppearanceApi SystemCaptionAppearanceApi() {
  return {.size =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceGetRelativeCharacterSize(kDomain, behavior);
              },
          .foreground =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceCopyForegroundColor(kDomain, behavior);
              },
          .foreground_opacity =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceGetForegroundOpacity(kDomain, behavior);
              },
          .background =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceCopyBackgroundColor(kDomain, behavior);
              },
          .background_opacity =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceGetBackgroundOpacity(kDomain, behavior);
              },
          .window =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceCopyWindowColor(kDomain, behavior);
              },
          .window_opacity =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceGetWindowOpacity(kDomain, behavior);
              },
          .edge =
              [](MACaptionAppearanceBehavior* behavior) {
                return MACaptionAppearanceGetTextEdgeStyle(kDomain, behavior);
              }};
}

std::shared_ptr<CaptionDisplaySource> MakeSystemCaptionDisplaySource() {
  return MakeSystemCaptionDisplaySource(SystemCaptionAppearanceApi());
}

std::shared_ptr<CaptionDisplaySource> MakeSystemCaptionDisplaySource(CaptionAppearanceApi api) {
  return std::make_shared<SystemCaptionDisplaySource>(std::move(api));
}

}
