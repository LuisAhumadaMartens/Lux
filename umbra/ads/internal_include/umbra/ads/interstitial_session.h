#ifndef UMBRA_ADS_INTERSTITIAL_SESSION_H_
#define UMBRA_ADS_INTERSTITIAL_SESSION_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/interstitial_asset_list.h"
#include "umbra/ads/interstitial_schedule.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/settings/store.h"

namespace umbra::ads {

enum class InterstitialStrategy : std::uint8_t { kInPlace, kSecondPipeline };

[[nodiscard]] InterstitialStrategy ResolveInterstitialStrategy(
    const settings::Store& settings, bool concurrent_decoders);

struct TrackLanguages {
  std::string audio;
  std::string text;

  friend bool operator==(const TrackLanguages&,
                         const TrackLanguages&) = default;
};

enum class InterstitialEventType : std::uint8_t {
  kAssetListRequested,
  kBreakStarted,
  kAssetStarted,
  kAssetPreload,
  kAssetEnded,
  kAssetFailed,
  kSkipShown,
  kSkipHidden,
  kSkipped,
  kBreakEnded,
  kBreakCancelled,
};

struct InterstitialEvent {
  InterstitialEventType type = InterstitialEventType::kBreakStarted;
  std::string break_id;
  std::size_t asset_index = 0;
  std::size_t asset_count = 0;
  std::string uri;
  penumbra::TimeDelta asset_start = penumbra::TimeDelta::Zero();
  penumbra::TimeDelta asset_duration = penumbra::TimeDelta::Unknown();
  penumbra::MediaTime resume_at = penumbra::MediaTime::Unknown();
  std::optional<std::string> skip_label_id;
  TrackLanguages languages;
  std::string message;

  friend bool operator==(const InterstitialEvent&,
                         const InterstitialEvent&) = default;
};

struct InterstitialSessionOptions {
  std::string primary_id;
  penumbra::TimeDelta asset_list_timeout =
      penumbra::TimeDelta::FromMilliseconds(5000);
  penumbra::TimeDelta join_offset = penumbra::TimeDelta::Zero();
  TrackLanguages languages;
  std::string mpd_url;
  std::uint32_t execution_count = 0;
};

[[nodiscard]] InterstitialSessionOptions InterstitialSessionOptionsFrom(
    const settings::Store& settings);

enum class InterstitialSessionState : std::uint8_t {
  kIdle,
  kResolving,
  kPlaying,
  kEnded,
};

class InterstitialSession {
 public:
  InterstitialSession(ScheduledInterstitial entry,
                      InterstitialSessionOptions options);

  [[nodiscard]] std::vector<InterstitialEvent> Start(penumbra::MediaTime now);
  [[nodiscard]] std::vector<InterstitialEvent> AssetListLoaded(
      const absl::StatusOr<InterstitialAssetList>& list);
  [[nodiscard]] std::vector<InterstitialEvent> Tick(penumbra::MediaTime now);
  [[nodiscard]] std::vector<InterstitialEvent> Progress(
      penumbra::TimeDelta asset_position);
  [[nodiscard]] std::vector<InterstitialEvent> AssetEnded();
  [[nodiscard]] std::vector<InterstitialEvent> AssetFailed(
      const std::string& message);
  [[nodiscard]] std::vector<InterstitialEvent> Skip();
  void SelectLanguages(TrackLanguages languages);

  [[nodiscard]] InterstitialSessionState State() const { return state_; }
  [[nodiscard]] bool SkipVisible() const { return skip_visible_; }
  [[nodiscard]] penumbra::TimeDelta BreakElapsed() const;
  [[nodiscard]] const TrackLanguages& Languages() const { return languages_; }
  [[nodiscard]] const ScheduledInterstitial& Entry() const { return entry_; }

 private:
  [[nodiscard]] InterstitialEvent Event(InterstitialEventType type) const;
  [[nodiscard]] std::string AssetRequestUri(const std::string& uri) const;
  void BeginAssets(std::vector<InterstitialEvent>& events);
  void StartAsset(std::size_t index, penumbra::TimeDelta start,
                  std::vector<InterstitialEvent>& events);
  void NextAsset(std::vector<InterstitialEvent>& events);
  void UpdateSkip(std::vector<InterstitialEvent>& events);
  void Finish(InterstitialEventType type, penumbra::MediaTime resume_at,
              const std::string& message,
              std::vector<InterstitialEvent>& events);
  [[nodiscard]] bool PlayoutLimitReached() const;
  [[nodiscard]] bool IsAlternativeMpd() const;
  [[nodiscard]] const manifest::DashAlternativeMpdReplace* AlternativeMpd()
      const;
  [[nodiscard]] bool IsAssetList() const;
  [[nodiscard]] std::optional<penumbra::TimeDelta> PlayoutLimit() const;
  [[nodiscard]] penumbra::TimeDelta ExecutionDelta() const;
  [[nodiscard]] std::string AlternativeMpdRequestUri() const;

  ScheduledInterstitial entry_;
  InterstitialSessionOptions options_;
  TrackLanguages languages_;
  InterstitialSessionState state_ = InterstitialSessionState::kIdle;
  std::vector<InterstitialAsset> assets_;
  InterstitialSkipControl skip_control_;
  std::size_t asset_index_ = 0;
  penumbra::TimeDelta asset_start_ = penumbra::TimeDelta::Zero();
  penumbra::TimeDelta asset_position_ = penumbra::TimeDelta::Zero();
  penumbra::TimeDelta completed_ = penumbra::TimeDelta::Zero();
  penumbra::MediaTime list_requested_at_ = penumbra::MediaTime::Unknown();
  bool skip_visible_ = false;
};

[[nodiscard]] InterstitialAssetList InterstitialAssetListFromDashList(
    const manifest::DashListMpd& list);

[[nodiscard]] std::optional<ScheduledInterstitial> InterstitialForSeek(
    const InterstitialSchedule& schedule, penumbra::MediaTime target);

}

#endif
