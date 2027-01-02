#ifndef UMBRA_ADS_UI_AD_UI_TRANSLATOR_H_
#define UMBRA_ADS_UI_AD_UI_TRANSLATOR_H_

#include <cstdint>
#include <functional>
#include <optional>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"
#include "umbra/ui/input.h"

namespace umbra::ads_ui {

class AdUiTranslator final {
 public:
  using DispatchUi = std::function<void(ui::EngineEvent)>;

  explicit AdUiTranslator(DispatchUi dispatch_ui);

  void Translate(const ads::AdProviderEvent& event,
                 const ads::ProviderCapabilities& capabilities,
                 bool offers_click_through);
  void LeaveAdMode();

  [[nodiscard]] bool InAdMode() const { return in_ad_mode_; }

 private:
  void EnterAd(const ads::AdProviderEvent& event,
               const ads::ProviderCapabilities& capabilities, bool started,
               bool offers_click_through);
  void OnProgress(const ads::AdProviderEvent& event);

  DispatchUi dispatch_ui_;
  penumbra::TimeDelta skip_offset_ = penumbra::TimeDelta::Unknown();
  std::int64_t countdown_seconds_ = 0;
  std::optional<ui::Micros> duration_us_;
  bool in_ad_mode_ = false;
  bool awaiting_first_progress_ = false;
  bool skip_available_ = false;
};

}

#endif
