#include "penumbra/apple/avplayer_url_player.h"

#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/apple/avplayer_error.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra::apple {
namespace {

constexpr double kMinimumRate = 0.5;
constexpr double kMaximumRate = 2.0;
constexpr size_t kMaxPlayers = 2;
constexpr int32_t kMicrosTimescale = 1'000'000;
constexpr int64_t kEndToleranceMicros = 20'000;
constexpr int64_t kPollNanoseconds = 50'000'000;
constexpr std::string_view kAudioPrefix = "audio-";
constexpr std::string_view kTextPrefix = "text-";

MediaTime ToMediaTime(CMTime time) {
  if (!CMTIME_IS_NUMERIC(time)) {
    return MediaTime::Unknown();
  }
  const CMTime micros =
      CMTimeConvertScale(time, kMicrosTimescale, kCMTimeRoundingMethod_RoundHalfAwayFromZero);
  return MediaTime::FromMicroseconds(micros.value);
}

CMTime ToCMTime(MediaTime time) { return CMTimeMake(time.InMicroseconds(), kMicrosTimescale); }

std::string ToString(NSString* value) {
  const char* text = value.UTF8String;
  return text == nullptr ? std::string() : std::string(text);
}

void AppendError(NSError* error, AvPlayerErrorInfo& info) {
  int depth = 0;
  for (NSError* current = error; current != nil && depth < 8; ++depth) {
    info.chain.push_back({.domain = ToString(current.domain), .code = current.code});
    const id underlying = current.userInfo[NSUnderlyingErrorKey];
    current = [underlying isKindOfClass:[NSError class]] ? underlying : nil;
  }
}

AvPlayerErrorInfo DescribeError(NSError* error) {
  AvPlayerErrorInfo info;
  if (error != nil) {
    info.description = ToString(error.localizedDescription);
    AppendError(error, info);
  }
  return info;
}

}

class AvPlayerUrlPlayer::Lease {
 public:
  explicit Lease(std::shared_ptr<std::atomic<size_t>> active) : active_(std::move(active)) {
    active_->fetch_add(1);
  }
  Lease(const Lease&) = delete;
  Lease& operator=(const Lease&) = delete;
  ~Lease() { active_->fetch_sub(1); }

 private:
  std::shared_ptr<std::atomic<size_t>> active_;
};

class AvPlayerUrlPlayer::Impl : public std::enable_shared_from_this<Impl> {
 public:
  Impl(const UrlPlayerConfig& config, std::shared_ptr<PlayerCallbacks> callbacks, NSURL* url)
      : callbacks_(std::move(callbacks)),
        ticket_(config.initial_ticket),
        requested_rate_(config.playback_rate),
        preserves_pitch_(config.preserves_pitch),
        start_position_(config.start_position),
        ceiling_(config.video_ceiling) {
    queue_ = dispatch_queue_create("lux.avplayer.url", DISPATCH_QUEUE_SERIAL);
    item_ = [AVPlayerItem playerItemWithURL:url];
    item_.automaticallyHandlesInterstitialEvents = NO;
    player_ = [AVPlayer playerWithPlayerItem:item_];
    player_.allowsExternalPlayback = NO;
    layer_ = [AVPlayerLayer playerLayerWithPlayer:player_];
    layer_.videoGravity = AVLayerVideoGravityResizeAspect;
    layer_.hidden = YES;
    ApplyItemSettings();
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
  ~Impl() { Teardown(); }

  void Start() {
    const std::weak_ptr<Impl> weak = weak_from_this();
    {
      const std::scoped_lock lock(mutex_);
      started_ = true;
      if (start_position_.is_finite()) {
        BeginSeekLocked(
            MediaTime::FromMicroseconds(std::max<int64_t>(0, start_position_.InMicroseconds())),
            false);
      }
    }
    timer_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue_);
    dispatch_source_set_timer(timer_, dispatch_time(DISPATCH_TIME_NOW, 0), kPollNanoseconds,
                              kPollNanoseconds / 10);
    dispatch_source_set_event_handler(timer_, ^{
      if (auto self = weak.lock()) {
        self->Evaluate();
      }
    });
    dispatch_resume(timer_);
  }

  absl::StatusOr<UrlMediaDescription> GetMediaDescription() const {
    const std::scoped_lock lock(mutex_);
    if (!described_) {
      return absl::UnavailableError("the media has not been described yet");
    }
    return description_;
  }

  absl::Status Seek(SeekTicket ticket, MediaTime position, bool fast) {
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    if (ticket <= ticket_) {
      return absl::InvalidArgumentError("the seek ticket must increase");
    }
    if (!position.is_finite()) {
      return absl::InvalidArgumentError("the seek position must be finite");
    }
    ticket_ = ticket;
    BeginSeekLocked(ClampLocked(position), fast);
    return absl::OkStatus();
  }

  absl::Status SetBounds(OutputBounds bounds) {
    if (bounds.width < 0 || bounds.height < 0) {
      return absl::InvalidArgumentError("the bounds extent must not be negative");
    }
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    layer_.frame = CGRectMake(bounds.x, bounds.y, bounds.width, bounds.height);
    layer_.zPosition = bounds.z_order;
    layer_.hidden = bounds.width == 0 || bounds.height == 0;
    [CATransaction commit];
    return absl::OkStatus();
  }

  absl::Status SelectTrack(std::string_view id, bool audio) {
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    if (!described_) {
      return absl::FailedPreconditionError("the media has not been described yet");
    }
    AVMediaSelectionGroup* const group = audio ? audio_group_ : legible_group_;
    if (id.empty() && !audio) {
      if (group != nil) {
        [item_ selectMediaOption:nil inMediaSelectionGroup:group];
      }
      PostSoon();
      return absl::OkStatus();
    }
    const std::string_view prefix = audio ? kAudioPrefix : kTextPrefix;
    if (group == nil || !id.starts_with(prefix)) {
      return absl::NotFoundError(absl::StrCat("no track ", id));
    }
    size_t index = 0;
    const std::string_view digits = id.substr(prefix.size());
    if (digits.empty() || digits.size() > 6 ||
        !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) {
      return absl::NotFoundError(absl::StrCat("no track ", id));
    }
    for (const char c : digits) {
      index = (index * 10) + static_cast<size_t>(c - '0');
    }
    if (index >= group.options.count) {
      return absl::NotFoundError(absl::StrCat("no track ", id));
    }
    [item_ selectMediaOption:group.options[index] inMediaSelectionGroup:group];
    PostSoon();
    return absl::OkStatus();
  }

  absl::Status SetVideoCeiling(const std::optional<VideoCeiling>& ceiling) {
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    ceiling_ = ceiling;
    ApplyItemSettings();
    return absl::OkStatus();
  }

  absl::Status SetPlaybackRate(double rate) {
    if (!std::isfinite(rate) || rate < 0.0) {
      return absl::InvalidArgumentError("the playback rate must be finite and not negative");
    }
    if (rate > 0.0 && (rate < kMinimumRate || rate > kMaximumRate)) {
      return absl::UnimplementedError("the playback rate is outside the supported range");
    }
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    requested_rate_ = rate;
    rate_applied_ = false;
    if (rate == 0.0 || phase_ == Phase::kPresenting) {
      player_.rate = static_cast<float>(rate);
      rate_applied_ = rate > 0.0;
    }
    PostSoon();
    return absl::OkStatus();
  }

  absl::Status SetPreservesPitch(bool preserves_pitch) {
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    preserves_pitch_ = preserves_pitch;
    ApplyItemSettings();
    return absl::OkStatus();
  }

  absl::Status SetVolume(double volume) {
    if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
      return absl::InvalidArgumentError("the volume must be between 0 and 1");
    }
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    player_.volume = static_cast<float>(volume);
    return absl::OkStatus();
  }

  absl::StatusOr<PlaybackSnapshot> GetSnapshot() const {
    const std::scoped_lock lock(mutex_);
    if (absl::Status status = CheckRunningLocked(); !status.ok()) {
      return status;
    }
    PlaybackSnapshot snapshot;
    if (seeking_) {
      snapshot.media_time = seek_target_;
    } else if (described_) {
      snapshot.media_time = ToMediaTime(player_.currentTime);
    } else if (start_position_.is_finite()) {
      snapshot.media_time = start_position_;
    }
    return snapshot;
  }

  absl::Status Stop() {
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_) {
        return absl::OkStatus();
      }
      stopped_ = true;
      Teardown();
    }
    dispatch_sync(queue_, ^{
                  });
    return absl::OkStatus();
  }

  const void* VideoLayer() const { return (__bridge const void*)layer_; }

 private:
  enum class Phase { kPrerolling, kReady, kPresenting, kStarved, kEnded };

  void Post() {
    const std::weak_ptr<Impl> weak = weak_from_this();
    dispatch_async(queue_, ^{
      if (auto self = weak.lock()) {
        self->Evaluate();
      }
    });
  }

  void PostSoon() { Post(); }

  absl::Status CheckRunningLocked() const {
    if (stopped_) {
      return absl::FailedPreconditionError("the URL player is stopped");
    }
    return absl::OkStatus();
  }

  void ApplyItemSettings() {
    item_.audioTimePitchAlgorithm =
        preserves_pitch_ ? AVAudioTimePitchAlgorithmSpectral : AVAudioTimePitchAlgorithmVarispeed;
    if (ceiling_.has_value()) {
      item_.preferredMaximumResolution = CGSizeMake(ceiling_->width, ceiling_->height);
      item_.preferredPeakBitRate = static_cast<double>(ceiling_->bitrate);
    } else {
      item_.preferredMaximumResolution = CGSizeMake(0, 0);
      item_.preferredPeakBitRate = 0;
    }
  }

  MediaTime ClampLocked(MediaTime position) const {
    int64_t micros = std::max<int64_t>(0, position.InMicroseconds());
    if (described_ && description_.timeline.seekable.has_value()) {
      const TimeRange& range = *description_.timeline.seekable;
      micros = std::max(micros, range.start.InMicroseconds());
      if (range.end.is_finite()) {
        micros = std::min(micros, range.end.InMicroseconds());
      }
    }
    return MediaTime::FromMicroseconds(micros);
  }

  void BeginSeekLocked(MediaTime target, bool fast) {
    phase_ = Phase::kPrerolling;
    seeking_ = true;
    seek_target_ = target;
    rate_applied_ = false;
    const uint64_t generation = ++seek_generation_;
    player_.rate = 0.0F;
    const CMTime tolerance = fast ? kCMTimePositiveInfinity : kCMTimeZero;
    const std::weak_ptr<Impl> weak = weak_from_this();
    [player_ seekToTime:ToCMTime(target)
          toleranceBefore:tolerance
           toleranceAfter:tolerance
        completionHandler:^(BOOL finished) {
          if (auto self = weak.lock()) {
            dispatch_async(self->queue_, ^{
              self->OnSeekFinished(generation, finished);
            });
          }
        }];
  }

  void OnSeekFinished(uint64_t generation, bool finished) {
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_ || generation != seek_generation_ || !finished) {
        return;
      }
      seeking_ = false;
    }
    Evaluate();
  }

  template <typename Detail>
  void Push(std::vector<PlayerEvent>& events, Detail detail) const {
    events.push_back({.ticket = ticket_, .detail = std::move(detail)});
  }

  void Deliver(std::vector<PlayerEvent> events) {
    for (auto& event : events) {
      static_cast<void>(callbacks_->OnEvent(std::move(event)));
    }
  }

  void Evaluate() {
    std::vector<PlayerEvent> events;
    bool load_groups = false;
    {
      const std::scoped_lock lock(mutex_);
      if (!started_ || stopped_ || failed_) {
        return;
      }
      const AVPlayerItemStatus status = item_.status;
      if (status == AVPlayerItemStatusFailed) {
        failed_ = true;
        Push(events, MapAvPlayerError(DescribeError(item_.error), ever_ready_));
      } else if (status == AVPlayerItemStatusReadyToPlay) {
        if (!described_) {
          load_groups = !describing_;
          describing_ = true;
        } else {
          RefreshDescriptionLocked(events);
          AdvanceLocked(events);
        }
      }
    }
    if (load_groups) {
      LoadGroups();
    }
    Deliver(std::move(events));
  }

  void LoadGroups() {
    const std::weak_ptr<Impl> weak = weak_from_this();
    AVAsset* const asset = item_.asset;
    const dispatch_group_t group = dispatch_group_create();
    __block AVMediaSelectionGroup* audio = nil;
    __block AVMediaSelectionGroup* legible = nil;
    dispatch_group_enter(group);
    [asset
        loadMediaSelectionGroupForMediaCharacteristic:AVMediaCharacteristicAudible
                                    completionHandler:^(AVMediaSelectionGroup* loaded, NSError*) {
                                      audio = loaded;
                                      dispatch_group_leave(group);
                                    }];
    dispatch_group_enter(group);
    [asset
        loadMediaSelectionGroupForMediaCharacteristic:AVMediaCharacteristicLegible
                                    completionHandler:^(AVMediaSelectionGroup* loaded, NSError*) {
                                      legible = loaded;
                                      dispatch_group_leave(group);
                                    }];
    dispatch_group_notify(group, queue_, ^{
      if (auto self = weak.lock()) {
        self->FinishDescribing(audio, legible);
      }
    });
  }

  void FinishDescribing(AVMediaSelectionGroup* audio, AVMediaSelectionGroup* legible) {
    std::vector<PlayerEvent> events;
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_ || failed_) {
        return;
      }
      audio_group_ = audio;
      legible_group_ = legible;
      description_ = BuildDescriptionLocked();
      described_ = true;
      Push(events, MediaChanged{});
      AdvanceLocked(events);
    }
    Deliver(std::move(events));
  }

  void RefreshDescriptionLocked(std::vector<PlayerEvent>& events) {
    UrlMediaDescription fresh = BuildDescriptionLocked();
    if (!(fresh == description_)) {
      description_ = std::move(fresh);
      Push(events, MediaChanged{});
    }
  }

  std::vector<UrlTrack> TracksLocked(AVMediaSelectionGroup* group, std::string_view prefix) const {
    std::vector<UrlTrack> tracks;
    if (group == nil) {
      return tracks;
    }
    AVMediaSelectionOption* const selected =
        [item_.currentMediaSelection selectedMediaOptionInMediaSelectionGroup:group];
    NSArray<AVMediaSelectionOption*>* const options = group.options;
    for (NSUInteger index = 0; index < options.count; ++index) {
      AVMediaSelectionOption* const option = options[index];
      UrlTrack track;
      track.id = absl::StrCat(prefix, index);
      track.label = ToString(option.displayName);
      track.language = ToString(option.extendedLanguageTag);
      track.descriptive =
          [option hasMediaCharacteristic:AVMediaCharacteristicDescribesVideoForAccessibility];
      track.selected = selected != nil && [option isEqual:selected];
      tracks.push_back(std::move(track));
    }
    return tracks;
  }

  UrlMediaDescription BuildDescriptionLocked() const {
    UrlMediaDescription description;
    const CMTime duration = item_.duration;
    description.live = CMTIME_IS_INDEFINITE(duration);
    description.timeline.duration =
        description.live ? MediaTime::Infinite() : ToMediaTime(duration);
    NSArray<NSValue*>* const seekable = item_.seekableTimeRanges;
    if (seekable.count > 0) {
      const CMTimeRange first = seekable.firstObject.CMTimeRangeValue;
      const CMTimeRange last = seekable.lastObject.CMTimeRangeValue;
      description.timeline.seekable =
          TimeRange{.start = ToMediaTime(first.start), .end = ToMediaTime(CMTimeRangeGetEnd(last))};
    } else if (!description.live && description.timeline.duration.is_finite()) {
      description.timeline.seekable =
          TimeRange{.start = MediaTime::Zero(), .end = description.timeline.duration};
    }
    NSArray<NSValue*>* const loaded = item_.loadedTimeRanges;
    for (NSUInteger index = 0; index < loaded.count; ++index) {
      const CMTimeRange range = loaded[index].CMTimeRangeValue;
      const MediaTime start = ToMediaTime(range.start);
      const MediaTime end = ToMediaTime(CMTimeRangeGetEnd(range));
      if (!start.is_finite() || !end.is_finite() || !(start < end)) {
        continue;
      }
      if (!description.buffered.empty() && !(description.buffered.back().end < start)) {
        description.buffered.back().end = std::max(description.buffered.back().end, end);
      } else {
        description.buffered.push_back({.start = start, .end = end});
      }
    }
    description.audio_tracks = TracksLocked(audio_group_, kAudioPrefix);
    description.text_tracks = TracksLocked(legible_group_, kTextPrefix);
    const CGSize size = item_.presentationSize;
    description.video_width = static_cast<int32_t>(std::lround(size.width));
    description.video_height = static_cast<int32_t>(std::lround(size.height));
    NSDate* const date = item_.currentDate;
    const MediaTime now = ToMediaTime(item_.currentTime);
    if (date != nil && now.is_finite()) {
      const double zero_millis = std::round((date.timeIntervalSince1970 * 1000.0) -
                                            (static_cast<double>(now.InMicroseconds()) / 1000.0));
      description.zero_date_unix_micros = static_cast<int64_t>(zero_millis) * 1000;
    }
    return description;
  }

  bool AtEndLocked() const {
    const MediaTime duration = description_.timeline.duration;
    const MediaTime now = ToMediaTime(player_.currentTime);
    return !description_.live && duration.is_finite() && now.is_finite() &&
           now.InMicroseconds() + kEndToleranceMicros >= duration.InMicroseconds();
  }

  void EndLocked(std::vector<PlayerEvent>& events) {
    MoveToLocked(Phase::kEnded, PlayerState::kEndOfStream, events);
  }

  bool PlayableLocked() const { return item_.playbackLikelyToKeepUp || item_.playbackBufferFull; }

  void HoldClockLocked() { held_position_ = ToMediaTime(player_.currentTime); }

  void MoveToLocked(Phase phase, PlayerState state, std::vector<PlayerEvent>& events) {
    phase_ = phase;
    if (phase == Phase::kReady) {
      HoldClockLocked();
    }
    Push(events, StateChanged{.state = state, .track_id = std::nullopt});
  }

  bool StepPrerollingLocked(std::vector<PlayerEvent>& events) {
    if (seeking_ || !PlayableLocked()) {
      return false;
    }
    ever_ready_ = true;
    MoveToLocked(Phase::kReady, PlayerState::kReady, events);
    return true;
  }

  bool StepReadyLocked(AVPlayerTimeControlStatus control, std::vector<PlayerEvent>& events) {
    if (requested_rate_ <= 0.0) {
      return false;
    }
    if (!rate_applied_) {
      rate_applied_ = true;
      HoldClockLocked();
      player_.rate = static_cast<float>(requested_rate_);
      return true;
    }
    if (control == AVPlayerTimeControlStatusPaused && AtEndLocked()) {
      EndLocked(events);
      return false;
    }
    if (control != AVPlayerTimeControlStatusPlaying ||
        ToMediaTime(player_.currentTime) == held_position_) {
      return false;
    }
    MoveToLocked(Phase::kPresenting, PlayerState::kPresenting, events);
    return true;
  }

  bool StepPresentingLocked(AVPlayerTimeControlStatus control, std::vector<PlayerEvent>& events) {
    if (control == AVPlayerTimeControlStatusPaused && requested_rate_ > 0.0 && AtEndLocked()) {
      EndLocked(events);
      return false;
    }
    if (requested_rate_ == 0.0 || control == AVPlayerTimeControlStatusPaused) {
      MoveToLocked(Phase::kReady, PlayerState::kReady, events);
      return true;
    }
    if (control == AVPlayerTimeControlStatusWaitingToPlayAtSpecifiedRate && !PlayableLocked()) {
      MoveToLocked(Phase::kStarved, PlayerState::kStarved, events);
    }
    return false;
  }

  bool StepStarvedLocked(AVPlayerTimeControlStatus control, std::vector<PlayerEvent>& events) {
    if (requested_rate_ == 0.0 || PlayableLocked() || control == AVPlayerTimeControlStatusPlaying) {
      MoveToLocked(Phase::kReady, PlayerState::kReady, events);
      return true;
    }
    return false;
  }

  void AdvanceLocked(std::vector<PlayerEvent>& events) {
    constexpr int kMaxSteps = 4;
    for (int step = 0; step < kMaxSteps; ++step) {
      const AVPlayerTimeControlStatus control = player_.timeControlStatus;
      bool again = false;
      switch (phase_) {
        case Phase::kPrerolling:
          again = StepPrerollingLocked(events);
          break;
        case Phase::kReady:
          again = StepReadyLocked(control, events);
          break;
        case Phase::kPresenting:
          again = StepPresentingLocked(control, events);
          break;
        case Phase::kStarved:
          again = StepStarvedLocked(control, events);
          break;
        case Phase::kEnded:
          break;
      }
      if (!again) {
        return;
      }
    }
  }

  void Teardown() {
    if (torn_down_) {
      return;
    }
    torn_down_ = true;
    if (timer_ != nil) {
      dispatch_source_cancel(timer_);
    }
    [player_ pause];
    layer_.player = nil;
    [layer_ removeFromSuperlayer];
    [player_ replaceCurrentItemWithPlayerItem:nil];
  }

  const std::shared_ptr<PlayerCallbacks> callbacks_;
  dispatch_queue_t queue_;
  AVPlayerItem* item_ = nil;
  AVPlayer* player_ = nil;
  AVPlayerLayer* layer_ = nil;
  dispatch_source_t timer_ = nil;

  mutable std::mutex mutex_;
  SeekTicket ticket_;
  double requested_rate_;
  bool preserves_pitch_;
  MediaTime start_position_;
  std::optional<VideoCeiling> ceiling_;
  Phase phase_ = Phase::kPrerolling;
  bool started_ = false;
  bool stopped_ = false;
  bool torn_down_ = false;
  bool failed_ = false;
  bool describing_ = false;
  bool described_ = false;
  bool ever_ready_ = false;
  bool rate_applied_ = false;
  MediaTime held_position_ = MediaTime::Unknown();
  bool seeking_ = false;
  MediaTime seek_target_ = MediaTime::Unknown();
  uint64_t seek_generation_ = 0;
  AVMediaSelectionGroup* audio_group_ = nil;
  AVMediaSelectionGroup* legible_group_ = nil;
  UrlMediaDescription description_;
};

AvPlayerUrlPlayer::AvPlayerUrlPlayer(std::shared_ptr<Impl> impl, std::unique_ptr<Lease> lease)
    : impl_(std::move(impl)), lease_(std::move(lease)) {}

AvPlayerUrlPlayer::~AvPlayerUrlPlayer() { static_cast<void>(impl_->Stop()); }

absl::StatusOr<UrlMediaDescription> AvPlayerUrlPlayer::GetMediaDescription() const {
  return impl_->GetMediaDescription();
}

absl::Status AvPlayerUrlPlayer::Seek(SeekTicket ticket, MediaTime position) {
  return impl_->Seek(ticket, position, false);
}

absl::Status AvPlayerUrlPlayer::FastSeek(SeekTicket ticket, MediaTime position) {
  return impl_->Seek(ticket, position, true);
}

absl::Status AvPlayerUrlPlayer::SetBounds(OutputBounds bounds) { return impl_->SetBounds(bounds); }

absl::Status AvPlayerUrlPlayer::SelectAudioTrack(std::string_view id) {
  return impl_->SelectTrack(id, true);
}

absl::Status AvPlayerUrlPlayer::SelectTextTrack(std::string_view id) {
  return impl_->SelectTrack(id, false);
}

absl::Status AvPlayerUrlPlayer::SetVideoCeiling(const std::optional<VideoCeiling>& ceiling) {
  return impl_->SetVideoCeiling(ceiling);
}

absl::Status AvPlayerUrlPlayer::SetPlaybackRate(double rate) {
  return impl_->SetPlaybackRate(rate);
}

absl::Status AvPlayerUrlPlayer::SetPreservesPitch(bool preserves_pitch) {
  return impl_->SetPreservesPitch(preserves_pitch);
}

absl::Status AvPlayerUrlPlayer::SetVolume(double volume) { return impl_->SetVolume(volume); }

absl::StatusOr<PlaybackSnapshot> AvPlayerUrlPlayer::GetSnapshot() const {
  return impl_->GetSnapshot();
}

absl::Status AvPlayerUrlPlayer::Stop() { return impl_->Stop(); }

const void* AvPlayerUrlPlayer::VideoLayer() const { return impl_->VideoLayer(); }

AvPlayerUrlPlayerProvider::AvPlayerUrlPlayerProvider()
    : active_(std::make_shared<std::atomic<size_t>>(0)) {}

AvPlayerUrlPlayerProvider::~AvPlayerUrlPlayerProvider() = default;

absl::StatusOr<UrlPlayerCapabilities> AvPlayerUrlPlayerProvider::GetUrlPlayerCapabilities() const {
  UrlPlayerCapabilities capabilities;
  capabilities.supported = true;
  capabilities.protocols.hls = true;
  capabilities.features.audio_selection = true;
  capabilities.features.text_selection = true;
  capabilities.features.video_ceiling = true;
  capabilities.features.pitch_control = true;
  capabilities.features.fast_seek = true;
  capabilities.features.wall_clock = true;
  capabilities.minimum_rate = kMinimumRate;
  capabilities.maximum_rate = kMaximumRate;
  capabilities.max_players = kMaxPlayers;
  return capabilities;
}

absl::StatusOr<std::unique_ptr<UrlPlayer>> AvPlayerUrlPlayerProvider::CreateUrlPlayer(
    UrlPlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) {
  if (config.api_version != kApiVersion) {
    return absl::InvalidArgumentError("the URL player configuration has the wrong API version");
  }
  if (config.initial_ticket == 0 || config.url.empty() || callbacks == nullptr ||
      !std::isfinite(config.playback_rate) || config.playback_rate < 0.0) {
    return absl::InvalidArgumentError("the URL player configuration is invalid");
  }
  if (config.allow_external_playback) {
    return absl::UnimplementedError("the URL player has no external playback");
  }
  if (config.present_interstitials) {
    return absl::UnimplementedError("the URL player cannot present and report interstitials");
  }
  if (config.playback_rate > 0.0 &&
      (config.playback_rate < kMinimumRate || config.playback_rate > kMaximumRate)) {
    return absl::UnimplementedError("the playback rate is outside the supported range");
  }
  NSString* const text = [NSString stringWithUTF8String:config.url.c_str()];
  NSURL* const url = text == nil ? nil : [NSURL URLWithString:text];
  if (url == nil) {
    return absl::InvalidArgumentError("the URL cannot be parsed");
  }
  const size_t active = active_->load();
  if (active >= kMaxPlayers) {
    return absl::ResourceExhaustedError("the URL player limit is reached");
  }
  auto lease = std::make_unique<AvPlayerUrlPlayer::Lease>(active_);
  auto impl =
      std::make_shared<AvPlayerUrlPlayer::Impl>(std::move(config), std::move(callbacks), url);
  impl->Start();
  return std::unique_ptr<UrlPlayer>(
      std::make_unique<AvPlayerUrlPlayer>(std::move(impl), std::move(lease)));
}

}
