#ifndef PENUMBRA_ANDROID_CAPTION_PREFERENCE_PROVIDER_H_
#define PENUMBRA_ANDROID_CAPTION_PREFERENCE_PROVIDER_H_

#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {

class AndroidCaptionPreferenceProvider final
    : public CaptionPreferenceProvider {
 public:
  explicit AndroidCaptionPreferenceProvider(
      std::shared_ptr<CaptionSettingsSource> source);
  AndroidCaptionPreferenceProvider(const AndroidCaptionPreferenceProvider&) =
      delete;
  AndroidCaptionPreferenceProvider& operator=(
      const AndroidCaptionPreferenceProvider&) = delete;
  ~AndroidCaptionPreferenceProvider() override;

  [[nodiscard]] absl::StatusOr<CaptionPreferences> GetCaptionPreferences()
      const override;
  absl::Status SetCaptionPreferencesObserver(
      std::shared_ptr<CaptionPreferencesObserver> observer) override;

 private:
  struct State;

  const std::shared_ptr<State> state_;
  const std::shared_ptr<CaptionSettingsSource> source_;
};

}

#endif
