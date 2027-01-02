#include "penumbra/apple/sample_buffer_player.h"

#include <CoreMedia/CMFormatDescription.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/apple/audio_session_attachment.h"
#include "penumbra/apple/audio_session_controller.h"
#include "penumbra/apple/core_media_convert.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/reference_player/presentation_controller.h"

namespace penumbra::apple {
namespace {

constexpr TimeDelta kMinimumEnqueueAhead = TimeDelta::FromMilliseconds(100);
constexpr TimeDelta kMaximumEnqueueAhead = TimeDelta::FromMilliseconds(5000);
constexpr int64_t kMinimumTickMicroseconds = 10'000;
constexpr int64_t kFallbackVideoMicroseconds = 34'000;
constexpr int64_t kFallbackAudioMicroseconds = 24'000;

struct Staged {
  SampleBuffer buffer;
  MediaTime start;
  MediaTime end;
  VideoRotation rotation = VideoRotation::kNone;
};

struct SoftwareDecode {
  std::unique_ptr<Decoder> decoder;
  std::deque<EncodedSample> pending;
  MediaTime input_horizon = MediaTime::Unknown();
  size_t decoder_grant = 0;
  bool end_sent = false;
  bool ended = false;
};

struct Track {
  StreamConfig config;
  StreamType type = StreamType::kVideo;
  size_t per_grant = 0;
  VideoFormatDescription video_format;
  AudioFormatDescription audio_format;
  bool granted = false;
  size_t grant_max = 0;
  bool input_ended = false;
  bool wake_armed = false;
  std::deque<Staged> staged;
  std::vector<MediaTime> ahead;
  MediaTime horizon = MediaTime::Unknown();
  MediaTime released = MediaTime::Unknown();
  TimeDelta last_duration = TimeDelta::Unknown();
  std::unique_ptr<SoftwareDecode> software;

  [[nodiscard]] uint32_t Id() const { return config.info.track_id; }

  [[nodiscard]] bool OutputEnded() const {
    const SoftwareDecode* decode = software.get();
    return decode != nullptr ? decode->ended : input_ended;
  }

  [[nodiscard]] size_t Backlog() const {
    const SoftwareDecode* decode = software.get();
    return decode != nullptr ? decode->pending.size() : staged.size();
  }

  [[nodiscard]] bool DecoderIsIdle() const {
    return software->pending.empty() && software->decoder_grant != 0 &&
           staged.empty() && ahead.empty();
  }

  void ReleaseFront() {
    const MediaTime end = staged.front().end;
    if (!released.is_finite() || end > released) {
      released = end;
    }
    staged.pop_front();
  }
};

struct PreparedWrite {
  std::vector<Staged> samples;
  std::optional<StreamInfo> info;
  VideoFormatDescription video_format;
  AudioFormatDescription audio_format;
  TimeDelta last_duration = TimeDelta::Unknown();
};

PortError MapFailure(const absl::Status& status) {
  if (status.code() == absl::StatusCode::kDataLoss) {
    return {.status = status,
            .category = PortErrorCategory::kDecode,
            .recovery = RecoveryHint::kRecreate};
  }
  if (status.code() == absl::StatusCode::kUnavailable) {
    return {.status = status,
            .category = PortErrorCategory::kPlatform,
            .recovery = RecoveryHint::kTransient};
  }
  return {.status = status,
          .category = PortErrorCategory::kOutput,
          .recovery = RecoveryHint::kFatal};
}

PortError MapDecoderFailure(const absl::Status& status) {
  if (status.code() == absl::StatusCode::kUnimplemented) {
    return {.status = status,
            .category = PortErrorCategory::kCapability,
            .recovery = RecoveryHint::kFatal};
  }
  return {.status = status,
          .category = PortErrorCategory::kDecode,
          .recovery = RecoveryHint::kRecreate};
}

Rational PixelAspectRatioOf(const StreamInfo& info) {
  const auto* video = std::get_if<VideoInfo>(&info.format);
  return video != nullptr ? video->sample_aspect_ratio : Rational::Of(1, 1);
}

absl::StatusOr<MediaTime> StartOf(const EncodedSample& sample) {
  const std::optional<MediaTime> start =
      ToMediaTime(sample.pts, Rounding::kNearest);
  if (!start.has_value() || !start->is_finite()) {
    return absl::InvalidArgumentError(
        "a sample needs a finite presentation time");
  }
  return *start;
}

TimeDelta DurationOf(const EncodedSample& sample) {
  const std::optional<TimeDelta> duration =
      ToTimeDelta(sample.duration, Rounding::kNearest);
  if (!duration.has_value() || !duration->is_finite() ||
      *duration <= TimeDelta::Zero()) {
    return TimeDelta::Unknown();
  }
  return *duration;
}

enum class GrantPolicy : uint8_t { kIssue, kWithhold };

struct WriteContext {
  StreamInfo info;
  CMVideoFormatDescriptionRef video_format = nullptr;
  CMAudioFormatDescriptionRef audio_format = nullptr;
};

absl::Status CheckConfigurationChange(
    const Track& track, const StreamInfo& current, const StreamInfo& next,
    const std::function<bool(const StreamInfo&)>& accepts_video) {
  if (next.type() != track.type) {
    return absl::InvalidArgumentError(
        "a configuration change cannot change the stream type");
  }
  if (!SampleBufferPlayerChangesInPlace(current, next) ||
      (track.type == StreamType::kVideo && accepts_video &&
       !accepts_video(next))) {
    return absl::UnimplementedError(
        "the track cannot apply this configuration in place");
  }
  return absl::OkStatus();
}

absl::Status ChangeConfiguration(const Track& track, const StreamInfo& next,
                                 WriteContext& context,
                                 PreparedWrite& prepared) {
  context.info = next;
  context.info.track_id = track.Id();
  if (track.type == StreamType::kVideo) {
    absl::StatusOr<VideoFormatDescription> format =
        CreateVideoFormatDescription(context.info);
    if (!format.ok()) {
      return format.status();
    }
    prepared.video_format = *std::move(format);
    context.video_format = prepared.video_format.get();
  } else {
    absl::StatusOr<AudioFormatDescription> format =
        CreateAudioFormatDescription(context.info);
    if (!format.ok()) {
      return format.status();
    }
    prepared.audio_format = *std::move(format);
    context.audio_format = prepared.audio_format.get();
  }
  prepared.info = context.info;
  return absl::OkStatus();
}

absl::StatusOr<Staged> Convert(const Track& track, const EncodedSample& sample,
                               const WriteContext& context) {
  absl::StatusOr<MediaTime> start = StartOf(sample);
  if (!start.ok()) {
    return start.status();
  }
  absl::StatusOr<SampleBuffer> buffer =
      track.type == StreamType::kVideo
          ? CreateVideoSampleBuffer(sample, context.info, context.video_format)
          : CreateAudioSampleBuffer(sample, context.info, context.audio_format);
  if (!buffer.ok()) {
    return buffer.status();
  }
  MediaTime end = *start;
  VideoRotation rotation = VideoRotation::kNone;
  if (track.type == StreamType::kVideo) {
    rotation = std::get<VideoInfo>(context.info.format).rotation;
    const MediaTime presentation_end = PresentationEndOf(buffer->get());
    if (presentation_end.is_finite() && presentation_end > *start) {
      end = presentation_end;
    }
  } else if (const TimeDelta duration = DurationOf(sample);
             duration.is_finite()) {
    end = *start + duration;
  }
  return Staged{.buffer = *std::move(buffer),
                .start = *start,
                .end = end,
                .rotation = rotation};
}

absl::StatusOr<PreparedWrite> PrepareWrite(
    const Track& track, std::span<const EncodedSample> samples,
    const std::function<bool(const StreamInfo&)>& accepts_video) {
  PreparedWrite prepared;
  WriteContext context{.info = track.config.info,
                       .video_format = track.video_format.get(),
                       .audio_format = track.audio_format.get()};
  for (const EncodedSample& sample : samples) {
    if (sample.track_id != track.Id()) {
      return absl::InvalidArgumentError("a sample belongs to another track");
    }
    if (sample.encryption.has_value()) {
      return absl::UnimplementedError(
          "encrypted samples need the media key path");
    }
    if (sample.config_change != nullptr) {
      if (absl::Status status = CheckConfigurationChange(
              track, context.info, *sample.config_change, accepts_video);
          !status.ok()) {
        return status;
      }
      if (absl::Status changed = ChangeConfiguration(
              track, *sample.config_change, context, prepared);
          !changed.ok()) {
        return changed;
      }
    }
    absl::StatusOr<Staged> staged = Convert(track, sample, context);
    if (!staged.ok()) {
      return staged.status();
    }
    prepared.samples.push_back(*std::move(staged));
    prepared.last_duration = DurationOf(sample);
  }
  return prepared;
}

struct DecodedOutput {
  SeekTicket ticket = 0;
  std::variant<NeedsData, Staged, StateChanged, PortError> detail;
};

class SoftwareRelay final : public DecoderCallbacks {
 public:
  using Sink = std::function<void(DecodedOutput)>;

  SoftwareRelay(std::shared_ptr<ControlTaskRunner> control, SeekTicket ticket,
                Rational pixel_aspect_ratio, VideoRotation rotation, Sink sink)
      : control_(std::move(control)),
        sink_(std::make_shared<const Sink>(std::move(sink))),
        pixel_aspect_ratio_(pixel_aspect_ratio),
        rotation_(rotation),
        ticket_(ticket) {}

  void Reset(SeekTicket ticket, MediaTime position) {
    const std::scoped_lock lock(mutex_);
    ticket_ = ticket;
    discard_before_ = position;
  }

  absl::Status OnDecoded(DecoderEvent event) override {
    DecodedOutput output{.ticket = event.ticket, .detail = NeedsData{}};
    if (auto* needs = std::get_if<NeedsData>(&event.detail)) {
      output.detail = *needs;
    } else if (auto* state = std::get_if<StateChanged>(&event.detail)) {
      output.detail = *state;
    } else if (auto* error = std::get_if<PortError>(&event.detail)) {
      output.detail = std::move(*error);
    } else if (auto* frame = std::get_if<DecodedVideoFrame>(&event.detail)) {
      const std::scoped_lock lock(mutex_);
      if (event.ticket != ticket_ || Discarded(*frame)) {
        return absl::OkStatus();
      }
      output.detail = Wrap(*frame);
    } else {
      return absl::OkStatus();
    }
    return control_->PostTask(
        [sink = sink_, output = std::move(output)]() mutable {
          (*sink)(std::move(output));
        },
        absl::ZeroDuration());
  }

 private:
  static MediaTime EndOf(const DecodedVideoFrame& frame) {
    if (frame.duration.is_finite() && frame.duration > TimeDelta::Zero()) {
      return frame.presentation_time + frame.duration;
    }
    return frame.presentation_time;
  }

  [[nodiscard]] bool Discarded(const DecodedVideoFrame& frame) const {
    return discard_before_.is_finite() && frame.presentation_time.is_finite() &&
           frame.presentation_time < discard_before_ &&
           EndOf(frame) <= discard_before_;
  }

  std::variant<NeedsData, Staged, StateChanged, PortError> Wrap(
      const DecodedVideoFrame& frame) {
    absl::StatusOr<SampleBuffer> buffer =
        samples_.Create(frame, pixel_aspect_ratio_);
    if (!buffer.ok()) {
      return PortError{
          .status = buffer.status(),
          .category = buffer.status().code() == absl::StatusCode::kUnimplemented
                          ? PortErrorCategory::kCapability
                          : PortErrorCategory::kOutput,
          .recovery = RecoveryHint::kFatal};
    }
    return Staged{.buffer = *std::move(buffer),
                  .start = frame.presentation_time,
                  .end = EndOf(frame),
                  .rotation = rotation_};
  }

  std::shared_ptr<ControlTaskRunner> control_;
  std::shared_ptr<const Sink> sink_;
  const Rational pixel_aspect_ratio_;
  const VideoRotation rotation_;
  std::mutex mutex_;
  DecodedVideoSampleFactory samples_;
  SeekTicket ticket_;
  MediaTime discard_before_ = MediaTime::Unknown();
};

StreamOutputLevel LevelOf(Track& track, MediaTime now) {
  std::erase_if(track.ahead, [now](MediaTime end) { return end <= now; });
  StreamOutputLevel level;
  if (track.horizon.is_finite() && track.horizon > now) {
    level.buffered = track.horizon - now;
  }
  if (track.type == StreamType::kVideo) {
    level.units = track.ahead.size() + track.staged.size();
  }
  level.input_ended = track.OutputEnded();
  level.drained = level.input_ended && track.staged.empty();
  return level;
}

class Core final : public std::enable_shared_from_this<Core> {
 public:
  Core(SeekTicket ticket, std::shared_ptr<PlayerCallbacks> callbacks,
       SampleBufferPlayerDependencies dependencies, std::vector<Track> tracks,
       PresentationController controller, bool preserves_pitch,
       const PlayerConfig& config)
      : ticket_(ticket),
        callbacks_(std::move(callbacks)),
        session_(std::move(dependencies.session)),
        control_(std::move(dependencies.control)),
        options_(dependencies.options),
        accepts_video_(std::move(dependencies.accepts_video_configuration)),
        tracks_(std::move(tracks)),
        controller_(std::move(controller)),
        preserves_pitch_(preserves_pitch),
        minimum_audible_rate_(config.minimum_audible_rate),
        maximum_audible_rate_(config.maximum_audible_rate) {
    if (session_->Video() != nullptr) {
      feed_ = std::make_unique<SampleBufferVideoFeed>(*session_->Video(),
                                                      options_.feed);
      feed_ticket_ = feed_->Ticket();
    }
  }

  absl::Status Open(const SoftwareVideoDecoderFactory& software) {
    for (Track& track : tracks_) {
      if (track.type != StreamType::kVideo || !software) {
        continue;
      }
      relay_ = std::make_shared<SoftwareRelay>(
          control_, ticket_, PixelAspectRatioOf(track.config.info),
          std::get<VideoInfo>(track.config.info.format).rotation,
          [weak = weak_from_this()](DecodedOutput output) {
            if (auto core = weak.lock()) {
              core->OnDecoded(std::move(output));
            }
          });
      absl::StatusOr<std::unique_ptr<Decoder>> decoder =
          software(track.config, ticket_, relay_);
      if (!decoder.ok()) {
        return decoder.status();
      }
      if (*decoder == nullptr) {
        return absl::InternalError("the software decoder factory gave none");
      }
      track.software = std::make_unique<SoftwareDecode>();
      track.software->decoder = *std::move(decoder);
    }
    if (feed_ != nullptr) {
      session_->WatchDecodingResumption(
          [weak = weak_from_this(), control = control_] {
            static_cast<void>(control->PostTask(
                [weak] {
                  if (auto core = weak.lock()) {
                    core->Update();
                  }
                },
                absl::ZeroDuration()));
          });
    }
    session_->Hold(MediaTime::Zero());
    position_ = MediaTime::Zero();
    Update();
    return absl::OkStatus();
  }

  absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                            std::span<const EncodedSample> samples) {
    PortCallScope const scope;
    bool stale = false;
    if (const absl::Status status = CheckTicket(ticket, &stale); !status.ok()) {
      return status;
    }
    if (stale) {
      return absl::OkStatus();
    }
    Track* track = Find(track_id);
    if (track == nullptr) {
      return absl::InvalidArgumentError("unknown track");
    }
    if (samples.empty()) {
      return absl::InvalidArgumentError("a write needs at least one sample");
    }
    if (!track->granted || track->input_ended) {
      return absl::FailedPreconditionError("the track has no grant");
    }
    if (samples.size() > track->grant_max) {
      return absl::InvalidArgumentError("the write exceeds the grant");
    }
    if (track->software != nullptr) {
      if (const absl::Status status = AcceptForDecoder(*track, samples);
          !status.ok()) {
        return status;
      }
      track->granted = false;
      track->grant_max = 0;
      Update(GrantPolicy::kWithhold);
      PostUpdate();
      return absl::OkStatus();
    }
    absl::StatusOr<PreparedWrite> prepared =
        PrepareWrite(*track, samples, accepts_video_);
    if (!prepared.ok()) {
      return prepared.status();
    }
    if (prepared->info.has_value()) {
      track->config.info = *std::move(prepared->info);
      track->video_format = std::move(prepared->video_format);
      track->audio_format = std::move(prepared->audio_format);
    }
    for (Staged& staged : prepared->samples) {
      if (!track->horizon.is_finite() || staged.end > track->horizon) {
        track->horizon = staged.end;
      }
      track->staged.push_back(std::move(staged));
    }
    track->last_duration = prepared->last_duration;
    track->granted = false;
    track->grant_max = 0;
    Update(GrantPolicy::kWithhold);
    PostUpdate();
    return absl::OkStatus();
  }

  absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) {
    PortCallScope const scope;
    bool stale = false;
    if (const absl::Status status = CheckTicket(ticket, &stale); !status.ok()) {
      return status;
    }
    if (stale) {
      return absl::OkStatus();
    }
    Track* track = Find(track_id);
    if (track == nullptr) {
      return absl::InvalidArgumentError("unknown track");
    }
    if (!track->granted || track->input_ended) {
      return absl::FailedPreconditionError("the track has no grant");
    }
    track->granted = false;
    track->grant_max = 0;
    track->input_ended = true;
    Update(GrantPolicy::kWithhold);
    PostUpdate();
    return absl::OkStatus();
  }

  absl::Status Seek(SeekTicket ticket, MediaTime position) {
    PortCallScope const scope;
    if (const absl::Status status = CheckTransition(ticket); !status.ok()) {
      return status;
    }
    if (!position.is_finite()) {
      return absl::InvalidArgumentError("a seek needs a finite position");
    }
    Reset(ticket, position);
    return absl::OkStatus();
  }

  absl::Status Flush(SeekTicket ticket) {
    PortCallScope const scope;
    if (const absl::Status status = CheckTransition(ticket); !status.ok()) {
      return status;
    }
    Reset(ticket, Clock());
    return absl::OkStatus();
  }

  absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) {
    PortCallScope const scope;
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    const Track* track = Find(track_id);
    if (track == nullptr || track->type != StreamType::kVideo) {
      return absl::InvalidArgumentError("bounds apply to the video track");
    }
    if (bounds.width < 0 || bounds.height < 0) {
      return absl::InvalidArgumentError("bounds need a nonnegative extent");
    }
    return absl::OkStatus();
  }

  absl::Status SetPlaybackRate(double rate) {
    PortCallScope const scope;
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    if (!std::isfinite(rate) || rate < 0.0) {
      return absl::InvalidArgumentError(
          "the rate must be finite and not negative");
    }
    if (const absl::Status status = controller_.SetRate(rate); !status.ok()) {
      return status;
    }
    playing_.store(rate > 0.0, std::memory_order_release);
    if (session_->Audio() != nullptr) {
      session_->Audio()->SetMuted(rate > 0.0 && (rate < minimum_audible_rate_ ||
                                                 rate > maximum_audible_rate_));
    }
    Update();
    return absl::OkStatus();
  }

  [[nodiscard]] bool IsPlaying() const {
    return playing_.load(std::memory_order_acquire);
  }

  void RequestPlayback(PlaybackRequest request) {
    playing_.store(request == PlaybackRequest::kResume,
                   std::memory_order_release);
    static_cast<void>(control_->PostTask(
        [weak = weak_from_this(), request]() {
          auto player = weak.lock();
          if (player == nullptr || player->stopped_ ||
              player->callbacks_ == nullptr) {
            return;
          }
          CallbackScope const scope;
          static_cast<void>(player->callbacks_->OnEvent(
              {.ticket = player->ticket_,
               .detail = PlaybackRequested{.request = request}}));
        },
        absl::ZeroDuration()));
  }

  absl::Status SetPreservesPitch(bool preserves_pitch) {
    PortCallScope const scope;
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    preserves_pitch_ = preserves_pitch;
    if (clock_started_) {
      return session_->SetRate(controller_.Rate(), preserves_pitch_);
    }
    return absl::OkStatus();
  }

  absl::Status SetVolume(double volume) {
    PortCallScope const scope;
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
      return absl::InvalidArgumentError("the volume must be in [0, 1]");
    }
    if (session_->Audio() != nullptr) {
      session_->Audio()->SetVolume(volume);
    }
    return absl::OkStatus();
  }

  absl::StatusOr<PlaybackSnapshot> GetSnapshot() const {
    PortCallScope const scope;
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    PlaybackSnapshot snapshot;
    snapshot.media_time = Clock();
    if (feed_ != nullptr) {
      const SampleBufferVideoFeedStats& stats = feed_->Stats();
      snapshot.frames.decoded = stats.enqueued - base_.enqueued;
      const uint64_t late = stats.late - base_.late;
      snapshot.frames.dropped = late > ignored_late_ ? late - ignored_late_ : 0;
      snapshot.frames.corrupted = corrupted_;
    }
    return snapshot;
  }

  absl::Status Report(PortError error) {
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    if (error.status.ok()) {
      return absl::InvalidArgumentError("an error event needs a failed status");
    }
    return Deliver({.ticket = ticket_, .detail = std::move(error)});
  }

  absl::Status Stop() {
    PortCallScope const scope;
    if (stopped_) {
      return absl::OkStatus();
    }
    stopped_ = true;
    session_->WatchDecodingResumption({});
    session_->CancelWakes();
    session_->Hold(session_->Now());
    for (Track& track : tracks_) {
      track.staged.clear();
      track.ahead.clear();
      if (track.software != nullptr) {
        track.software->pending.clear();
        static_cast<void>(track.software->decoder->Stop());
      }
    }
    callbacks_.reset();
    return absl::OkStatus();
  }

  void OnDecoded(DecodedOutput output) {
    if (stopped_ || output.ticket != ticket_) {
      return;
    }
    const auto found = std::ranges::find_if(
        tracks_, [](const Track& track) { return track.software != nullptr; });
    if (found == tracks_.end()) {
      return;
    }
    Track& track = *found;
    if (const auto* needs = std::get_if<NeedsData>(&output.detail)) {
      track.software->decoder_grant = needs->max_samples;
    } else if (auto* staged = std::get_if<Staged>(&output.detail)) {
      if (!track.horizon.is_finite() || staged->end > track.horizon) {
        track.horizon = staged->end;
      }
      track.staged.push_back(std::move(*staged));
    } else if (const auto* state = std::get_if<StateChanged>(&output.detail)) {
      if (state->state == PlayerState::kEndOfStream) {
        track.software->ended = true;
      }
    } else if (auto* error = std::get_if<PortError>(&output.detail)) {
      if (error->recovery == RecoveryHint::kTransient) {
        ++corrupted_;
      } else {
        FailWith(std::move(*error));
      }
    }
    Update();
  }

 private:
  Track* Find(uint32_t track_id) {
    const auto it = std::ranges::find_if(
        tracks_, [track_id](const Track& t) { return t.Id() == track_id; });
    return it == tracks_.end() ? nullptr : &*it;
  }

  absl::Status CheckTicket(SeekTicket ticket, bool* stale) const {
    assert(control_->RunsTasksInCurrentSequence());
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    if (ticket > ticket_) {
      return absl::InvalidArgumentError("the ticket is in the future");
    }
    *stale = ticket < ticket_;
    return absl::OkStatus();
  }

  absl::Status CheckTransition(SeekTicket ticket) const {
    assert(control_->RunsTasksInCurrentSequence());
    if (stopped_) {
      return absl::FailedPreconditionError("the player is stopped");
    }
    if (ticket <= ticket_) {
      return absl::InvalidArgumentError("the ticket must increase");
    }
    return absl::OkStatus();
  }

  void Reset(SeekTicket ticket, MediaTime position) {
    ticket_ = ticket;
    session_->CancelWakes();
    if (feed_ != nullptr) {
      feed_ticket_ = feed_->Flush();
      base_ = feed_->Stats();
    }
    if (session_->Audio() != nullptr) {
      session_->Audio()->Flush();
    }
    absl::Status restarted;
    for (Track& track : tracks_) {
      track.staged.clear();
      track.ahead.clear();
      track.granted = false;
      track.grant_max = 0;
      track.input_ended = false;
      track.wake_armed = false;
      track.horizon = MediaTime::Unknown();
      track.released = MediaTime::Unknown();
      if (track.software != nullptr) {
        track.software->pending.clear();
        track.software->input_horizon = MediaTime::Unknown();
        track.software->decoder_grant = 0;
        track.software->end_sent = false;
        track.software->ended = false;
        relay_->Reset(ticket, position);
        restarted = track.software->decoder->Flush(ticket);
      }
    }
    controller_.Reset();
    session_->Hold(position);
    position_ = position;
    generation_start_ = position;
    clock_started_ = false;
    ignored_late_ = 0;
    corrupted_ = 0;
    failed_ = false;
    tick_armed_ = false;
    ++tick_id_;
    boundary_wake_ = MediaTime::Unknown();
    if (!restarted.ok()) {
      FailWith(MapDecoderFailure(restarted));
    }
    Update(GrantPolicy::kWithhold);
    PostUpdate();
  }

  void Fail(const absl::Status& status) { FailWith(MapFailure(status)); }

  void FailWith(PortError error) {
    if (failed_) {
      return;
    }
    failed_ = true;
    static_cast<void>(Deliver({.ticket = ticket_, .detail = std::move(error)}));
  }

  absl::Status AcceptForDecoder(Track& track,
                                std::span<const EncodedSample> samples) {
    StreamInfo info = track.config.info;
    bool changed = false;
    MediaTime horizon = track.software->input_horizon;
    for (const EncodedSample& sample : samples) {
      if (sample.track_id != track.Id()) {
        return absl::InvalidArgumentError("a sample belongs to another track");
      }
      if (sample.encryption.has_value()) {
        return absl::UnimplementedError(
            "encrypted samples need the media key path");
      }
      if (sample.config_change != nullptr) {
        if (const absl::Status status = CheckConfigurationChange(
                track, info, *sample.config_change, accepts_video_);
            !status.ok()) {
          return status;
        }
        if (!SampleBufferPlayerKeepsPictureShape(info, *sample.config_change)) {
          return absl::UnimplementedError(
              "a new picture shape needs a new bundled decoder");
        }
        info = *sample.config_change;
        info.track_id = track.Id();
        changed = true;
      }
      if (sample.data.empty()) {
        return absl::InvalidArgumentError("a sample needs data");
      }
      const absl::StatusOr<MediaTime> start = StartOf(sample);
      if (!start.ok()) {
        return start.status();
      }
      const TimeDelta duration = DurationOf(sample);
      const MediaTime end = duration.is_finite() ? *start + duration : *start;
      if (!horizon.is_finite() || end > horizon) {
        horizon = end;
      }
    }
    track.software->input_horizon = horizon;
    if (changed) {
      track.config.info = std::move(info);
    }
    track.software->pending.insert(track.software->pending.end(),
                                   samples.begin(), samples.end());
    track.last_duration = DurationOf(samples.back());
    return absl::OkStatus();
  }

  void FeedDecoder(Track& track) {
    SoftwareDecode& software = *track.software;
    if (software.decoder_grant == 0 || software.end_sent) {
      return;
    }
    absl::Status status;
    if (software.pending.empty()) {
      if (!track.input_ended) {
        return;
      }
      software.decoder_grant = 0;
      software.end_sent = true;
      status = software.decoder->EndOfStream(ticket_);
    } else {
      const size_t held = track.staged.size() + track.ahead.size();
      if (held >= options_.software_frames_ahead) {
        return;
      }
      const size_t count =
          std::min({software.decoder_grant, software.pending.size(),
                    options_.software_frames_ahead - held});
      const auto last =
          software.pending.begin() + static_cast<std::ptrdiff_t>(count);
      const std::vector<EncodedSample> batch(
          std::make_move_iterator(software.pending.begin()),
          std::make_move_iterator(last));
      software.pending.erase(software.pending.begin(), last);
      software.decoder_grant = 0;
      status = software.decoder->WriteSamples(ticket_, batch);
    }
    if (!status.ok()) {
      FailWith(MapDecoderFailure(status));
    }
  }

  absl::Status Deliver(PlayerEvent event) {
    return control_->PostTask(
        [weak = weak_from_this(), event = std::move(event)]() mutable {
          auto player = weak.lock();
          if (player == nullptr || player->stopped_ ||
              event.ticket != player->ticket_ ||
              player->callbacks_ == nullptr) {
            return;
          }
          CallbackScope const scope;
          static_cast<void>(player->callbacks_->OnEvent(std::move(event)));
        },
        absl::ZeroDuration());
  }

  void PumpVideo(Track& track, MediaTime now) {
    while (!track.staged.empty()) {
      const Staged& next = track.staged.front();
      const uint64_t late_before = feed_->Stats().late;
      const absl::Status status =
          feed_->Enqueue(feed_ticket_, next.buffer.get(), now, next.rotation);
      if (status.code() == absl::StatusCode::kResourceExhausted) {
        return;
      }
      if (status.code() == absl::StatusCode::kFailedPrecondition) {
        ++corrupted_;
        track.ReleaseFront();
        continue;
      }
      if (!status.ok()) {
        Fail(status);
        return;
      }
      if (feed_->Stats().late > late_before && next.end <= generation_start_) {
        ignored_late_ += feed_->Stats().late - late_before;
      }
      track.ahead.push_back(next.end);
      track.ReleaseFront();
    }
  }

  void PumpAudio(Track& track) {
    SampleBufferAudioRenderer* audio = session_->Audio();
    while (!track.staged.empty()) {
      const Staged& next = track.staged.front();
      if (next.end <= generation_start_) {
        track.ReleaseFront();
        continue;
      }
      if (!audio->ReadyForMoreMediaData()) {
        return;
      }
      if (const absl::Status status = audio->Enqueue(next.buffer.get());
          !status.ok()) {
        Fail(status);
        return;
      }
      track.ahead.push_back(next.end);
      track.ReleaseFront();
    }
  }

  absl::Status RendererStatus() const {
    if (feed_ != nullptr) {
      if (const absl::Status status = feed_->Status(); !status.ok()) {
        return status;
      }
    }
    if (session_->Audio() != nullptr) {
      return session_->Audio()->Status();
    }
    return absl::OkStatus();
  }

  [[nodiscard]] MediaTime Clock() const { return ClockAt(session_->Now()); }

  [[nodiscard]] MediaTime ClockAt(MediaTime now) const {
    if (!now.is_finite()) {
      return position_;
    }
    const auto master = controller_.MasterTrack();
    for (const Track& track : tracks_) {
      if (track.Id() == master && track.released.is_finite()) {
        return std::min(now, std::max(position_, track.released));
      }
    }
    return position_;
  }

  [[nodiscard]] static int64_t UnitOf(const Track& track) {
    int64_t unit = track.last_duration.is_finite()
                       ? track.last_duration.InMicroseconds()
                       : 0;
    if (unit <= 0 && track.type == StreamType::kVideo) {
      const auto* video = std::get_if<VideoInfo>(&track.config.info.format);
      if (video != nullptr && video->frame_rate.is_positive()) {
        unit = video->frame_rate.denominator() * 1'000'000 /
               video->frame_rate.numerator();
      }
    }
    if (unit <= 0) {
      unit = track.type == StreamType::kVideo ? kFallbackVideoMicroseconds
                                              : kFallbackAudioMicroseconds;
    }
    return unit;
  }

  [[nodiscard]] TimeDelta InputAhead(const Track& track,
                                     TimeDelta buffered) const {
    if (track.software == nullptr) {
      return buffered;
    }
    const MediaTime horizon = track.software->input_horizon;
    return horizon.is_finite() && horizon > position_ ? horizon - position_
                                                      : TimeDelta::Zero();
  }

  [[nodiscard]] bool WantsInput(const Track& track) const {
    return track.software == nullptr ||
           InputAhead(track, TimeDelta::Zero()) < options_.enqueue_ahead ||
           track.DecoderIsIdle();
  }

  [[nodiscard]] size_t GrantSize(const Track& track, TimeDelta buffered) const {
    const int64_t unit = UnitOf(track);
    const int64_t need = std::max(
        options_.enqueue_ahead.InMicroseconds() - buffered.InMicroseconds(),
        unit);
    const int64_t count = (need + unit - 1) / unit;
    return static_cast<size_t>(
        std::clamp<int64_t>(count, 1, static_cast<int64_t>(track.per_grant)));
  }

  void ApplyClock(bool running) {
    if (running) {
      const double rate = controller_.Rate();
      if (!clock_started_) {
        if (const absl::Status status =
                session_->Start(position_, rate, preserves_pitch_);
            !status.ok()) {
          Fail(status);
          return;
        }
        clock_started_ = true;
        applied_rate_ = rate;
      } else if (applied_rate_ != rate) {
        if (const absl::Status status =
                session_->SetRate(rate, preserves_pitch_);
            !status.ok()) {
          Fail(status);
          return;
        }
        applied_rate_ = rate;
      }
      return;
    }
    if (clock_started_) {
      const MediaTime at = Clock();
      session_->Hold(at);
      position_ = at;
      clock_started_ = false;
    }
  }

  void Rewind(MediaTime at) {
    if (session_->Audio() != nullptr) {
      session_->Audio()->Flush();
    }
    session_->Hold(at);
    position_ = at;
    clock_started_ = false;
  }

  MediaTime ClockForPump() {
    const MediaTime raw_now = session_->Now();
    const MediaTime now = ClockAt(raw_now);
    if (clock_started_ && raw_now.is_finite() && raw_now > now) {
      Rewind(now);
    }
    return now;
  }

  void PostUpdate() {
    static_cast<void>(control_->PostTask(
        [weak = weak_from_this()] {
          if (auto core = weak.lock()) {
            core->Update();
          }
        },
        absl::ZeroDuration()));
  }

  void Update(GrantPolicy policy = GrantPolicy::kIssue) {
    if (stopped_) {
      return;
    }
    if (!failed_) {
      if (const absl::Status status = RendererStatus(); !status.ok()) {
        Fail(status);
      }
    }
    if (failed_) {
      ApplyClock(false);
      return;
    }
    const MediaTime now = ClockForPump();
    if (feed_ != nullptr) {
      if (const absl::Status status = feed_->Pump(now);
          !status.ok() &&
          status.code() != absl::StatusCode::kResourceExhausted) {
        Fail(status);
        return;
      }
    }
    for (Track& track : tracks_) {
      if (track.type == StreamType::kVideo) {
        PumpVideo(track, now);
      } else {
        PumpAudio(track);
      }
      if (failed_) {
        ApplyClock(false);
        return;
      }
    }
    if (clock_started_) {
      position_ = Clock();
    }
    const std::vector<StreamOutputLevel> levels = MeasureAndFeed();
    if (failed_) {
      ApplyClock(false);
      return;
    }
    const auto master = controller_.MasterTrack();
    const PresentationDecision decision = controller_.Update(levels);
    if (clock_started_ && master != controller_.MasterTrack()) {
      Rewind(position_);
    }
    for (const StateChanged& event : decision.events) {
      static_cast<void>(Deliver({.ticket = ticket_, .detail = event}));
    }
    ApplyClock(decision.clock_running);
    if (policy == GrantPolicy::kIssue) {
      IssueGrants(decision, levels);
    }
    ScheduleWakes();
  }

  std::vector<StreamOutputLevel> MeasureAndFeed() {
    std::vector<StreamOutputLevel> levels;
    levels.reserve(tracks_.size());
    for (Track& track : tracks_) {
      levels.push_back(LevelOf(track, position_));
      if (track.software != nullptr) {
        FeedDecoder(track);
      }
    }
    return levels;
  }

  void IssueGrants(const PresentationDecision& decision,
                   const std::vector<StreamOutputLevel>& levels) {
    for (size_t index = 0; index < tracks_.size(); ++index) {
      Track& track = tracks_[index];
      if (std::ranges::find(decision.grantable, track.Id()) !=
              decision.grantable.end() &&
          !track.granted && !track.input_ended &&
          track.Backlog() < track.per_grant && WantsInput(track)) {
        track.granted = true;
        track.grant_max =
            GrantSize(track, InputAhead(track, levels[index].buffered));
        static_cast<void>(
            Deliver({.ticket = ticket_,
                     .detail = NeedsData{.track_id = track.Id(),
                                         .max_samples = track.grant_max}}));
      }
    }
  }

  [[nodiscard]] bool HasBacklog(const Track& track) const {
    return track.type == StreamType::kVideo && feed_ != nullptr &&
           feed_->Recovering() && !feed_->Suspended();
  }

  void ScheduleWakes() {
    for (Track& track : tracks_) {
      if ((!track.staged.empty() || HasBacklog(track)) && !track.wake_armed) {
        track.wake_armed = true;
        const uint32_t id = track.Id();
        session_->WakeWhenReady(
            track.type, [weak = weak_from_this(), control = control_, id] {
              static_cast<void>(control->PostTask(
                  [weak, id] {
                    if (auto core = weak.lock()) {
                      core->OnReadyWake(id);
                    }
                  },
                  absl::ZeroDuration()));
            });
      }
    }
    if (clock_started_ && !tick_armed_) {
      tick_armed_ = true;
      const uint64_t id = tick_id_;
      int64_t interval = std::max(options_.enqueue_ahead.InMicroseconds() / 4,
                                  kMinimumTickMicroseconds);
      for (const Track& track : tracks_) {
        if (track.software != nullptr) {
          const int64_t ahead =
              static_cast<int64_t>(options_.software_frames_ahead) *
              UnitOf(track);
          interval =
              std::min(interval, std::max(ahead / 4, kMinimumTickMicroseconds));
        }
      }
      static_cast<void>(control_->PostTask(
          [weak = weak_from_this(), id] {
            if (auto core = weak.lock()) {
              core->OnTick(id);
            }
          },
          absl::Microseconds(interval)));
    }
    ScheduleBoundaryWake();
  }

  MediaTime EndWakeTime() {
    const auto master = controller_.MasterTrack();
    const Track* track = master.has_value() ? Find(*master) : nullptr;
    if (track == nullptr || !track->OutputEnded() || !track->staged.empty()) {
      return MediaTime::Unknown();
    }
    return track->horizon;
  }

  void ScheduleBoundaryWake() {
    MediaTime next = MediaTime::Unknown();
    MediaTime rotation = MediaTime::Unknown();
    if (clock_started_) {
      next = EndWakeTime();
      if (feed_ != nullptr) {
        rotation = feed_->NextRotationTime();
      }
      if (rotation.is_finite() && (!next.is_finite() || rotation < next)) {
        next = rotation;
      }
    }
    if (next == boundary_wake_) {
      return;
    }
    boundary_wake_ = next;
    if (!next.is_finite()) {
      session_->WakeAt(next, {});
      return;
    }
    const auto wake = [weak = weak_from_this(), control = control_,
                       ticket = ticket_, next] {
      static_cast<void>(control->PostTask(
          [weak, ticket, next] {
            if (auto core = weak.lock(); core != nullptr &&
                                         core->ticket_ == ticket &&
                                         core->boundary_wake_ == next) {
              core->boundary_wake_ = MediaTime::Unknown();
              core->Update();
            }
          },
          absl::ZeroDuration()));
    };
    session_->WakeAt(next, wake);
    if (rotation == next && Clock() >= next) {
      wake();
    }
  }

  void OnReadyWake(uint32_t track_id) {
    Track* track = Find(track_id);
    if (track != nullptr) {
      track->wake_armed = false;
    }
    Update();
  }

  void OnTick(uint64_t id) {
    if (id != tick_id_) {
      return;
    }
    tick_armed_ = false;
    Update();
  }

  SeekTicket ticket_;
  std::shared_ptr<PlayerCallbacks> callbacks_;
  std::unique_ptr<SampleBufferSession> session_;
  std::shared_ptr<ControlTaskRunner> control_;
  SampleBufferPlayerOptions options_;
  std::function<bool(const StreamInfo&)> accepts_video_;
  std::vector<Track> tracks_;
  PresentationController controller_;
  std::unique_ptr<SampleBufferVideoFeed> feed_;
  std::shared_ptr<SoftwareRelay> relay_;
  uint64_t feed_ticket_ = 0;
  SampleBufferVideoFeedStats base_;
  uint64_t ignored_late_ = 0;
  uint64_t corrupted_ = 0;
  bool preserves_pitch_ = true;
  double minimum_audible_rate_ = 0.0;
  double maximum_audible_rate_ = 0.0;
  double applied_rate_ = 0.0;
  std::atomic<bool> playing_ = false;
  bool clock_started_ = false;
  bool tick_armed_ = false;
  uint64_t tick_id_ = 0;
  bool failed_ = false;
  bool stopped_ = false;
  MediaTime position_ = MediaTime::Zero();
  MediaTime generation_start_ = MediaTime::Zero();
  MediaTime boundary_wake_ = MediaTime::Unknown();
};

class SessionPlayback final : public PlaybackControl {
 public:
  explicit SessionPlayback(std::weak_ptr<Core> core) : core_(std::move(core)) {}

  [[nodiscard]] bool IsPlaying() const override {
    const std::shared_ptr<Core> core = core_.lock();
    return core != nullptr && core->IsPlaying();
  }
  void Pause() override { Request(PlaybackRequest::kPause); }
  void Resume() override { Request(PlaybackRequest::kResume); }

 private:
  void Request(PlaybackRequest request) {
    if (const std::shared_ptr<Core> core = core_.lock(); core != nullptr) {
      core->RequestPlayback(request);
    }
  }

  std::weak_ptr<Core> core_;
};

class SampleBufferPlayer final : public Player {
 public:
  explicit SampleBufferPlayer(std::shared_ptr<Core> core)
      : core_(std::move(core)) {}
  SampleBufferPlayer(const SampleBufferPlayer&) = delete;
  SampleBufferPlayer& operator=(const SampleBufferPlayer&) = delete;
  ~SampleBufferPlayer() override {
    static_cast<void>(core_->Stop());
    audio_session_.reset();
  }

  void AttachAudioSession(const AudioSessionConfig& config,
                          const AudioSessionFactory& factory, bool has_audio) {
    if (!has_audio || !factory) {
      return;
    }
    session_playback_ = std::make_unique<SessionPlayback>(core_);
    absl::StatusOr<std::unique_ptr<AudioSessionAttachment>> attached =
        factory(config, *session_playback_);
    if (attached.ok()) {
      audio_session_ = *std::move(attached);
    } else {
      session_playback_.reset();
    }
  }

  absl::Status SetAudioSessionSettings(
      const AudioSessionSettings& settings) override {
    if (audio_session_ != nullptr) {
      audio_session_->SetPolicy(settings.resume_after_interruption,
                                settings.pause_on_route_loss);
    }
    return absl::OkStatus();
  }

  absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                            std::span<const EncodedSample> samples) override {
    return core_->WriteSamples(ticket, track_id, samples);
  }
  absl::Status WriteFragment(SeekTicket ticket, uint32_t track_id,
                             const MediaFragment& fragment) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    static_cast<void>(fragment);
    return absl::InvalidArgumentError(
        "the sample-buffer player takes samples only");
  }
  absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) override {
    return core_->EndOfStream(ticket, track_id);
  }
  absl::Status Flush(SeekTicket ticket) override {
    return core_->Flush(ticket);
  }
  absl::Status Seek(SeekTicket ticket, MediaTime position) override {
    return core_->Seek(ticket, position);
  }
  absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) override {
    return core_->SetBounds(track_id, bounds);
  }
  absl::Status SetPlaybackRate(double rate) override {
    return core_->SetPlaybackRate(rate);
  }
  absl::Status SetPreservesPitch(bool preserves_pitch) override {
    return core_->SetPreservesPitch(preserves_pitch);
  }
  absl::Status SetVolume(double volume) override {
    return core_->SetVolume(volume);
  }
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override {
    return core_->GetSnapshot();
  }
  absl::StatusOr<std::optional<DecodedVideoFrame>> GetCurrentFrame(
      uint32_t track_id) const override {
    static_cast<void>(track_id);
    return absl::InvalidArgumentError(
        "the sample-buffer player presents video in punch-out mode");
  }
  absl::Status Stop() override { return core_->Stop(); }

  absl::Status Report(PortError error) {
    return core_->Report(std::move(error));
  }

 private:
  std::shared_ptr<Core> core_;
  std::unique_ptr<SessionPlayback> session_playback_;
  std::unique_ptr<AudioSessionAttachment> audio_session_;
};

absl::Status ValidateOptions(const SampleBufferPlayerOptions& options) {
  if (!options.enqueue_ahead.is_finite() ||
      options.enqueue_ahead < kMinimumEnqueueAhead ||
      options.enqueue_ahead > kMaximumEnqueueAhead ||
      !options.audio_preroll.is_finite() ||
      options.audio_preroll < TimeDelta::Zero() ||
      options.video_samples_per_grant == 0 ||
      options.audio_samples_per_grant == 0 ||
      options.software_frames_ahead == 0) {
    return absl::InvalidArgumentError("invalid player options");
  }
  return absl::OkStatus();
}

absl::Status ValidateConfig(
    const PlayerConfig& config,
    const std::shared_ptr<PlayerCallbacks>& callbacks,
    const SampleBufferPlayerDependencies& dependencies) {
  if (callbacks == nullptr || dependencies.session == nullptr ||
      dependencies.control == nullptr) {
    return absl::InvalidArgumentError("a player dependency is missing");
  }
  if (config.api_version != kApiVersion) {
    return absl::InvalidArgumentError("port contract version mismatch");
  }
  if (config.initial_ticket == 0) {
    return absl::InvalidArgumentError("the initial ticket must not be zero");
  }
  if (config.streams.empty()) {
    return absl::InvalidArgumentError("a player needs a stream");
  }
  if (config.input_mode != InputMode::kSamples) {
    return absl::UnimplementedError("the player takes samples only");
  }
  const bool has_video =
      std::ranges::any_of(config.streams, [](const StreamConfig& stream) {
        return stream.info.type() == StreamType::kVideo;
      });
  if (has_video && config.output_mode.has_value() &&
      *config.output_mode != OutputMode::kPunchOut) {
    return absl::UnimplementedError(
        "the sample-buffer player presents video in punch-out mode only");
  }
  if (!std::isfinite(config.minimum_audible_rate) ||
      !std::isfinite(config.maximum_audible_rate)) {
    return absl::InvalidArgumentError("the audible rate bounds must be finite");
  }
  return ValidateOptions(dependencies.options);
}

absl::Status CheckStream(const PlayerConfig& config, const StreamConfig& stream,
                         const std::vector<Track>& tracks) {
  const StreamType type = stream.info.type();
  if (std::ranges::any_of(tracks, [&stream](const Track& track) {
        return track.Id() == stream.info.track_id;
      })) {
    return absl::InvalidArgumentError("duplicate track identifier");
  }
  if (type == StreamType::kText) {
    return absl::UnimplementedError("text streams are rendered by the UI");
  }
  if (stream.encryption_scheme.has_value()) {
    return absl::UnimplementedError(
        "encrypted streams need the media key path");
  }
  if (type == StreamType::kVideo && config.output_mode.has_value() &&
      stream.output_mode != OutputMode::kPunchOut) {
    return absl::UnimplementedError(
        "the sample-buffer player presents video in punch-out mode only");
  }
  if (std::ranges::any_of(
          tracks, [type](const Track& track) { return track.type == type; })) {
    return absl::UnimplementedError(
        "one video and one audio stream are supported");
  }
  return absl::OkStatus();
}

}

bool SampleBufferPlayerKeepsPictureShape(const StreamInfo& from,
                                         const StreamInfo& to) {
  const auto rotation_of = [](const StreamInfo& info) {
    const auto* video = std::get_if<VideoInfo>(&info.format);
    return video != nullptr ? video->rotation : VideoRotation::kNone;
  };
  return PixelAspectRatioOf(from) == PixelAspectRatioOf(to) &&
         rotation_of(from) == rotation_of(to);
}

bool SampleBufferPlayerChangesInPlace(const StreamInfo& from,
                                      const StreamInfo& to) {
  if (from.type() != to.type()) {
    return false;
  }
  if (from.type() == StreamType::kVideo) {
    const auto carries_nal_units = [](CodecId codec) {
      return codec == CodecId::kH264 || codec == CodecId::kHevc;
    };
    return from.codec == to.codec ||
           (carries_nal_units(from.codec) && carries_nal_units(to.codec) &&
            !to.codec_config.empty());
  }
  return from.codec == to.codec &&
         (from.type() != StreamType::kAudio ||
          (from.aac_framing == to.aac_framing &&
           std::ranges::equal(from.codec_config.span(),
                              to.codec_config.span())));
}

absl::StatusOr<std::unique_ptr<Player>> CreateSampleBufferPlayer(
    const PlayerConfig& config, std::shared_ptr<PlayerCallbacks> callbacks,
    SampleBufferPlayerDependencies dependencies) {
  dependencies.options.enqueue_ahead =
      config.enqueue_ahead.value_or(dependencies.options.enqueue_ahead);
  if (absl::Status status = ValidateConfig(config, callbacks, dependencies);
      !status.ok()) {
    return status;
  }
  const SampleBufferPlayerOptions options = dependencies.options;
  std::vector<Track> tracks;
  std::vector<StreamFlowConfig> flow;
  for (const StreamConfig& stream : config.streams) {
    const StreamType type = stream.info.type();
    if (absl::Status status = CheckStream(config, stream, tracks);
        !status.ok()) {
      return status;
    }
    Track track;
    track.config = stream;
    track.type = type;
    if (type == StreamType::kVideo) {
      if (!dependencies.software_video_decoder) {
        absl::StatusOr<VideoFormatDescription> format =
            CreateVideoFormatDescription(stream.info);
        if (!format.ok()) {
          return format.status();
        }
        track.video_format = *std::move(format);
      }
      track.per_grant = options.video_samples_per_grant;
      flow.push_back({.track_id = stream.info.track_id,
                      .type = type,
                      .limits = {.preroll = TimeDelta::Zero(),
                                 .preroll_units = 1,
                                 .high_watermark = options.enqueue_ahead,
                                 .max_units = 0}});
    } else {
      absl::StatusOr<AudioFormatDescription> format =
          CreateAudioFormatDescription(stream.info);
      if (!format.ok()) {
        return format.status();
      }
      track.audio_format = *std::move(format);
      track.per_grant = options.audio_samples_per_grant;
      flow.push_back({.track_id = stream.info.track_id,
                      .type = type,
                      .limits = {.preroll = std::min(options.audio_preroll,
                                                     options.enqueue_ahead),
                                 .preroll_units = 0,
                                 .high_watermark = options.enqueue_ahead,
                                 .max_units = 0}});
    }
    tracks.push_back(std::move(track));
  }
  const bool has_video = std::ranges::any_of(tracks, [](const Track& track) {
    return track.type == StreamType::kVideo;
  });
  const bool has_audio = std::ranges::any_of(tracks, [](const Track& track) {
    return track.type == StreamType::kAudio;
  });
  if (has_video != (dependencies.session->Video() != nullptr) ||
      has_audio != (dependencies.session->Audio() != nullptr)) {
    return absl::InvalidArgumentError(
        "the session does not match the configured streams");
  }
  absl::StatusOr<PresentationController> controller =
      PresentationController::Create(std::move(flow), config.allow_preroll);
  if (!controller.ok()) {
    return controller.status();
  }
  const AudioSessionFactory audio_session =
      std::move(dependencies.audio_session);
  const SoftwareVideoDecoderFactory software =
      std::move(dependencies.software_video_decoder);
  auto core = std::make_shared<Core>(
      config.initial_ticket, std::move(callbacks), std::move(dependencies),
      std::move(tracks), *std::move(controller), config.preserves_pitch,
      config);
  if (absl::Status opened = core->Open(software); !opened.ok()) {
    static_cast<void>(core->Stop());
    return opened;
  }
  auto player = std::make_unique<SampleBufferPlayer>(std::move(core));
  player->AttachAudioSession(config.audio_session, audio_session, has_audio);
  return std::unique_ptr<Player>(std::move(player));
}

absl::Status InjectSampleBufferPlayerErrorForTesting(Player& player,
                                                     PortError error) {
  auto* const sample_player = dynamic_cast<SampleBufferPlayer*>(&player);
  if (sample_player == nullptr) {
    return absl::InvalidArgumentError("not a sample-buffer player");
  }
  return sample_player->Report(std::move(error));
}

}
