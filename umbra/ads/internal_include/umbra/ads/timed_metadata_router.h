#ifndef UMBRA_ADS_TIMED_METADATA_ROUTER_H_
#define UMBRA_ADS_TIMED_METADATA_ROUTER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"

namespace umbra::ads {

inline constexpr std::size_t kMaxPendingTimedMetadata = 256;
inline constexpr std::size_t kMaxRememberedEmsg = 1024;

class TimedMetadataRouter {
 public:
  using Sink = std::function<void(const TimedMetadata&)>;

  explicit TimedMetadataRouter(Sink sink);

  void Push(TimedMetadata metadata);
  void Advance(penumbra::MediaTime stream_time);
  void Seek(penumbra::MediaTime stream_time);

  [[nodiscard]] std::size_t Pending() const { return pending_.size(); }
  [[nodiscard]] std::size_t Dropped() const { return dropped_; }

 private:
  using EmsgKey = std::tuple<std::string, std::string, std::uint32_t>;

  [[nodiscard]] bool AlreadyDispatched(const TimedMetadata& metadata) const;
  void Remember(const TimedMetadata& metadata);

  Sink sink_;
  std::vector<TimedMetadata> pending_;
  std::deque<EmsgKey> dispatched_emsg_;
  std::size_t dropped_ = 0;
};

}

#endif
