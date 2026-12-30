#ifndef UMBRA_PLAYER_URL_INTERSTITIALS_H_
#define UMBRA_PLAYER_URL_INTERSTITIALS_H_

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {

class UrlInterstitials {
 public:
  void Interrupt();
  void CancelActive();
  void Update(const penumbra::UrlMediaDescription& report);
  [[nodiscard]] std::vector<AdBreakInfo> Breaks() const;
  [[nodiscard]] std::optional<AdBreakInfo> ActiveBreak() const;
  [[nodiscard]] penumbra::MediaTime Elapsed() const { return elapsed_; }
  [[nodiscard]] bool HasBreaks() const { return !schedule_.empty(); }
  [[nodiscard]] std::optional<penumbra::MediaTime> CrossedBySeek(
      penumbra::MediaTime from, penumbra::MediaTime target,
      settings::AdsSeekPlaySkippedBreaks policy);
  [[nodiscard]] std::optional<penumbra::MediaTime> ContinueSeek(
      penumbra::MediaTime current);

 private:
  [[nodiscard]] const penumbra::UrlInterstitial* Find(
      const std::string& id) const;

  bool have_report_ = false;
  std::vector<penumbra::UrlInterstitial> schedule_;
  std::optional<std::string> active_;
  penumbra::MediaTime elapsed_ = penumbra::MediaTime::Unknown();
  std::set<std::string> played_;
  std::vector<std::string> pending_;
  penumbra::MediaTime redirected_to_ = penumbra::MediaTime::Unknown();
  std::optional<penumbra::MediaTime> resume_;
};

}

#endif
