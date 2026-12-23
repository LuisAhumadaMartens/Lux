#ifndef UMBRA_ADS_UI_AD_UI_BRIDGE_H_
#define UMBRA_ADS_UI_AD_UI_BRIDGE_H_

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/provider.h"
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
  void LeaveAdMode();
  void SetPauseOnClick(bool enabled) { options_.pause_on_click = enabled; }

  [[nodiscard]] bool InAdMode() const { return in_ad_mode_; }

 private:
  void EnterAd(const ads::AdProviderEvent& event, bool started);
  void OnProgress(const ads::AdProviderEvent& event);
  void OnClick(const ads::AdProviderEvent& event);
  void ReportRefusal(std::string_view operation,
                     const ads::ProviderResult& result) const;
  [[nodiscard]] bool OffersClickThrough(std::string_view url) const;

  ads::ProviderLifecycle& provider_;
  DispatchUi dispatch_ui_;
  Options options_;
  ads::ProviderCapabilities capabilities_;
  penumbra::TimeDelta skip_offset_ = penumbra::TimeDelta::Unknown();
  std::int64_t countdown_seconds_ = 0;
  bool in_ad_mode_ = false;
  bool awaiting_first_progress_ = false;
  bool skip_available_ = false;
};

}

#endif
