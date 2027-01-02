#include "penumbra/android/audio_sink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

constexpr int64_t kNanosecondsPerMicrosecond = 1'000;
constexpr int64_t kMicrosecondsPerSecond = 1'000'000;
constexpr uint32_t kForwardHeadLimit = std::numeric_limits<int32_t>::max();
constexpr TimeDelta kTick = TimeDelta::FromMilliseconds(10);
constexpr TimeDelta kRetryDelay = TimeDelta::FromMilliseconds(100);
constexpr int64_t kSilenceChunks = 4;
constexpr int32_t kStartPatienceTicks = 20;

}

AndroidAudioSink::AndroidAudioSink(std::shared_ptr<AudioTrackPlatform> platform,
                                   std::unique_ptr<AudioPacer> pacer)
    : platform_(std::move(platform)), pacer_(std::move(pacer)) {}

AndroidAudioSink::~AndroidAudioSink() { static_cast<void>(Stop()); }

absl::Status AndroidAudioSink::Start(AudioInfo format,
                                     std::shared_ptr<AudioSource> audio) {
  {
    const std::scoped_lock lock(mutex_);
    if (started_ || stopped_) {
      return absl::FailedPreconditionError(
          "the audio sink is already started or stopped");
    }
    if (audio == nullptr) {
      return absl::InvalidArgumentError("an audio sink needs an audio source");
    }
    if (format.sample_format != SampleFormat::kF32) {
      return absl::UnimplementedError(
          "the Android audio sink plays interleaved 32-bit float samples");
    }
    if (format.sample_rate < kChunksPerSecond || format.channel_count < 1 ||
        format.channel_count > kMaxChannels) {
      return absl::InvalidArgumentError("unsupported audio output format");
    }
    format_ = format;
    source_ = std::move(audio);
    if (const absl::Status opened = Open(); !opened.ok()) {
      Retire(false);
      source_.reset();
      return opened;
    }
    started_ = true;
  }
  pacer_->Start([this] { return Pump(); });
  return absl::OkStatus();
}

absl::StatusOr<TimeDelta> AndroidAudioSink::GetOutputLatency() const {
  const std::scoped_lock lock(mutex_);
  return latency_;
}

absl::Status AndroidAudioSink::Stop() {
  {
    const std::scoped_lock lock(mutex_);
    stopped_ = true;
    if (!started_) {
      return absl::OkStatus();
    }
    started_ = false;
  }
  pacer_->Stop();
  const std::scoped_lock lock(mutex_);
  Retire(false);
  source_.reset();
  return absl::OkStatus();
}

absl::Status AndroidAudioSink::Flush() {
  const std::scoped_lock lock(mutex_);
  if (!started_) {
    return absl::FailedPreconditionError("the audio sink is not started");
  }
  Retire(false);
  return absl::OkStatus();
}

std::optional<uint64_t> AndroidAudioSink::GetUnderrunCount() const {
  const std::scoped_lock lock(mutex_);
  return retired_underruns_ + track_underruns_;
}

int64_t AndroidAudioSink::Reopens() const {
  const std::scoped_lock lock(mutex_);
  return reopens_;
}

TimeDelta AndroidAudioSink::Pump() {
  const std::scoped_lock lock(mutex_);
  if (!started_) {
    return kTick;
  }
  if (track_ != nullptr && track_->TakeRouteChange()) {
    Recover();
  }
  if (track_ == nullptr) {
    if (!Open().ok()) {
      Retire(true);
      return kRetryDelay;
    }
    return kTick;
  }
  UpdatePosition();
  idle_ticks_ = std::min(idle_ticks_ + 1, kStartPatienceTicks);
  if (!Fill()) {
    Recover();
    return kRetryDelay;
  }
  track_underruns_ =
      static_cast<uint64_t>(std::max<int64_t>(track_->Underruns(), 0));
  return kTick;
}

absl::Status AndroidAudioSink::Open() {
  auto track = platform_->CreateTrack({.sample_rate = format_.sample_rate,
                                       .channel_count = format_.channel_count});
  if (!track.ok()) {
    return track.status();
  }
  track_ = *std::move(track);
  last_head_ = track_->PlaybackHead();
  if (!Fill()) {
    return absl::UnavailableError("the audio track refused its first samples");
  }
  return track_->Play();
}

void AndroidAudioSink::Retire(bool replay) {
  std::vector<float> unplayed;
  if (replay) {
    const int64_t from = std::clamp(presented_, history_start_, written_);
    const auto skip = static_cast<size_t>(from - history_start_) * Channels();
    unplayed.assign(history_.begin() + static_cast<std::ptrdiff_t>(
                                           std::min(skip, history_.size())),
                    history_.end());
    unplayed.insert(
        unplayed.end(),
        pending_.begin() + static_cast<std::ptrdiff_t>(pending_offset_),
        pending_.end());
  }
  pending_ = std::move(unplayed);
  pending_offset_ = 0;
  history_.clear();
  history_start_ = 0;
  written_ = 0;
  head_ = 0;
  last_head_ = 0;
  presented_ = 0;
  stamp_.reset();
  idle_ticks_ = 0;
  has_audio_ = !pending_.empty();
  latency_ = TimeDelta::Unknown();
  retired_underruns_ += track_underruns_;
  track_underruns_ = 0;
  track_.reset();
}

void AndroidAudioSink::Recover() {
  ++reopens_;
  Retire(true);
}

void AndroidAudioSink::UpdatePosition() {
  const uint32_t raw = track_->PlaybackHead();
  const uint32_t advance = raw - last_head_;
  if (advance <= kForwardHeadLimit) {
    head_ = std::min(head_ + static_cast<int64_t>(advance), written_);
    last_head_ = raw;
  }
  if (const auto stamp = track_->Timestamp();
      stamp.has_value() && stamp->frames > 0) {
    stamp_ = stamp;
  }
  int64_t estimate = head_;
  if (stamp_.has_value()) {
    const int64_t elapsed_us =
        std::max<int64_t>(platform_->NowNanoseconds() - stamp_->nanoseconds,
                          0) /
        kNanosecondsPerMicrosecond;
    estimate = stamp_->frames +
               (elapsed_us * format_.sample_rate / kMicrosecondsPerSecond);
  }
  presented_ = std::clamp<int64_t>(estimate, 0, head_);
  if (presented_ > history_start_) {
    const auto played =
        std::min(static_cast<size_t>(presented_ - history_start_) * Channels(),
                 history_.size());
    history_.erase(history_.begin(),
                   history_.begin() + static_cast<std::ptrdiff_t>(played));
    history_start_ = presented_;
  }
}

bool AndroidAudioSink::ReadChunk(int64_t frames) {
  pending_.assign(static_cast<size_t>(frames) * Channels(), 0.0F);
  pending_offset_ = 0;
  const size_t bytes = source_->Read(
      std::span<uint8_t>(reinterpret_cast<uint8_t*>(pending_.data()),
                         pending_.size() * sizeof(float)));
  const size_t samples = bytes / (sizeof(float) * Channels()) * Channels();
  if (samples > 0) {
    pending_.resize(samples);
    idle_ticks_ = 0;
    has_audio_ = true;
    latency_ = TimeDelta::FromMicroseconds(
        (written_ - presented_) * kMicrosecondsPerSecond / format_.sample_rate);
    return true;
  }
  const bool stuck_before_start =
      has_audio_ && head_ == 0 && idle_ticks_ >= kStartPatienceTicks;
  const int64_t silence =
      kSilenceChunks * (format_.sample_rate / kChunksPerSecond);
  if (stuck_before_start || written_ - head_ < silence) {
    return true;
  }
  pending_.clear();
  return false;
}

bool AndroidAudioSink::Fill() {
  const int64_t chunk = format_.sample_rate / kChunksPerSecond;
  const int64_t capacity = std::max<int64_t>(track_->BufferFrames(), chunk);
  while (true) {
    if (pending_offset_ >= pending_.size()) {
      const int64_t room = capacity - (written_ - head_);
      if (room <= 0 || !ReadChunk(std::min(room, chunk))) {
        return true;
      }
    }
    const std::span<const float> rest =
        std::span<const float>(pending_).subspan(pending_offset_);
    const absl::StatusOr<int32_t> accepted = track_->Write(rest);
    if (!accepted.ok()) {
      return false;
    }
    if (*accepted <= 0) {
      return true;
    }
    const size_t samples =
        std::min(static_cast<size_t>(*accepted) * Channels(), rest.size());
    history_.insert(history_.end(), rest.begin(),
                    rest.begin() + static_cast<std::ptrdiff_t>(samples));
    written_ += static_cast<int64_t>(samples / Channels());
    pending_offset_ += samples;
  }
}

}
