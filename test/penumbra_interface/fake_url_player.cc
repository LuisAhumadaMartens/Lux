#include "fake_url_player.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra::test {

FakeUrlPlayer::FakeUrlPlayer(UrlPlayerConfig config,
                             std::optional<FakeUrlMedia> media,
                             UrlPlayerCapabilities capabilities,
                             FakeUrlFaults faults,
                             std::shared_ptr<PlayerCallbacks> callbacks,
                             std::shared_ptr<FakeUrlBudget> budget)
    : config_(std::move(config)),
      media_(std::move(media)),
      capabilities_(capabilities),
      faults_(faults),
      callbacks_(std::move(callbacks)),
      budget_(std::move(budget)),
      ticket_(config_.initial_ticket),
      rate_(config_.playback_rate),
      preserves_pitch_(config_.preserves_pitch),
      external_allowed_(config_.allow_external_playback),
      ceiling_(config_.video_ceiling) {
  ++budget_->active;
  ++budget_->created;
  budget_->latest = this;
  if (config_.start_position.is_finite()) {
    position_micros_ = config_.start_position.InMicroseconds();
    position_known_ = true;
  }
  if (media_.has_value()) {
    audio_tracks_ = media_->audio_tracks;
    text_tracks_ = media_->text_tracks;
    std::ranges::stable_sort(media_->interstitials, {},
                             &UrlInterstitial::start);
  }
}

FakeUrlPlayer::~FakeUrlPlayer() {
  --budget_->active;
  if (budget_->latest == this) {
    budget_->latest = nullptr;
  }
}

absl::Status FakeUrlPlayer::CheckRunning() const {
  PortCallScope const scope;
  if (stopped_) {
    return absl::FailedPreconditionError("URL player is stopped");
  }
  return absl::OkStatus();
}

SeekTicket FakeUrlPlayer::EventTicket() const {
  if (faults_.stale_ticket_after_seek && seeked_) {
    return config_.initial_ticket;
  }
  return ticket_;
}

absl::Status FakeUrlPlayer::Emit(PlayerState state) {
  CallbackScope const scope;
  return callbacks_->OnEvent(
      {.ticket = EventTicket(),
       .detail = StateChanged{.state = state, .track_id = std::nullopt}});
}

absl::Status FakeUrlPlayer::EmitMediaChanged() {
  MediaChanged change;
  if (config_.present_interstitials) {
    auto described = GetMediaDescription();
    if (!described.ok()) {
      return described.status();
    }
    if (faults_.lists_break_only_at_start && active_interstitial_ == nullptr &&
        played_interstitials_.empty()) {
      described->interstitials.clear();
    }
    change.description =
        std::make_shared<const UrlMediaDescription>(*std::move(described));
  }
  CallbackScope const scope;
  return callbacks_->OnEvent(
      {.ticket = EventTicket(), .detail = std::move(change)});
}

int64_t FakeUrlPlayer::EndMicros() const {
  return media_->duration.InMicroseconds();
}

bool FakeUrlPlayer::Buffer() {
  if (stalled_) {
    return false;
  }
  const int64_t target = std::min(
      EndMicros(), position_micros_ + media_->buffer_ahead.InMicroseconds());
  if (target <= buffered_end_micros_) {
    return false;
  }
  buffered_end_micros_ = target;
  return true;
}

absl::Status FakeUrlPlayer::CompletePreroll() {
  absl::Status status = Emit(PlayerState::kReady);
  phase_ = Phase::kReady;
  if (status.ok() && rate_ > 0) {
    status = Emit(PlayerState::kPresenting);
    phase_ = Phase::kPresenting;
  }
  return status;
}

absl::Status FakeUrlPlayer::Load() {
  if (!media_.has_value()) {
    phase_ = Phase::kFailed;
    CallbackScope const scope;
    return callbacks_->OnEvent(
        {.ticket = ticket_,
         .detail =
             PortError{.status = absl::NotFoundError("the URL names no media"),
                       .category = PortErrorCategory::kNetwork,
                       .recovery = RecoveryHint::kFatal}});
  }
  if (stalled_) {
    return absl::OkStatus();
  }
  absl::Status status;
  if (faults_.ready_before_description) {
    status = Emit(PlayerState::kReady);
    if (!status.ok()) {
      return status;
    }
  }
  position_micros_ = std::clamp<int64_t>(position_micros_, 0, EndMicros());
  position_known_ = true;
  buffered_start_micros_ = position_micros_;
  buffered_end_micros_ = position_micros_;
  Buffer();
  described_ = true;
  status = EmitMediaChanged();
  if (!status.ok()) {
    return status;
  }
  if (!faults_.ready_before_description) {
    return CompletePreroll();
  }
  phase_ = rate_ > 0 ? Phase::kPresenting : Phase::kReady;
  return rate_ > 0 ? Emit(PlayerState::kPresenting) : absl::OkStatus();
}

absl::Status FakeUrlPlayer::Recover() {
  if (!Buffer() && buffered_end_micros_ <= position_micros_ &&
      position_micros_ < EndMicros()) {
    return absl::OkStatus();
  }
  const absl::Status status = EmitMediaChanged();
  return status.ok() ? CompletePreroll() : status;
}

absl::Status FakeUrlPlayer::AdvancePresentation(int64_t step) {
  while (true) {
    if (active_interstitial_ != nullptr) {
      const MediaTime elapsed =
          interstitial_time_ + TimeDelta::FromMicroseconds(step);
      const MediaTime end = MediaTime::Zero() + active_interstitial_->duration;
      if (!end.is_finite() || elapsed < end) {
        if (elapsed == interstitial_time_) {
          return absl::OkStatus();
        }
        interstitial_time_ = elapsed;
        return EmitMediaChanged();
      }
      step = (elapsed - end).InMicroseconds();
      const auto offset = active_interstitial_->resume_offset;
      if (offset.is_finite()) {
        position_micros_ = std::clamp<int64_t>(
            (active_interstitial_->start + offset).InMicroseconds(), 0,
            EndMicros());
        Buffer();
      }
      played_interstitials_.insert(active_interstitial_->id);
      active_interstitial_ = nullptr;
      interstitial_time_ = MediaTime::Unknown();
      const auto status = EmitMediaChanged();
      if (!status.ok()) {
        return status;
      }
    }
    const int64_t target =
        std::min(position_micros_ + step, buffered_end_micros_);
    if (!config_.present_interstitials) {
      position_micros_ = target;
      return absl::OkStatus();
    }
    const auto next =
        std::ranges::find_if(media_->interstitials, [&](const auto& event) {
          return event.start.is_finite() &&
                 event.start.InMicroseconds() >= position_micros_ &&
                 event.start.InMicroseconds() <= target &&
                 !played_interstitials_.contains(event.id);
        });
    if (next == media_->interstitials.end()) {
      position_micros_ = target;
      return absl::OkStatus();
    }
    step -= next->start.InMicroseconds() - position_micros_;
    position_micros_ = next->start.InMicroseconds();
    active_interstitial_ = &*next;
    interstitial_time_ = MediaTime::Zero();
    const auto status = EmitMediaChanged();
    if (!status.ok()) {
      return status;
    }
  }
}

absl::Status FakeUrlPlayer::Present(absl::Duration elapsed) {
  bool changed = Buffer();
  const auto step = static_cast<int64_t>(
      static_cast<double>(absl::ToInt64Microseconds(elapsed)) * rate_);
  auto advanced = AdvancePresentation(step);
  if (!advanced.ok() || active_interstitial_ != nullptr) {
    return advanced;
  }
  changed = Buffer() || changed;
  if (changed) {
    const absl::Status status = EmitMediaChanged();
    if (!status.ok()) {
      return status;
    }
  }
  if (position_micros_ >= EndMicros() && !media_->live) {
    phase_ = Phase::kEnded;
    return Emit(PlayerState::kEndOfStream);
  }
  if (position_micros_ >= buffered_end_micros_) {
    phase_ = Phase::kStarved;
    return Emit(PlayerState::kStarved);
  }
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::Advance(absl::Duration elapsed) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  switch (phase_) {
    case Phase::kFailed:
      return absl::OkStatus();
    case Phase::kEnded:
      return faults_.presents_after_end ? Emit(PlayerState::kPresenting)
                                        : absl::OkStatus();
    case Phase::kLoading:
      return Load();
    case Phase::kPrerolling:
    case Phase::kStarved:
      return Recover();
    case Phase::kReady:
      return Buffer() ? EmitMediaChanged() : absl::OkStatus();
    case Phase::kPresenting:
      return Present(elapsed);
  }
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::BeginSeek(SeekTicket ticket, MediaTime position,
                                      bool fast) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!position.is_finite()) {
    return absl::InvalidArgumentError("seek position must be finite");
  }
  if (ticket <= ticket_) {
    return absl::InvalidArgumentError("seek ticket must increase");
  }
  if (!seek_failures_.empty()) {
    auto failure = seek_failures_.front();
    seek_failures_.erase(seek_failures_.begin());
    return failure;
  }
  ticket_ = ticket;
  seeked_ = true;
  int64_t target = position.InMicroseconds();
  if (media_.has_value()) {
    target = std::clamp<int64_t>(target, 0, EndMicros());
    const int64_t interval = media_->access_point_interval.InMicroseconds();
    if (fast && capabilities_.features.fast_seek && interval > 0) {
      target -= target % interval;
    }
  }
  active_interstitial_ = nullptr;
  interstitial_time_ = MediaTime::Unknown();
  position_micros_ = target;
  position_known_ = true;
  seeks_.push_back(MediaTime::FromMicroseconds(target));
  buffered_start_micros_ = target;
  buffered_end_micros_ = target;
  if (phase_ != Phase::kLoading && phase_ != Phase::kFailed) {
    phase_ = Phase::kPrerolling;
  }
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::Seek(SeekTicket ticket, MediaTime position) {
  return BeginSeek(ticket, position, false);
}

absl::Status FakeUrlPlayer::FastSeek(SeekTicket ticket, MediaTime position) {
  return BeginSeek(ticket, position, true);
}

absl::Status FakeUrlPlayer::SetDisplaySettings(const DisplaySettings& display) {
  auto status = CheckRunning();
  if (status.ok()) {
    displays_.push_back(display);
  }
  return status;
}

absl::Status FakeUrlPlayer::SetPlaybackRate(double rate) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!std::isfinite(rate) || rate < 0) {
    return absl::InvalidArgumentError("invalid playback rate");
  }
  if (rate > 0 && (rate < capabilities_.minimum_rate ||
                   rate > capabilities_.maximum_rate)) {
    return absl::UnimplementedError("playback rate is outside the range");
  }
  rate_ = rate;
  if (phase_ == Phase::kReady && rate_ > 0) {
    phase_ = Phase::kPresenting;
    return Emit(PlayerState::kPresenting);
  }
  if (phase_ == Phase::kPresenting && rate_ == 0) {
    phase_ = Phase::kReady;
    return Emit(PlayerState::kReady);
  }
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::SetPreservesPitch(bool preserves_pitch) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!preserves_pitch && !capabilities_.features.pitch_control) {
    return absl::UnimplementedError("the URL player has no pitch control");
  }
  preserves_pitch_ = preserves_pitch;
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::SetVolume(double volume) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!std::isfinite(volume) || volume < 0 || volume > 1) {
    return absl::InvalidArgumentError("volume must be in [0, 1]");
  }
  volume_ = volume;
  return absl::OkStatus();
}

absl::StatusOr<PlaybackSnapshot> FakeUrlPlayer::GetSnapshot() const {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  PlaybackSnapshot snapshot;
  if (position_known_) {
    snapshot.media_time = MediaTime::FromMicroseconds(position_micros_);
  }
  return snapshot;
}

absl::Status FakeUrlPlayer::Stop() {
  PortCallScope const scope;
  stopped_ = true;
  callbacks_.reset();
  return absl::OkStatus();
}

absl::StatusOr<UrlMediaDescription> FakeUrlPlayer::GetMediaDescription() const {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!described_) {
    return absl::UnavailableError("the media is not described yet");
  }
  UrlMediaDescription description;
  const MediaTime end = MediaTime::FromMicroseconds(EndMicros());
  description.live = media_->live;
  description.timeline.duration = media_->live ? MediaTime::Infinite() : end;
  description.timeline.seekable =
      TimeRange{.start = MediaTime::Zero(), .end = end};
  if (reported_buffered_ranges_.has_value()) {
    description.buffered = *reported_buffered_ranges_;
  } else if (buffered_end_micros_ > buffered_start_micros_) {
    description.buffered.push_back(
        {.start = MediaTime::FromMicroseconds(buffered_start_micros_),
         .end = MediaTime::FromMicroseconds(buffered_end_micros_)});
  }
  description.audio_tracks = audio_tracks_;
  description.text_tracks = text_tracks_;
  description.video_width = media_->video_width;
  description.video_height = media_->video_height;
  if (capabilities_.features.wall_clock) {
    description.zero_date_unix_micros = media_->zero_date_unix_micros;
  }
  description.external_playback_active = external_active_;
  if (config_.present_interstitials) {
    description.interstitials = media_->interstitials;
    if (active_interstitial_ != nullptr) {
      description.active_interstitial_id = active_interstitial_->id;
    }
    description.interstitial_time = interstitial_time_;
  }
  return description;
}

absl::Status FakeUrlPlayer::SetBounds(OutputBounds bounds) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (bounds.width < 0 || bounds.height < 0) {
    return absl::InvalidArgumentError("bounds extent must not be negative");
  }
  bounds_.push_back(bounds);
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::Select(std::vector<UrlTrack>* tracks,
                                   std::string_view id, bool feature,
                                   bool allow_none) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!feature && !faults_.selects_without_feature) {
    return absl::UnimplementedError("the URL player cannot select this track");
  }
  if (!described_) {
    return absl::FailedPreconditionError("the media is not described yet");
  }
  const auto found = std::ranges::find(*tracks, id, &UrlTrack::id);
  if (found == tracks->end() && !(allow_none && id.empty())) {
    return absl::NotFoundError("the media has no such track");
  }
  bool changed = false;
  for (auto& track : *tracks) {
    const bool selected = track.id == id && !id.empty();
    changed = changed || track.selected != selected;
    track.selected = selected;
  }
  return changed ? EmitMediaChanged() : absl::OkStatus();
}

absl::Status FakeUrlPlayer::SelectAudioTrack(std::string_view id) {
  return Select(&audio_tracks_, id, capabilities_.features.audio_selection,
                false);
}

absl::Status FakeUrlPlayer::SelectTextTrack(std::string_view id) {
  return Select(&text_tracks_, id, capabilities_.features.text_selection, true);
}

absl::Status FakeUrlPlayer::SetVideoCeiling(
    const std::optional<VideoCeiling>& ceiling) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!capabilities_.features.video_ceiling) {
    return absl::UnimplementedError(
        "the URL player cannot limit its renditions");
  }
  ceiling_ = ceiling;
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::SetExternalPlaybackAllowed(bool allowed) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (!capabilities_.features.external_playback) {
    return absl::UnimplementedError("the URL player has no external playback");
  }
  external_allowed_ = allowed;
  if (!allowed && external_active_) {
    external_active_ = false;
    return described_ ? EmitMediaChanged() : absl::OkStatus();
  }
  return absl::OkStatus();
}

absl::Status FakeUrlPlayer::SetExternalPlaybackActive(bool active) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (active && !external_allowed_) {
    return absl::FailedPreconditionError("external playback is not allowed");
  }
  if (external_active_ == active) {
    return absl::OkStatus();
  }
  external_active_ = active;
  return described_ ? EmitMediaChanged() : absl::OkStatus();
}

absl::Status FakeUrlPlayer::SetReportedBufferedRanges(
    std::vector<TimeRange> ranges) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  reported_buffered_ranges_ = std::move(ranges);
  return described_ ? EmitMediaChanged() : absl::OkStatus();
}

absl::Status FakeUrlPlayer::ReportError(PortError error) {
  auto status = CheckRunning();
  if (!status.ok()) {
    return status;
  }
  if (error.status.ok()) {
    return absl::InvalidArgumentError("error callback needs a non-OK status");
  }
  if (error.recovery == RecoveryHint::kFatal) {
    phase_ = Phase::kFailed;
  }
  CallbackScope const scope;
  return callbacks_->OnEvent(
      {.ticket = EventTicket(), .detail = std::move(error)});
}

absl::StatusOr<UrlPlayerCapabilities> FakeUrlPlayerHost::GetCapabilities()
    const {
  PortCallScope const scope;
  return capabilities_;
}

absl::StatusOr<std::unique_ptr<UrlPlayer>> FakeUrlPlayerHost::Create(
    UrlPlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) {
  PortCallScope const scope;
  if (!capabilities_.supported) {
    return absl::UnimplementedError("the port has no URL player");
  }
  if (config.api_version != kApiVersion || config.initial_ticket == 0 ||
      config.url.empty() || callbacks == nullptr ||
      !std::isfinite(config.playback_rate) || config.playback_rate < 0) {
    return absl::InvalidArgumentError("invalid URL player configuration");
  }
  const UrlPlayerFeatures& features = capabilities_.features;
  if ((config.present_interstitials && !features.interstitials) ||
      (config.allow_external_playback && !features.external_playback) ||
      (config.video_ceiling.has_value() && !features.video_ceiling) ||
      (!config.preserves_pitch && !features.pitch_control) ||
      (config.playback_rate > 0 &&
       (config.playback_rate < capabilities_.minimum_rate ||
        config.playback_rate > capabilities_.maximum_rate))) {
    return absl::UnimplementedError(
        "the configuration needs an undeclared URL player feature");
  }
  if (budget_->active >= capabilities_.max_players) {
    return absl::ResourceExhaustedError("URL player instance limit reached");
  }
  std::optional<FakeUrlMedia> media;
  if (const auto found = media_.find(config.url); found != media_.end()) {
    media = found->second;
  }
  return std::make_unique<FakeUrlPlayer>(std::move(config), std::move(media),
                                         capabilities_, faults_,
                                         std::move(callbacks), budget_);
}

UrlPlayerCapabilities FullFakeUrlPlayerCapabilities() {
  return UrlPlayerCapabilities{.supported = true,
                               .protocols = {.hls = true},
                               .features = {.external_playback = true,
                                            .interstitials = true,
                                            .audio_selection = true,
                                            .text_selection = true,
                                            .video_ceiling = true,
                                            .pitch_control = true,
                                            .fast_seek = true,
                                            .wall_clock = true},
                               .minimum_rate = 0.5,
                               .maximum_rate = 2.0,
                               .max_players = 1};
}

}
