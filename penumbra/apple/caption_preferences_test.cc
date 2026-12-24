#include "penumbra/apple/caption_preferences.h"

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {
namespace {

class FakeCaptionDisplaySource final : public CaptionDisplaySource {
 public:
  [[nodiscard]] CaptionDisplay Read() const override { return display; }
  [[nodiscard]] CaptionPreferences ReadStyle() const override { return style; }
  void Observe(std::function<void()> callback) override {
    changed = std::move(callback);
  }

  CaptionDisplay display = CaptionDisplay::kUnknown;
  CaptionPreferences style;
  std::function<void()> changed;
};

class RecordingObserver final : public CaptionPreferencesObserver {
 public:
  void OnCaptionPreferencesChanged(
      const CaptionPreferences& preferences) override {
    received.push_back(preferences);
  }

  std::vector<CaptionPreferences> received;
};

TEST(CaptionPreferencesTest, OnlyAlwaysOnRequestsCaptions) {
  EXPECT_EQ(MapCaptionDisplay(CaptionDisplay::kAlwaysOn).enabled,
            std::optional<bool>(true));
  EXPECT_FALSE(MapCaptionDisplay(CaptionDisplay::kAutomatic).enabled);
  EXPECT_FALSE(MapCaptionDisplay(CaptionDisplay::kForcedOnly).enabled);
  EXPECT_FALSE(MapCaptionDisplay(CaptionDisplay::kUnknown).enabled);
}

TEST(CaptionPreferencesTest, ReportsTheCurrentSystemPreference) {
  const auto source = std::make_shared<FakeCaptionDisplaySource>();
  const AppleCaptionPreferences preferences(source);
  EXPECT_FALSE(preferences.Get().enabled);
  source->display = CaptionDisplay::kAlwaysOn;
  EXPECT_EQ(preferences.Get().enabled, std::optional<bool>(true));
  source->display = CaptionDisplay::kAutomatic;
  EXPECT_FALSE(preferences.Get().enabled);
}

TEST(CaptionPreferencesTest, NotifiesTheObserverWhenThePreferenceChanges) {
  const auto source = std::make_shared<FakeCaptionDisplaySource>();
  AppleCaptionPreferences preferences(source);
  const auto observer = std::make_shared<RecordingObserver>();
  preferences.SetObserver(observer);
  source->display = CaptionDisplay::kAlwaysOn;
  source->changed();
  ASSERT_EQ(observer->received.size(), 1U);
  EXPECT_EQ(observer->received[0].enabled, std::optional<bool>(true));
  source->display = CaptionDisplay::kForcedOnly;
  source->changed();
  ASSERT_EQ(observer->received.size(), 2U);
  EXPECT_FALSE(observer->received[1].enabled);
}

TEST(CaptionPreferencesTest, CombinesTheStyleWithTheDisplayType) {
  const auto source = std::make_shared<FakeCaptionDisplaySource>();
  source->style.font_size_scale = 2;
  AppleCaptionPreferences preferences(source);
  EXPECT_EQ(preferences.Get().font_size_scale, std::optional<double>(2));
  EXPECT_FALSE(preferences.Get().enabled);
  const auto observer = std::make_shared<RecordingObserver>();
  preferences.SetObserver(observer);
  source->display = CaptionDisplay::kAlwaysOn;
  source->style.font_size_scale = 1.5;
  source->changed();
  ASSERT_EQ(observer->received.size(), 1U);
  EXPECT_EQ(observer->received[0].font_size_scale, std::optional<double>(1.5));
  EXPECT_EQ(observer->received[0].enabled, std::optional<bool>(true));
}

TEST(CaptionPreferencesTest, ReplacingTheObserverStopsTheOldOne) {
  const auto source = std::make_shared<FakeCaptionDisplaySource>();
  AppleCaptionPreferences preferences(source);
  const auto first = std::make_shared<RecordingObserver>();
  const auto second = std::make_shared<RecordingObserver>();
  preferences.SetObserver(first);
  preferences.SetObserver(second);
  source->changed();
  EXPECT_TRUE(first->received.empty());
  EXPECT_EQ(second->received.size(), 1U);
  preferences.SetObserver(nullptr);
  source->changed();
  EXPECT_EQ(second->received.size(), 1U);
}

TEST(CaptionPreferencesTest, ChangesAfterDestructionAreIgnored) {
  const auto source = std::make_shared<FakeCaptionDisplaySource>();
  const auto observer = std::make_shared<RecordingObserver>();
  {
    AppleCaptionPreferences preferences(source);
    preferences.SetObserver(observer);
  }
  source->changed();
  EXPECT_TRUE(observer->received.empty());
}

}
}
