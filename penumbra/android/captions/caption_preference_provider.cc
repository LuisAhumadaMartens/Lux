#include "penumbra/android/caption_preference_provider.h"

#include <memory>
#include <mutex>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {

struct AndroidCaptionPreferenceProvider::State {
  std::mutex mutex;
  std::shared_ptr<CaptionPreferencesObserver> observer;
};

AndroidCaptionPreferenceProvider::AndroidCaptionPreferenceProvider(
    std::shared_ptr<CaptionSettingsSource> source)
    : state_(std::make_shared<State>()), source_(std::move(source)) {
  source_->SetChangeListener(
      [weak_state = std::weak_ptr<State>(state_),
       weak_source = std::weak_ptr<CaptionSettingsSource>(source_)] {
        const auto state = weak_state.lock();
        const auto source = weak_source.lock();
        if (!state || !source) {
          return;
        }
        std::shared_ptr<CaptionPreferencesObserver> observer;
        {
          const std::scoped_lock lock(state->mutex);
          observer = state->observer;
        }
        if (!observer) {
          return;
        }
        if (const auto settings = source->Read(); settings.ok()) {
          observer->OnCaptionPreferencesChanged(MapCaptionSettings(*settings));
        }
      });
}

AndroidCaptionPreferenceProvider::~AndroidCaptionPreferenceProvider() {
  source_->SetChangeListener(nullptr);
}

absl::StatusOr<CaptionPreferences>
AndroidCaptionPreferenceProvider::GetCaptionPreferences() const {
  const absl::StatusOr<CaptionSettings> settings = source_->Read();
  if (!settings.ok()) {
    return settings.status();
  }
  return MapCaptionSettings(*settings);
}

absl::Status AndroidCaptionPreferenceProvider::SetCaptionPreferencesObserver(
    std::shared_ptr<CaptionPreferencesObserver> observer) {
  {
    const std::scoped_lock lock(state_->mutex);
    state_->observer.swap(observer);
  }
  return absl::OkStatus();
}

}
