#ifndef UMBRA_MANIFEST_HLS_DELIVERY_H_
#define UMBRA_MANIFEST_HLS_DELIVERY_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"

namespace umbra::manifest {

struct HlsDeliveryOptions {
  bool blocking_reload = true;
  bool delta_updates = true;
  double blocking_reload_timeout_factor = 4.0;
};

struct HlsPlaylistSummary {
  std::int64_t media_sequence = 0;
  std::int64_t segment_count = 0;
  std::int64_t skipped_segments = 0;
  std::int64_t trailing_parts = 0;
  bool has_skip = false;
  bool ended = false;
  bool can_block_reload = false;
  bool can_skip_date_ranges = false;
  std::optional<absl::Duration> can_skip_until;
  std::optional<absl::Duration> target_duration;
  std::optional<absl::Duration> part_target;

  [[nodiscard]] std::int64_t NextSequence() const;
};

[[nodiscard]] absl::StatusOr<HlsPlaylistSummary> SummarizeHlsPlaylist(
    std::string_view text);

[[nodiscard]] std::string StripHlsDeliveryDirectives(std::string_view uri);

struct HlsDeliveryDirectives {
  std::optional<std::int64_t> msn;
  std::optional<std::int64_t> part;
  enum class Skip { kNone, kYes, kV2 };
  Skip skip = Skip::kNone;
};

[[nodiscard]] std::string AddHlsDeliveryDirectives(
    std::string_view uri, const HlsDeliveryDirectives& directives);

enum class HlsDeltaMergeOutcome { kMerged, kNeedsFullReload };

struct HlsDeltaMerge {
  HlsDeltaMergeOutcome outcome = HlsDeltaMergeOutcome::kNeedsFullReload;
  std::string text;
};

[[nodiscard]] absl::StatusOr<HlsDeltaMerge> MergeHlsDeltaPlaylist(
    std::string_view held, std::string_view delta);

struct HlsReloadRequest {
  std::string uri;
  bool blocking = false;
  bool delta = false;
  std::optional<absl::Duration> timeout;
};

enum class HlsReloadFailureAction {
  kNone,
  kResync,
  kRetryWithBackoff,
};

struct HlsReloadFailure {
  HlsReloadFailureAction action = HlsReloadFailureAction::kNone;
  absl::Duration delay = absl::ZeroDuration();
};

enum class HlsPlaylistKind { kFull, kDeltaMerged, kReloadInFull };

struct HlsDeliveredPlaylist {
  HlsPlaylistKind kind = HlsPlaylistKind::kFull;
  std::string text;
  bool progressed = false;
};

class HlsDeliveryState {
 public:
  explicit HlsDeliveryState(HlsDeliveryOptions options = {});

  [[nodiscard]] HlsReloadRequest NextRequest(std::string_view playlist_uri,
                                             base::TimeTicks now,
                                             bool allow_blocking = true);

  [[nodiscard]] absl::StatusOr<HlsDeliveredPlaylist> OnPlaylist(
      std::string text, base::TimeTicks received_at);

  [[nodiscard]] HlsReloadFailure OnHttpFailure(int http_status);

  [[nodiscard]] HlsReloadFailure OnBlockingTimeout();
  void ForceFullReload();
  void OnTransportFailure();

  void SeedFromRenditionReport(std::int64_t last_msn,
                               std::optional<std::int64_t> last_part);

  [[nodiscard]] bool BlockingAdvertised() const;

 private:
  HlsDeliveryOptions options_;
  std::string held_;
  std::optional<HlsPlaylistSummary> summary_;
  base::TimeTicks held_at_;
  bool last_request_delta_ = false;
  bool last_request_blocking_ = false;
  bool force_full_ = false;
  struct Seed {
    std::int64_t msn = 0;
    std::optional<std::int64_t> part;
  };
  std::optional<Seed> seed_;
  std::int64_t consecutive_unavailable_ = 0;
};

}

#endif
