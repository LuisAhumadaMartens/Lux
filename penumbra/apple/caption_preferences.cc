#include "penumbra/apple/caption_preferences.h"

#include <functional>
#include <memory>
#include <mutex>
#include <utility>

#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {

CaptionPreferences MapCaptionDisplay(CaptionDisplay display) {
  CaptionPreferences result;
  if (display == CaptionDisplay::kAlwaysOn) {
    result.enabled = true;
  }
  return result;
}

namespace {

CaptionPreferences ReadPreferences(const CaptionDisplaySource& source) {
  CaptionPreferences result = source.ReadStyle();
  result.enabled = MapCaptionDisplay(source.Read()).enabled;
  return result;
}

}

struct AppleCaptionPreferences::State {
  std::mutex mutex;
  std::shared_ptr<CaptionPreferencesObserver> observer;
};

AppleCaptionPreferences::AppleCaptionPreferences(
    std::shared_ptr<CaptionDisplaySource> source)
    : state_(std::make_shared<State>()), source_(std::move(source)) {
  const std::weak_ptr<State> weak_state = state_;
  const std::weak_ptr<CaptionDisplaySource> weak_source = source_;
  source_->Observe([weak_state, weak_source] {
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
    if (observer) {
      observer->OnCaptionPreferencesChanged(ReadPreferences(*source));
    }
  });
}

AppleCaptionPreferences::~AppleCaptionPreferences() = default;

CaptionPreferences AppleCaptionPreferences::Get() const {
  return ReadPreferences(*source_);
}

void AppleCaptionPreferences::SetObserver(
    std::shared_ptr<CaptionPreferencesObserver> observer) {
  std::shared_ptr<CaptionPreferencesObserver> previous;
  {
    const std::scoped_lock lock(state_->mutex);
    previous = std::move(state_->observer);
    state_->observer = std::move(observer);
  }
}

}
