#ifndef UMBRA_ADS_PLAYER_AD_BREAK_REPORT_H_
#define UMBRA_ADS_PLAYER_AD_BREAK_REPORT_H_

#include "umbra/ads/ad_manager.h"
#include "umbra/player/player.h"

namespace umbra::ads_player {

class AdBreakReport final {
 public:
  explicit AdBreakReport(player::Player& player);
  AdBreakReport(const AdBreakReport&) = delete;
  AdBreakReport& operator=(const AdBreakReport&) = delete;
  ~AdBreakReport() = default;

  void Attach(ads::AdManagerOptions& options);
  bool Publish(const ads::AdManager& manager);

 private:
  player::Player& player_;
};

}

#endif
