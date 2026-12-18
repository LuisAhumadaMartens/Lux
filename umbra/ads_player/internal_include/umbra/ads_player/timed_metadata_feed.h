#ifndef UMBRA_ADS_PLAYER_TIMED_METADATA_FEED_H_
#define UMBRA_ADS_PLAYER_TIMED_METADATA_FEED_H_

#include "umbra/ads/provider.h"
#include "umbra/ads/timed_metadata_router.h"
#include "umbra/player/events.h"
#include "umbra/player/player.h"
#include "umbra/player/timed_metadata.h"

namespace umbra::ads_player {

[[nodiscard]] ads::TimedMetadata ToProviderMetadata(
    const player::TimedMetadata& metadata);

class TimedMetadataFeed final {
 public:
  TimedMetadataFeed(player::Player& player, ads::TimedMetadataRouter& router);
  TimedMetadataFeed(const TimedMetadataFeed&) = delete;
  TimedMetadataFeed& operator=(const TimedMetadataFeed&) = delete;
  ~TimedMetadataFeed();

 private:
  void Deliver(const player::TimedMetadata& metadata);
  void Restart();

  ads::TimedMetadataRouter& router_;
  player::Subscription metadata_;
  player::Subscription seeking_;
  player::Subscription load_start_;
};

}

#endif
