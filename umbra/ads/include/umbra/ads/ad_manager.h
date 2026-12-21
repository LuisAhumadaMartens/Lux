#ifndef UMBRA_ADS_AD_MANAGER_H_
#define UMBRA_ADS_AD_MANAGER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/base/error_catalogue.h"

namespace umbra::ads {

enum class OffsetKind { kStart, kEnd, kAbsolute, kPercentage };

struct AdOffset {
  OffsetKind kind = OffsetKind::kStart;
  double value = 0.0;
};

struct Ad {
  std::string id;
  penumbra::TimeDelta duration = penumbra::TimeDelta::Unknown();
  bool skippable = false;
  penumbra::TimeDelta skip_offset = penumbra::TimeDelta::Unknown();
  bool played = false;
  std::string click_through_url;
};

struct AdPod {
  std::vector<Ad> ads;
  std::size_t position = 0;
  std::size_t size = 0;
};

enum class AdSourceKind { kInlineVast, kAdTagUri };

struct AdSource {
  AdSourceKind kind = AdSourceKind::kInlineVast;
  std::string uri;
  std::string template_type;
  bool allow_multiple_ads = false;
  bool follow_redirects = true;
};

struct AdBreakTrackingEvent {
  std::string event;
  std::string uri;
};

enum class TimelineOccupies { kPoint, kRange };
enum class TimelineStyle { kHighlight, kPrimary };

struct AdBreak {
  std::string id;
  AdOffset offset;
  std::optional<penumbra::TimeDelta> scheduled_duration;
  AdPod pod;
  std::vector<AdSource> sources;
  std::vector<AdBreakTrackingEvent> tracking_events;
  bool restrict_skip = false;
  bool restrict_jump = false;
  TimelineOccupies timeline_occupies = TimelineOccupies::kPoint;
  TimelineStyle timeline_style = TimelineStyle::kHighlight;
  bool played = false;
};

enum class SeekPolicy { kLast, kAll, kNone };
enum class ProviderStage { kPrepare, kStart, kAdvance, kTimeout };

enum class RestrictionKind { kSeekDuringAd, kRateDuringAd };

struct AdRestrictionEvent {
  RestrictionKind kind = RestrictionKind::kSeekDuringAd;
  std::string break_id;
  std::string ad_id;
};

struct SeekOutcome {
  bool accepted = true;
  std::vector<std::string> queued_break_ids;
};

struct AdMarker {
  std::string break_id;
  penumbra::MediaTime start = penumbra::MediaTime::Unknown();
  penumbra::TimeDelta duration = penumbra::TimeDelta::Unknown();
  TimelineOccupies occupies = TimelineOccupies::kPoint;
  TimelineStyle style = TimelineStyle::kHighlight;
  bool played = false;
};

struct ContentSnapshot {
  penumbra::MediaTime position = penumbra::MediaTime::Unknown();
  std::vector<std::string> selected_tracks;
};

struct AdErrorEvent {
  std::string break_id;
  std::string ad_id;
  umbra::base::ErrorCode code = umbra::base::ErrorCode::kAdsUnavailable;
  ProviderStage stage = ProviderStage::kPrepare;
  std::string provider_code;
  std::string message;
};

struct ProviderResult {
  bool ok = true;
  std::string provider_code;
  std::string message;
};

struct ProviderProgress {
  bool ok = true;
  bool complete = false;
  std::string provider_code;
  std::string message;
};

struct ProviderMediaProgress {
  ProviderProgress progress;
  penumbra::TimeDelta media_time = penumbra::TimeDelta::Unknown();
  bool paused = false;
  bool resumed = false;
};

struct ScheduleResult {
  bool ok = true;
  std::string message;
};

class ContentController {
 public:
  virtual ~ContentController() = default;
  virtual void BeginContent() = 0;
  [[nodiscard]] virtual ContentSnapshot Snapshot() const = 0;
  virtual void PauseContent() = 0;
  virtual void SeekContent(penumbra::MediaTime position) = 0;
  virtual void ResumeContent(const ContentSnapshot& snapshot) = 0;
  virtual void DispatchEnded() = 0;
};

class AdProvider {
 public:
  virtual ~AdProvider() = default;
  virtual ProviderResult Prepare(const AdBreak& ad_break) = 0;
  virtual ProviderResult Start(const Ad& ad) = 0;
  virtual ProviderProgress Advance(penumbra::MediaTime now) = 0;
  virtual ProviderResult StartScheduledAd(const AdBreak& ad_break,
                                          std::size_t pod_index);
  virtual std::optional<ProviderMediaProgress> AdvanceMedia(
      penumbra::MediaTime now);
};

struct AdManagerOptions {
  SeekPolicy seek_policy = SeekPolicy::kLast;
  bool replay_played_breaks = false;
  penumbra::TimeDelta provider_timeout = penumbra::TimeDelta::FromSeconds(30);
  penumbra::TimeDelta prefetch_lead =
      penumbra::TimeDelta::FromMilliseconds(5000);
  std::function<void(const AdBreak&)> on_prefetch;
  std::function<void(const AdRestrictionEvent&)> on_restriction;
  std::function<void(std::string_view, std::string_view, const AdBreak&)>
      on_tracking_event;
  std::function<void(const AdBreak&, penumbra::TimeDelta)> on_break_progress;
  std::function<void(const AdBreak&)> on_break_end;
};

class AdManager {
 public:
  AdManager(AdManagerOptions options, ContentController& content,
            AdProvider& provider,
            std::function<void(const AdErrorEvent&)> on_ad_error);
  ~AdManager();
  AdManager(const AdManager&) = delete;
  AdManager& operator=(const AdManager&) = delete;

  [[nodiscard]] ScheduleResult SetBreaks(std::vector<AdBreak> breaks,
                                         penumbra::TimeDelta content_duration);
  void StartContent(penumbra::MediaTime now);
  void OnContentTime(penumbra::MediaTime previous, penumbra::MediaTime current,
                     penumbra::MediaTime now);
  SeekOutcome Seek(penumbra::MediaTime previous, penumbra::MediaTime target,
                   penumbra::MediaTime now);
  [[nodiscard]] bool AllowRate(double rate);
  void ContentEnded(penumbra::MediaTime now);
  void Tick(penumbra::MediaTime now);

  [[nodiscard]] bool InAdBreak() const;
  [[nodiscard]] bool EndedPending() const;
  [[nodiscard]] std::vector<penumbra::MediaTime> CuePoints() const;
  [[nodiscard]] std::vector<AdMarker> Markers() const;

 private:
  struct ScheduledBreak {
    AdBreak ad_break;
    penumbra::MediaTime time = penumbra::MediaTime::Unknown();
  };

  bool BeginBreak(std::size_t index, penumbra::MediaTime now);
  bool StartCurrentAd(const AdBreak& ad_break, penumbra::MediaTime now);
  bool ExpireIfTimedOut(penumbra::MediaTime now);
  void FinishBreak();
  void FailBreak(ProviderStage stage, const ProviderResult& status);
  void FinishAd(penumbra::MediaTime now);
  void PlayQueued(penumbra::MediaTime now);
  void PrefetchDue(penumbra::MediaTime position);
  void DispatchTracking(std::string_view event, const AdBreak& ad_break) const;
  std::vector<std::string> QueueCrossed(penumbra::MediaTime previous,
                                        penumbra::MediaTime target);
  [[nodiscard]] bool ActiveBreakRestrictsSkip() const;
  void ReportRestriction(RestrictionKind kind) const;
  void ReportProgress(
      penumbra::MediaTime now,
      std::optional<penumbra::TimeDelta> media_elapsed = std::nullopt) const;
  [[nodiscard]] bool IsPlayed(const ScheduledBreak& scheduled) const;

  AdManagerOptions options_;
  ContentController& content_;
  AdProvider& provider_;
  std::function<void(const AdErrorEvent&)> on_ad_error_;
  std::vector<ScheduledBreak> breaks_;
  std::vector<std::size_t> queued_;
  std::optional<std::size_t> active_break_;
  std::size_t active_ad_ = 0;
  std::optional<ContentSnapshot> snapshot_;
  penumbra::MediaTime watchdog_since_ = penumbra::MediaTime::Unknown();
  penumbra::TimeDelta creative_time_ = penumbra::TimeDelta::Zero();
  penumbra::TimeDelta completed_ads_time_ = penumbra::TimeDelta::Zero();
  bool ad_paused_ = false;
  bool provider_ready_ = false;
  penumbra::MediaTime break_started_ = penumbra::MediaTime::Unknown();
  penumbra::MediaTime last_now_ = penumbra::MediaTime::Zero();
  penumbra::TimeDelta content_duration_ = penumbra::TimeDelta::Unknown();
  bool content_started_ = false;
  bool content_start_pending_ = false;
  bool content_ended_ = false;
  bool post_rolls_queued_ = false;
  bool ended_pending_ = false;
  std::vector<bool> prefetched_;
};

[[nodiscard]] std::optional<penumbra::MediaTime> ResolveOffset(
    const AdOffset& offset, penumbra::TimeDelta content_duration);

}

#endif
