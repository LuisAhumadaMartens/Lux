#ifndef UMBRA_PLAYER_HLS_TEXT_REFRESHER_H_
#define UMBRA_PLAYER_HLS_TEXT_REFRESHER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "umbra/base/task_runner.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/pipeline/adaptive_source.h"
#include "umbra/player/source_router.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player::internal {

struct HlsTextRefresherConfig {
  std::string playlist_url;
  std::shared_ptr<TextTrack> track;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  TextTrackUrlLoader load;
  std::size_t max_payload_bytes = 0;
  std::function<pipeline::HlsTextPlacement(const manifest::Segment&)> place;
  std::function<bool()> live;
  std::function<void(const std::string&, TextSegmentTiming)> deliver;
};

class HlsTextRefresher final
    : public std::enable_shared_from_this<HlsTextRefresher> {
 public:
  explicit HlsTextRefresher(HlsTextRefresherConfig config);
  ~HlsTextRefresher() = default;
  HlsTextRefresher(const HlsTextRefresher&) = delete;
  HlsTextRefresher& operator=(const HlsTextRefresher&) = delete;

  void Start(const std::optional<std::string>& directed_url);
  void Stop();
  void SetMediaLoading(bool enabled);

 private:
  struct Fetched {
    manifest::Segment segment;
    std::string payload;
  };

  void Reload(const std::optional<std::string>& directed_url);
  void OnPlaylist(bool directed, const absl::StatusOr<std::string>& payload);
  void OnReloadFailed();
  bool ApplyPlaylist(const manifest::Presentation& playlist);
  bool SlideWindow();
  void UpdateTargetDuration(const manifest::Presentation& playlist);
  void RequestSegments();
  void OnSegment(const manifest::Segment& segment, std::uint64_t sequence_epoch,
                 absl::StatusOr<std::string> payload);
  [[nodiscard]] bool Deliver(const Fetched& fetched) const;
  void DeliverWaiting();
  void ScheduleReload(absl::Duration delay);
  void ScheduleRetry();
  void WaitForTrack();
  void Wake();

  HlsTextRefresherConfig config_;
  std::vector<manifest::Segment> window_;
  std::set<std::int64_t> requested_;
  std::map<std::int64_t, Fetched> waiting_;
  std::optional<std::int64_t> last_sequence_;
  std::size_t next_segment_ = 0;
  std::uint64_t sequence_epoch_ = 0;
  absl::Duration target_duration_ = absl::Seconds(2);
  int failures_ = 0;
  bool dynamic_ = false;
  bool segment_in_flight_ = false;
  bool retry_armed_ = false;
  bool placement_pending_ = false;
  bool dormant_ = false;
  bool stopped_ = false;
  bool media_loading_ = true;
};

}

#endif
