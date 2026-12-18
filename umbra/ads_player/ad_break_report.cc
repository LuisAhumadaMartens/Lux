#include "umbra/ads_player/ad_break_report.h"

#include <functional>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/player/player.h"

namespace umbra::ads_player {
namespace {

constexpr double kMicrosPerSecond = 1e6;

double SecondsOf(penumbra::TimeDelta delta) {
  return static_cast<double>(delta.InMicroseconds()) / kMicrosPerSecond;
}

}

AdBreakReport::AdBreakReport(player::Player& player) : player_(player) {}

void AdBreakReport::Attach(ads::AdManagerOptions& options) {
  options.on_break_progress =
      [this, previous = std::move(options.on_break_progress)](
          const ads::AdBreak& ad_break, penumbra::TimeDelta elapsed) {
        player_.ReportClientSideAdBreak(ad_break.id, SecondsOf(elapsed));
        if (previous) {
          previous(ad_break, elapsed);
        }
      };
  options.on_break_end = [this, previous = std::move(options.on_break_end)](
                             const ads::AdBreak& ad_break) {
    player_.EndClientSideAdBreak();
    if (previous) {
      previous(ad_break);
    }
  };
}

bool AdBreakReport::Publish(const ads::AdManager& manager) {
  std::vector<player::ClientSideAdBreak> breaks;
  for (const ads::AdMarker& marker : manager.Markers()) {
    breaks.push_back(player::ClientSideAdBreak{
        .id = marker.break_id,
        .content_start =
            SecondsOf(marker.start - penumbra::MediaTime::Zero())});
  }
  return player_.SetClientSideAdBreaks(breaks);
}

}
