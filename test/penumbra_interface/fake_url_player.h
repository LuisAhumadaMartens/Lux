#ifndef TEST_PENUMBRA_INTERFACE_FAKE_URL_PLAYER_H_
#define TEST_PENUMBRA_INTERFACE_FAKE_URL_PLAYER_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra::test {

struct FakeUrlFaults {
  bool ready_before_description = false;
  bool presents_after_end = false;
  bool stale_ticket_after_seek = false;
  bool selects_without_feature = false;
  bool lists_break_only_at_start = false;
};

struct FakeUrlMedia {
  TimeDelta duration = TimeDelta::FromSeconds(10);
  bool live = false;
  std::vector<UrlTrack> audio_tracks;
  std::vector<UrlTrack> text_tracks;
  int32_t video_width = 640;
  int32_t video_height = 360;
  TimeDelta buffer_ahead = TimeDelta::FromSeconds(4);
  TimeDelta access_point_interval = TimeDelta::FromSeconds(2);
  std::optional<int64_t> zero_date_unix_micros;
  std::vector<UrlInterstitial> interstitials;
};

class FakeUrlPlayer;

struct FakeUrlBudget {
  size_t active = 0;
  size_t created = 0;
  FakeUrlPlayer* latest = nullptr;
};

class FakeUrlPlayer final : public UrlPlayer {
 public:
  FakeUrlPlayer(UrlPlayerConfig config, std::optional<FakeUrlMedia> media,
                UrlPlayerCapabilities capabilities, FakeUrlFaults faults,
                std::shared_ptr<PlayerCallbacks> callbacks,
                std::shared_ptr<FakeUrlBudget> budget);
  ~FakeUrlPlayer() override;
  FakeUrlPlayer(const FakeUrlPlayer&) = delete;
  FakeUrlPlayer& operator=(const FakeUrlPlayer&) = delete;

  absl::Status Seek(SeekTicket ticket, MediaTime position) override;
  absl::Status SetDisplaySettings(const DisplaySettings& display) override;
  absl::Status SetPlaybackRate(double rate) override;
  absl::Status SetPreservesPitch(bool preserves_pitch) override;
  absl::Status SetVolume(double volume) override;
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override;
  absl::Status Stop() override;
  [[nodiscard]] absl::StatusOr<UrlMediaDescription> GetMediaDescription()
      const override;
  absl::Status FastSeek(SeekTicket ticket, MediaTime position) override;
  absl::Status SetBounds(OutputBounds bounds) override;
  absl::Status SelectAudioTrack(std::string_view id) override;
  absl::Status SelectTextTrack(std::string_view id) override;
  absl::Status SetVideoCeiling(
      const std::optional<VideoCeiling>& ceiling) override;
  absl::Status SetExternalPlaybackAllowed(bool allowed) override;

  absl::Status Advance(absl::Duration elapsed);
  absl::Status ReportError(PortError error);
  absl::Status SetExternalPlaybackActive(bool active);
  absl::Status SetReportedBufferedRanges(std::vector<TimeRange> ranges);
  void StallLoading(bool stalled) { stalled_ = stalled; }
  void FailNextSeek(absl::Status status) {
    seek_failures_.push_back(std::move(status));
  }

  [[nodiscard]] const UrlPlayerConfig& Config() const { return config_; }
  [[nodiscard]] double Rate() const { return rate_; }
  [[nodiscard]] bool PreservesPitch() const { return preserves_pitch_; }
  [[nodiscard]] double Volume() const { return volume_; }
  [[nodiscard]] bool ExternalPlaybackAllowed() const {
    return external_allowed_;
  }
  [[nodiscard]] const std::optional<VideoCeiling>& Ceiling() const {
    return ceiling_;
  }
  [[nodiscard]] const std::vector<OutputBounds>& Bounds() const {
    return bounds_;
  }
  [[nodiscard]] const std::vector<DisplaySettings>& DisplayUpdates() const {
    return displays_;
  }
  [[nodiscard]] const std::vector<MediaTime>& Seeks() const { return seeks_; }
  [[nodiscard]] bool Stopped() const { return stopped_; }

 private:
  enum class Phase {
    kLoading,
    kPrerolling,
    kReady,
    kPresenting,
    kStarved,
    kEnded,
    kFailed,
  };

  absl::Status CheckRunning() const;
  absl::Status Emit(PlayerState state);
  absl::Status EmitMediaChanged();
  absl::Status BeginSeek(SeekTicket ticket, MediaTime position, bool fast);
  absl::Status CompletePreroll();
  absl::Status Load();
  absl::Status Recover();
  absl::Status Present(absl::Duration elapsed);
  absl::Status Select(std::vector<UrlTrack>* tracks, std::string_view id,
                      bool feature, bool allow_none);
  absl::Status AdvancePresentation(int64_t step);
  bool Buffer();
  [[nodiscard]] int64_t EndMicros() const;
  [[nodiscard]] SeekTicket EventTicket() const;

  UrlPlayerConfig config_;
  std::optional<FakeUrlMedia> media_;
  UrlPlayerCapabilities capabilities_;
  FakeUrlFaults faults_;
  std::shared_ptr<PlayerCallbacks> callbacks_;
  std::shared_ptr<FakeUrlBudget> budget_;
  SeekTicket ticket_;
  Phase phase_ = Phase::kLoading;
  double rate_;
  bool preserves_pitch_;
  double volume_ = 1.0;
  bool external_allowed_;
  bool external_active_ = false;
  std::optional<VideoCeiling> ceiling_;
  std::set<std::string> played_interstitials_;
  const UrlInterstitial* active_interstitial_ = nullptr;
  MediaTime interstitial_time_ = MediaTime::Unknown();
  bool described_ = false;
  bool stalled_ = false;
  bool stopped_ = false;
  bool seeked_ = false;
  int64_t position_micros_ = 0;
  bool position_known_ = false;
  int64_t buffered_start_micros_ = 0;
  int64_t buffered_end_micros_ = 0;
  std::optional<std::vector<TimeRange>> reported_buffered_ranges_;
  std::vector<UrlTrack> audio_tracks_;
  std::vector<UrlTrack> text_tracks_;
  std::vector<OutputBounds> bounds_;
  std::vector<DisplaySettings> displays_;
  std::vector<MediaTime> seeks_;
  std::vector<absl::Status> seek_failures_;
};

class FakeUrlPlayerHost {
 public:
  void SetCapabilities(UrlPlayerCapabilities capabilities) {
    capabilities_ = capabilities;
  }
  void SetFaults(FakeUrlFaults faults) { faults_ = faults; }
  void Serve(std::string url, FakeUrlMedia media) {
    media_.insert_or_assign(std::move(url), std::move(media));
  }
  [[nodiscard]] absl::StatusOr<UrlPlayerCapabilities> GetCapabilities() const;
  absl::StatusOr<std::unique_ptr<UrlPlayer>> Create(
      UrlPlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks);
  [[nodiscard]] FakeUrlPlayer* Latest() const { return budget_->latest; }
  [[nodiscard]] size_t Created() const { return budget_->created; }
  [[nodiscard]] size_t Active() const { return budget_->active; }

 private:
  UrlPlayerCapabilities capabilities_;
  FakeUrlFaults faults_;
  std::map<std::string, FakeUrlMedia, std::less<>> media_;
  std::shared_ptr<FakeUrlBudget> budget_ = std::make_shared<FakeUrlBudget>();
};

UrlPlayerCapabilities FullFakeUrlPlayerCapabilities();

}

#endif
