#include "penumbra/android/caption_preference_provider.h"

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {
namespace {

class FakeSource final : public CaptionSettingsSource {
 public:
  [[nodiscard]] absl::StatusOr<CaptionSettings> Read() const override {
    return settings;
  }
  void SetChangeListener(std::function<void()> next) override {
    listener = std::move(next);
  }
  void Notify() const {
    if (listener) {
      listener();
    }
  }

  absl::StatusOr<CaptionSettings> settings = CaptionSettings{};
  std::function<void()> listener;
};

class Recorder final : public CaptionPreferencesObserver {
 public:
  void OnCaptionPreferencesChanged(
      const CaptionPreferences& preferences) override {
    received.push_back(preferences);
  }

  std::vector<CaptionPreferences> received;
};

CaptionSettings Enabled(float font_scale) {
  CaptionSettings settings;
  settings.enabled = true;
  settings.font_scale = font_scale;
  return settings;
}

TEST(AndroidCaptionPreferenceProviderTest, ReadsTheCurrentSettingsEachTime) {
  const auto source = std::make_shared<FakeSource>();
  const AndroidCaptionPreferenceProvider provider(source);
  auto preferences = provider.GetCaptionPreferences();
  ASSERT_TRUE(preferences.ok());
  EXPECT_FALSE(preferences->enabled.has_value());

  source->settings = Enabled(2.0F);
  preferences = provider.GetCaptionPreferences();
  ASSERT_TRUE(preferences.ok());
  EXPECT_EQ(preferences->enabled, true);
  EXPECT_EQ(preferences->font_size_scale, 2.0);
}

TEST(AndroidCaptionPreferenceProviderTest, ReportsAReadFailure) {
  const auto source = std::make_shared<FakeSource>();
  source->settings = absl::UnavailableError("gone");
  const AndroidCaptionPreferenceProvider provider(source);
  EXPECT_EQ(provider.GetCaptionPreferences().status().code(),
            absl::StatusCode::kUnavailable);
}

TEST(AndroidCaptionPreferenceProviderTest, NotifiesTheObserverWithASnapshot) {
  const auto source = std::make_shared<FakeSource>();
  AndroidCaptionPreferenceProvider provider(source);
  const auto observer = std::make_shared<Recorder>();
  ASSERT_TRUE(provider.SetCaptionPreferencesObserver(observer).ok());

  source->settings = Enabled(1.5F);
  source->Notify();

  ASSERT_EQ(observer->received.size(), 1U);
  EXPECT_EQ(observer->received.front().enabled, true);
  EXPECT_EQ(observer->received.front().font_size_scale, 1.5);
}

TEST(AndroidCaptionPreferenceProviderTest, SkipsANotificationItCannotRead) {
  const auto source = std::make_shared<FakeSource>();
  AndroidCaptionPreferenceProvider provider(source);
  const auto observer = std::make_shared<Recorder>();
  ASSERT_TRUE(provider.SetCaptionPreferencesObserver(observer).ok());

  source->settings = absl::UnavailableError("gone");
  source->Notify();

  EXPECT_TRUE(observer->received.empty());
}

TEST(AndroidCaptionPreferenceProviderTest, ReplacesAndRemovesTheObserver) {
  const auto source = std::make_shared<FakeSource>();
  AndroidCaptionPreferenceProvider provider(source);
  const auto first = std::make_shared<Recorder>();
  const auto second = std::make_shared<Recorder>();
  ASSERT_TRUE(provider.SetCaptionPreferencesObserver(first).ok());
  ASSERT_TRUE(provider.SetCaptionPreferencesObserver(second).ok());
  source->Notify();
  EXPECT_TRUE(first->received.empty());
  EXPECT_EQ(second->received.size(), 1U);

  ASSERT_TRUE(provider.SetCaptionPreferencesObserver(nullptr).ok());
  source->Notify();
  EXPECT_EQ(second->received.size(), 1U);
  EXPECT_EQ(second.use_count(), 1);
}

TEST(AndroidCaptionPreferenceProviderTest, StopsListeningWhenDestroyed) {
  const auto source = std::make_shared<FakeSource>();
  const auto observer = std::make_shared<Recorder>();
  std::function<void()> late;
  {
    AndroidCaptionPreferenceProvider provider(source);
    ASSERT_TRUE(provider.SetCaptionPreferencesObserver(observer).ok());
    late = source->listener;
    ASSERT_TRUE(late);
  }
  EXPECT_FALSE(source->listener);
  late();
  EXPECT_TRUE(observer->received.empty());
}

}
}
