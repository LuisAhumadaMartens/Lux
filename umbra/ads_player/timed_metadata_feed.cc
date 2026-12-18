#include "umbra/ads_player/timed_metadata_feed.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"
#include "umbra/ads/timed_metadata_router.h"
#include "umbra/player/events.h"
#include "umbra/player/player.h"
#include "umbra/player/timed_metadata.h"

namespace umbra::ads_player {
namespace {

constexpr double kMicrosPerSecond = 1e6;

bool Representable(double seconds) {
  return std::isfinite(seconds) &&
         std::fabs(seconds * kMicrosPerSecond) <
             static_cast<double>(std::numeric_limits<std::int64_t>::max());
}

penumbra::MediaTime TimeOf(double seconds) {
  if (!Representable(seconds)) {
    return penumbra::MediaTime::Unknown();
  }
  return penumbra::MediaTime::FromMicroseconds(
      std::llround(seconds * kMicrosPerSecond));
}

penumbra::TimeDelta DurationOf(double seconds) {
  if (!Representable(seconds) || seconds < 0.0) {
    return penumbra::TimeDelta::Unknown();
  }
  return penumbra::TimeDelta::FromMicroseconds(
      std::llround(seconds * kMicrosPerSecond));
}

}

ads::TimedMetadata ToProviderMetadata(const player::TimedMetadata& metadata) {
  ads::TimedMetadata converted;
  converted.kind = metadata.kind == player::TimedMetadataKind::kEmsg
                       ? ads::TimedMetadataKind::kEmsg
                       : ads::TimedMetadataKind::kId3;
  converted.scheme = metadata.scheme;
  converted.value = metadata.value;
  converted.id = metadata.id;
  converted.stream_time = TimeOf(metadata.start_time);
  converted.duration = DurationOf(metadata.duration);
  converted.payload = metadata.payload;
  return converted;
}

TimedMetadataFeed::TimedMetadataFeed(player::Player& player,
                                     ads::TimedMetadataRouter& router)
    : router_(router),
      metadata_(player.AddTimedMetadataListener(
          [this](const player::TimedMetadata& metadata) {
            Deliver(metadata);
          })),
      seeking_(player.AddEventListener<player::SeekingEvent>(
          [this](const player::SeekingEvent&) { Restart(); })),
      load_start_(player.AddEventListener<player::LoadStartEvent>(
          [this](const player::LoadStartEvent&) { Restart(); })) {}

TimedMetadataFeed::~TimedMetadataFeed() = default;

void TimedMetadataFeed::Deliver(const player::TimedMetadata& metadata) {
  ads::TimedMetadata converted = ToProviderMetadata(metadata);
  const penumbra::MediaTime due = converted.stream_time.is_finite()
                                      ? converted.stream_time
                                      : penumbra::MediaTime::Zero();
  router_.Push(std::move(converted));
  router_.Advance(due);
}

void TimedMetadataFeed::Restart() {
  router_.Seek(penumbra::MediaTime::Unknown());
}

}
