#ifndef PENUMBRA_APPLE_CAPTION_PREFERENCES_H_
#define PENUMBRA_APPLE_CAPTION_PREFERENCES_H_

#include <functional>
#include <memory>

#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {

enum class CaptionDisplay { kForcedOnly, kAutomatic, kAlwaysOn, kUnknown };

class CaptionDisplaySource {
 public:
  virtual ~CaptionDisplaySource() = default;
  [[nodiscard]] virtual CaptionDisplay Read() const = 0;
  [[nodiscard]] virtual CaptionPreferences ReadStyle() const { return {}; }
  virtual void Observe(std::function<void()> changed) = 0;
};

[[nodiscard]] CaptionPreferences MapCaptionDisplay(CaptionDisplay display);

class AppleCaptionPreferences final {
 public:
  explicit AppleCaptionPreferences(
      std::shared_ptr<CaptionDisplaySource> source);
  ~AppleCaptionPreferences();
  AppleCaptionPreferences(const AppleCaptionPreferences&) = delete;
  AppleCaptionPreferences& operator=(const AppleCaptionPreferences&) = delete;

  [[nodiscard]] CaptionPreferences Get() const;
  void SetObserver(std::shared_ptr<CaptionPreferencesObserver> observer);

 private:
  struct State;
  std::shared_ptr<State> state_;
  std::shared_ptr<CaptionDisplaySource> source_;
};

[[nodiscard]] std::shared_ptr<CaptionDisplaySource>
MakeSystemCaptionDisplaySource();

}

#endif
