#ifndef UMBRA_ADS_UI_AD_UI_BRIDGE_H_
#define UMBRA_ADS_UI_AD_UI_BRIDGE_H_

#include <functional>
#include <string>
#include <string_view>

#include "umbra/ads/provider.h"
#include "umbra/ads_ui/ad_ui_translator.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"

namespace umbra::ads_ui {

class AdUiBridge final {
 public:
  using DispatchUi = std::function<void(ui::EngineEvent)>;

  struct Options {
    bool pause_on_click = true;
    std::function<void(const std::string& url)> open_click_through;
    std::function<void(std::string_view operation, const ads::ProviderResult&)>
        on_refused;
  };

  AdUiBridge(ads::ProviderLifecycle& provider, DispatchUi dispatch_ui,
             Options options);
  AdUiBridge(const AdUiBridge&) = delete;
  AdUiBridge& operator=(const AdUiBridge&) = delete;
  ~AdUiBridge() = default;

  void OnProviderEvent(const ads::AdProviderEvent& event);
  [[nodiscard]] bool OnHostEffect(const ui::Effect& effect);
  void LeaveAdMode() { translator_.LeaveAdMode(); }
  void SetPauseOnClick(bool enabled) { options_.pause_on_click = enabled; }

  [[nodiscard]] bool InAdMode() const { return translator_.InAdMode(); }

 private:
  void OnClick(const ads::AdProviderEvent& event);
  void ReportRefusal(std::string_view operation,
                     const ads::ProviderResult& result) const;
  [[nodiscard]] bool OffersClickThrough(std::string_view url) const;

  ads::ProviderLifecycle& provider_;
  Options options_;
  ads::ProviderCapabilities capabilities_;
  AdUiTranslator translator_;
};

}

#endif
