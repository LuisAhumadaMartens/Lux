#include "umbra/ads_ui/ad_ui_bridge.h"

#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "umbra/ads/ad_manager.h"
#include "umbra/ads/click_through.h"
#include "umbra/ads/provider.h"
#include "umbra/ui/effect.h"

namespace umbra::ads_ui {

AdUiBridge::AdUiBridge(ads::ProviderLifecycle& provider, DispatchUi dispatch_ui,
                       Options options)
    : provider_(provider),
      options_(std::move(options)),
      capabilities_(provider.Capabilities()),
      translator_(std::move(dispatch_ui), [this](const std::string& url) {
        return OffersClickThrough(url);
      }) {}

void AdUiBridge::OnProviderEvent(const ads::AdProviderEvent& event) {
  if (event.type == ads::AdProviderEvent::Type::kAdClick) {
    OnClick(event);
    return;
  }
  translator_.Translate(event, capabilities_);
}

bool AdUiBridge::OnHostEffect(const ui::Effect& effect) {
  if (std::holds_alternative<ui::SkipAdRequested>(effect)) {
    ReportRefusal("skip", provider_.SkipAd());
    return true;
  }
  if (std::holds_alternative<ui::AdClickThroughRequested>(effect)) {
    ReportRefusal("click", provider_.ClickAd());
    return true;
  }
  if (std::holds_alternative<ui::AdPauseRequested>(effect)) {
    ReportRefusal("pause", provider_.PauseAd());
    return true;
  }
  if (std::holds_alternative<ui::AdResumeRequested>(effect)) {
    ReportRefusal("resume", provider_.ResumeAd());
    return true;
  }
  return false;
}

void AdUiBridge::OnClick(const ads::AdProviderEvent& event) {
  if (!translator_.InAdMode() || !OffersClickThrough(event.click_through_url)) {
    return;
  }
  options_.open_click_through(event.click_through_url);
  if (options_.pause_on_click) {
    ReportRefusal("pause", provider_.PauseAd());
  }
}

void AdUiBridge::ReportRefusal(std::string_view operation,
                               const ads::ProviderResult& result) const {
  if (!result.ok && options_.on_refused) {
    options_.on_refused(operation, result);
  }
}

bool AdUiBridge::OffersClickThrough(std::string_view url) const {
  return !capabilities_.renders_own_ui && options_.open_click_through &&
         ads::IsOpenableClickThrough(url);
}

}
