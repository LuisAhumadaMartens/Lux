#ifndef UMBRA_ADS_UI_AD_UI_TRANSLATOR_H_
#define UMBRA_ADS_UI_AD_UI_TRANSLATOR_H_

#include <cstdint>
#include <functional>
#include <string>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"
#include "umbra/ui/input.h"

namespace umbra::ads_ui {

class AdUiTranslator final {
 public:
  using DispatchUi = std::function<void(ui::EngineEvent)>;
  using OffersClickThrough = std::function<bool(const std::string& url)>;

  explicit AdUiTranslator(DispatchUi dispatch_ui,
                          OffersClickThrough offers_click_through = {});

  void Translate(const ads::AdProviderEvent& event,
                 const ads::ProviderCapabilities& capabilities);
  void LeaveAdMode();

  [[nodiscard]] bool InAdMode() const { return in_ad_mode_; }

 private:
  void EnterAd(const ads::AdProviderEvent& event,
               const ads::ProviderCapabilities& capabilities, bool started);
  void OnProgress(const ads::AdProviderEvent& event);

  DispatchUi dispatch_ui_;
  OffersClickThrough offers_click_through_;
  penumbra::TimeDelta skip_offset_ = penumbra::TimeDelta::Unknown();
  std::int64_t countdown_seconds_ = 0;
  bool in_ad_mode_ = false;
  bool awaiting_first_progress_ = false;
  bool skip_available_ = false;
};

}

#endif
