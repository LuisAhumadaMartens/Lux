#import <Foundation/Foundation.h>
#import <MediaAccessibility/MediaAccessibility.h>

#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>

#include "gtest/gtest.h"
#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/system_caption_appearance.h"
#include "penumbra/interface/port_types.h"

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

struct FakeAppearance {
  MACaptionAppearanceBehavior behavior = kMACaptionAppearanceBehaviorUseValue;
  CGFloat size = 1.5;
  CGFloat opacity = 0.5;
  MACaptionAppearanceTextEdgeStyle edge = kMACaptionAppearanceTextEdgeStyleDropShadow;

  [[nodiscard]] CaptionAppearanceApi Api() const {
    const FakeAppearance values = *this;
    const auto scalar = [values](CGFloat value) {
      return [values, value](MACaptionAppearanceBehavior* behavior) {
        *behavior = values.behavior;
        return value;
      };
    };
    const auto color = [values](CGFloat red, CGFloat green, CGFloat blue) {
      return [values, red, green, blue](MACaptionAppearanceBehavior* behavior) {
        *behavior = values.behavior;
        return CGColorCreateSRGB(red, green, blue, 1);
      };
    };
    return {.size = scalar(values.size),
            .foreground = color(1, 0, 0),
            .foreground_opacity = scalar(values.opacity),
            .background = color(0, 1, 0),
            .background_opacity = scalar(values.opacity),
            .window = color(0, 0, 1),
            .window_opacity = scalar(values.opacity),
            .edge = [values](MACaptionAppearanceBehavior* behavior) {
              *behavior = values.behavior;
              return values.edge;
            }};
  }
};

void ExpectColor(const std::optional<CaptionColor>& color, std::uint8_t red, std::uint8_t green,
                 std::uint8_t blue) {
  ASSERT_TRUE(color.has_value());
  EXPECT_EQ(color->red, red);
  EXPECT_EQ(color->green, green);
  EXPECT_EQ(color->blue, blue);
}

TEST(SystemCaptionDisplaySourceTest, ReportsTheStyleTheUserOverrides) {
  const CaptionPreferences style =
      MakeSystemCaptionDisplaySource(FakeAppearance{}.Api())->ReadStyle();
  EXPECT_EQ(style.font_size_scale, std::optional<double>(1.5));
  ExpectColor(style.text_color, 255, 0, 0);
  ExpectColor(style.background_color, 0, 255, 0);
  ExpectColor(style.window_color, 0, 0, 255);
  EXPECT_EQ(style.text_opacity, std::optional<double>(0.5));
  EXPECT_EQ(style.background_opacity, std::optional<double>(0.5));
  EXPECT_EQ(style.window_opacity, std::optional<double>(0.5));
  EXPECT_EQ(style.edge_style, std::optional<CaptionEdgeStyle>(CaptionEdgeStyle::kDropShadow));
  EXPECT_FALSE(style.font_family.has_value());
  EXPECT_FALSE(style.enabled.has_value());
}

TEST(SystemCaptionDisplaySourceTest, KeepsTheAuthorsStyleWhereContentWins) {
  const FakeAppearance content{.behavior = kMACaptionAppearanceBehaviorUseContentIfAvailable};
  const CaptionPreferences style = MakeSystemCaptionDisplaySource(content.Api())->ReadStyle();
  EXPECT_FALSE(style.font_size_scale.has_value());
  EXPECT_FALSE(style.text_color.has_value());
  EXPECT_FALSE(style.text_opacity.has_value());
  EXPECT_FALSE(style.background_color.has_value());
  EXPECT_FALSE(style.background_opacity.has_value());
  EXPECT_FALSE(style.window_color.has_value());
  EXPECT_FALSE(style.window_opacity.has_value());
  EXPECT_FALSE(style.edge_style.has_value());
}

TEST(SystemCaptionDisplaySourceTest, IgnoresValuesOutsideTheirRange) {
  const FakeAppearance broken{.size = 0,
                              .opacity = std::numeric_limits<CGFloat>::quiet_NaN(),
                              .edge = kMACaptionAppearanceTextEdgeStyleUndefined};
  const CaptionPreferences style = MakeSystemCaptionDisplaySource(broken.Api())->ReadStyle();
  EXPECT_FALSE(style.font_size_scale.has_value());
  EXPECT_FALSE(style.text_opacity.has_value());
  EXPECT_FALSE(style.edge_style.has_value());
}

TEST(SystemCaptionDisplaySourceTest, TheSystemSourceReadsAStyle) {
  const CaptionPreferences style = MakeSystemCaptionDisplaySource()->ReadStyle();
  EXPECT_FALSE(style.enabled.has_value());
  EXPECT_FALSE(style.position_offset_percent.has_value());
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
