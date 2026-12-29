#include "penumbra/reference_player/audio_ring.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "penumbra/interface/evidence.h"
#include "penumbra/interface/evidence_records.h"
#include "penumbra/interface/media_time.h"

namespace penumbra {
namespace {

constexpr int64_t kUnknownSegmentTime = std::numeric_limits<int64_t>::min();
constexpr int32_t kFadeMilliseconds = 5;
constexpr double kRateChangeTolerance = 1e-3;
constexpr double kFrameTolerance = 1e-6;
constexpr uint64_t kTruncationStep = uint64_t{1} << 48;
constexpr uint64_t kFrameMask = kTruncationStep - 1;

static_assert(std::atomic<int64_t>::is_always_lock_free);
static_assert(std::atomic<uint64_t>::is_always_lock_free);
static_assert(std::atomic<double>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

}

AudioRing::AudioRing(size_t channels, size_t capacity_frames,
                     int32_t sample_rate, bool paused,
                     std::function<int64_t()> monotonic_micros,
                     AudioRecording recording)
    : channels_(std::max<size_t>(channels, 1)),
      sample_rate_(std::max(sample_rate, 0)),
      capacity_frames_(std::max<size_t>(capacity_frames, 1)),
      fade_frames_(std::max<size_t>(
          1, static_cast<size_t>(std::max(sample_rate, 0)) *
                 static_cast<size_t>(kFadeMilliseconds) / 1000)),
      monotonic_micros_(std::move(monotonic_micros)),
      samples_(channels_ * capacity_frames_),
      segments_(kSegmentSlots),
      recording_(std::move(recording)),
      paused_(paused),
      gain_(paused ? 0.0F : 1.0F) {}

size_t AudioRing::Push(std::span<const float> samples, MediaTime start,
                       double media_microseconds_per_frame, uint64_t ticket,
                       bool silence) {
  const size_t frames = samples.size() / channels_;
  const uint64_t head = head_.load(std::memory_order_relaxed);
  const uint64_t tail = tail_.load(std::memory_order_acquire) & kFrameMask;
  const size_t free_frames =
      capacity_frames_ - static_cast<size_t>(head - tail);
  const size_t accepted = std::min(frames, free_frames);
  if (accepted < frames) {
    dropped_frames_.fetch_add(frames - accepted, std::memory_order_relaxed);
  }
  if (accepted == 0) {
    return 0;
  }
  const Unread written{
      .start_frame = static_cast<int64_t>(head),
      .media_us =
          start.is_finite() ? start.InMicroseconds() : kUnknownSegmentTime,
      .microseconds_per_frame = std::isfinite(media_microseconds_per_frame)
                                    ? media_microseconds_per_frame
                                    : 0.0};
  while (unread_.size() > 1 &&
         std::cmp_less_equal(unread_[1].start_frame, tail)) {
    unread_.pop_front();
  }
  unread_.push_back(written);
  const uint64_t index = segment_head_.load(std::memory_order_relaxed);
  Segment& segment = segments_[index % kSegmentSlots];
  segment.start_frame.store(written.start_frame, std::memory_order_relaxed);
  segment.media_us.store(written.media_us, std::memory_order_relaxed);
  segment.microseconds_per_frame.store(written.microseconds_per_frame,
                                       std::memory_order_relaxed);
  segment.ticket.store(ticket, std::memory_order_relaxed);
  segment.silence.store(silence, std::memory_order_relaxed);
  segment_head_.store(index + 1, std::memory_order_release);
  for (size_t frame = 0; frame < accepted; ++frame) {
    const auto slot = static_cast<size_t>((head + frame) % capacity_frames_);
    for (size_t channel = 0; channel < channels_; ++channel) {
      samples_[(slot * channels_) + channel].store(
          samples[(frame * channels_) + channel], std::memory_order_relaxed);
    }
  }
  head_.store(head + accepted, std::memory_order_release);
  return accepted;
}

int64_t AudioRing::NowMicros() const noexcept {
  if (!monotonic_micros_) {
    return 0;
  }
#ifndef __EMSCRIPTEN__
  try {
    return monotonic_micros_();
  } catch (...) {
    return 0;
  }
#else
  return monotonic_micros_();
#endif
}

AudioRing::Located AudioRing::Locate(int64_t frame) noexcept {
  const uint64_t segment_head = segment_head_.load(std::memory_order_acquire);
  if (segment_head == 0) {
    return {};
  }
  const uint64_t oldest = std::max(
      segment_head > kSegmentSlots ? segment_head - kSegmentSlots + 1 : 0,
      segment_floor_.load(std::memory_order_acquire));
  uint64_t index = std::max(std::min(segment_hint_, segment_head - 1), oldest);
  while (index + 1 < segment_head &&
         segments_[(index + 1) % kSegmentSlots].start_frame.load(
             std::memory_order_relaxed) <= frame) {
    ++index;
  }
  segment_hint_ = index;
  Located located = SegmentAt(index);
  located.valid = located.valid && located.start_frame <= frame;
  return located;
}

AudioRing::Located AudioRing::SegmentAt(uint64_t index) const noexcept {
  Located located;
  const Segment& segment = segments_[index % kSegmentSlots];
  located.index = index;
  located.start_frame = segment.start_frame.load(std::memory_order_relaxed);
  located.media_us = segment.media_us.load(std::memory_order_relaxed);
  located.microseconds_per_frame =
      segment.microseconds_per_frame.load(std::memory_order_relaxed);
  located.ticket = segment.ticket.load(std::memory_order_relaxed);
  located.silence = segment.silence.load(std::memory_order_relaxed);
  const uint64_t after = segment_head_.load(std::memory_order_acquire);
  located.valid = index < after && after - index < kSegmentSlots &&
                  index >= segment_floor_.load(std::memory_order_acquire);
  return located;
}

AudioRing::Located AudioRing::LastRateRun(const Located& first,
                                          int64_t end) const noexcept {
  Located run = first;
  if (!first.valid) {
    return run;
  }
  const uint64_t segment_head = segment_head_.load(std::memory_order_acquire);
  double previous_rate = RateOf(first);
  for (uint64_t index = first.index + 1; index < segment_head; ++index) {
    const Located segment = SegmentAt(index);
    if (!segment.valid || segment.start_frame >= end) {
      break;
    }
    const double rate = RateOf(segment);
    if (std::fabs(rate - previous_rate) >
        kRateChangeTolerance * std::max(rate, previous_rate)) {
      run = segment;
    }
    previous_rate = rate;
  }
  return run;
}

double AudioRing::RateOf(const Located& located) const noexcept {
  if (!located.valid || sample_rate_ <= 0) {
    return 0.0;
  }
  const double rate = located.microseconds_per_frame *
                      static_cast<double>(sample_rate_) / 1'000'000.0;
  return std::isfinite(rate) && rate > 0.0 ? rate : 0.0;
}

MediaTime AudioRing::TimeIn(const Located& located, int64_t frame) noexcept {
  if (!located.valid || located.media_us == kUnknownSegmentTime) {
    return MediaTime::Unknown();
  }
  return TimeAfter(located.media_us, located.microseconds_per_frame,
                   frame - located.start_frame);
}

MediaTime AudioRing::TimeAfter(int64_t media_us, double microseconds_per_frame,
                               int64_t frames) noexcept {
  const double offset =
      std::round(static_cast<double>(frames) * microseconds_per_frame);
  if (!std::isfinite(offset) || std::fabs(offset) > 1e15) {
    return MediaTime::Unknown();
  }
  return MediaTime::FromMicroseconds(media_us + static_cast<int64_t>(offset));
}

double AudioRing::FramesBefore(double boundary_us, double start_us,
                               double microseconds_per_frame) noexcept {
  const double before = boundary_us - start_us;
  return before > 0.0
             ? std::ceil((before / microseconds_per_frame) - kFrameTolerance)
             : 0.0;
}

MediaTime AudioRing::MediaTimeAt(int64_t frame) noexcept {
  return TimeIn(Locate(frame), frame);
}

void AudioRing::RecordRead(int64_t first_frame, size_t count, size_t wanted,
                           bool paused) noexcept {
  if (segment_head_.load(std::memory_order_acquire) == 0) {
    return;
  }
  const int64_t end = first_frame + static_cast<int64_t>(count);
  int64_t frame = first_frame;
  while (frame < end) {
    const Located located = Locate(frame);
    int64_t part_end = end;
    if (located.index + 1 < segment_head_.load(std::memory_order_acquire)) {
      const int64_t next =
          segments_[(located.index + 1) % kSegmentSlots].start_frame.load(
              std::memory_order_relaxed);
      if (next > frame && next < end) {
        part_end = next;
      }
    }
    const int64_t frames = part_end - frame;
    const MediaTime start = TimeIn(located, frame);
    if (located.silence) {
      recording_.recorder->Record(AudioSilenceEvidence(
          located.ticket, recording_.track_id, AudioSilenceReason::kGap, start,
          frames, sample_rate_));
    } else {
      const double span = std::round(static_cast<double>(frames) *
                                     located.microseconds_per_frame);
      const TimeDelta duration =
          std::isfinite(span) && span > 0.0 && span < 1e15
              ? TimeDelta::FromMicroseconds(static_cast<int64_t>(span))
              : TimeDelta::Unknown();
      recording_.recorder->Record(
          AudioRenderedEvidence(located.ticket, recording_.track_id, start,
                                duration, frames, sample_rate_));
    }
    frame = part_end;
  }
  if (paused || count >= wanted ||
      !records_underruns_.load(std::memory_order_acquire)) {
    return;
  }
  const Located due = Locate(end);
  recording_.recorder->Record(AudioSilenceEvidence(
      due.ticket, recording_.track_id, AudioSilenceReason::kUnderrun,
      TimeIn(due, end), static_cast<int64_t>(wanted - count), sample_rate_));
}

void AudioRing::Publish(const AudioReadRecord& record) noexcept {
  const uint64_t sequence = record_sequence_.load(std::memory_order_relaxed);
  record_sequence_.store(sequence + 1, std::memory_order_release);
  record_media_us_.store(record.media_time.is_finite()
                             ? record.media_time.InMicroseconds()
                             : kUnknownSegmentTime,
                         std::memory_order_release);
  record_frames_.store(record.frames, std::memory_order_release);
  record_observed_us_.store(record.observed_at_us, std::memory_order_release);
  record_media_rate_.store(record.media_rate, std::memory_order_release);
  record_rate_change_us_.store(record.rate_change_at_us,
                               std::memory_order_release);
  record_sequence_.store(sequence + 2, std::memory_order_release);
}

AudioReadRecord AudioRing::Describe(int64_t first_frame, size_t count,
                                    int64_t observed_at_us) noexcept {
  AudioReadRecord record{.media_time = MediaTime::Unknown(),
                         .frames = static_cast<int64_t>(count),
                         .observed_at_us = observed_at_us,
                         .rate_change_at_us = observed_at_us};
  if (count == 0) {
    return record;
  }
  const Located first = Locate(first_frame);
  record.media_time = TimeIn(first, first_frame);
  record.media_rate = RateOf(first);
  const Located run =
      LastRateRun(first, first_frame + static_cast<int64_t>(count));
  const double run_rate = RateOf(run);
  if (run.index != first.index && run_rate > 0.0 && record.media_rate > 0.0 &&
      run.media_us != kUnknownSegmentTime) {
    const int64_t lead_frames = run.start_frame - first_frame;
    record.media_time = MediaTime::FromMicroseconds(
        run.media_us - std::llround(static_cast<double>(lead_frames) *
                                    run.microseconds_per_frame));
    record.media_rate = run_rate;
    record.rate_change_at_us =
        observed_at_us +
        std::llround(static_cast<double>(lead_frames) * 1'000'000.0 /
                     static_cast<double>(sample_rate_));
  }
  return record;
}

AudioRing::Copied AudioRing::CopyOut(std::span<uint8_t> destination,
                                     uint64_t tail, size_t frames,
                                     bool paused) const noexcept {
  const size_t frame_bytes = channels_ * sizeof(float);
  const float target = paused ? 0.0F : 1.0F;
  const float step = 1.0F / static_cast<float>(fade_frames_);
  Copied copied{.frames = frames, .gain = gain_};
  for (size_t frame = 0; frame < frames; ++frame) {
    if (copied.gain < target) {
      copied.gain = std::min(copied.gain + step, target);
    } else if (copied.gain > target) {
      copied.gain = std::max(copied.gain - step, target);
    }
    const auto slot = static_cast<size_t>((tail + frame) % capacity_frames_);
    for (size_t channel = 0; channel < channels_; ++channel) {
      const float sample = samples_[(slot * channels_) + channel].load(
                               std::memory_order_relaxed) *
                           copied.gain;
      std::memcpy(
          destination
              .subspan((frame * frame_bytes) + (channel * sizeof(float)),
                       sizeof(float))
              .data(),
          &sample, sizeof(float));
    }
    if (paused && copied.gain == 0.0F) {
      copied.frames = frame + 1;
      break;
    }
  }
  return copied;
}

size_t AudioRing::Read(std::span<uint8_t> destination) noexcept {
  read_calls_.fetch_add(1, std::memory_order_relaxed);
  const size_t frame_bytes = channels_ * sizeof(float);
  const size_t wanted = destination.size() / frame_bytes;
  const bool paused = paused_.load(std::memory_order_acquire);
  if (wanted == 0 || (paused && gain_ == 0.0F)) {
    return 0;
  }
  const int64_t observed_at_us = NowMicros();
  uint64_t cursor = tail_.load(std::memory_order_acquire);
  const uint64_t tail = cursor & kFrameMask;
  Copied copied;
  AudioReadRecord record;
  for (;;) {
    const uint64_t head = head_.load(std::memory_order_acquire);
    copied =
        CopyOut(destination, tail,
                std::min(wanted, head > tail ? static_cast<size_t>(head - tail)
                                             : size_t{0}),
                paused);
    record =
        Describe(static_cast<int64_t>(tail), copied.frames, observed_at_us);
    if (tail_.compare_exchange_strong(cursor, cursor + copied.frames,
                                      std::memory_order_acq_rel,
                                      std::memory_order_acquire)) {
      break;
    }
    if ((cursor & kFrameMask) != tail) {
      return 0;
    }
  }
  const size_t count = copied.frames;
  gain_ = copied.gain;
  if (count > 0) {
    Publish(record);
  }
  if (recording_.recorder != nullptr) {
    RecordRead(static_cast<int64_t>(tail), count, wanted, paused);
  }
  starved_.store(!paused && count < wanted, std::memory_order_release);
  return count * frame_bytes;
}

void AudioRing::Clear() noexcept {
  const uint64_t truncations =
      tail_.load(std::memory_order_relaxed) & ~kFrameMask;
  tail_.exchange(truncations | head_.load(std::memory_order_acquire),
                 std::memory_order_acq_rel);
  unread_.clear();
}

std::optional<MediaTime> AudioRing::TruncateFrom(MediaTime from) noexcept {
  const uint64_t head = head_.load(std::memory_order_relaxed);
  const uint64_t tail = tail_.load(std::memory_order_acquire) & kFrameMask;
  if (!from.is_finite() || head <= tail) {
    return std::nullopt;
  }
  const uint64_t segment_head = segment_head_.load(std::memory_order_relaxed);
  const auto read = static_cast<int64_t>(tail);
  const auto written = static_cast<int64_t>(head);
  const auto boundary = static_cast<double>(from.InMicroseconds());
  int64_t cut = written;
  int64_t end = written;
  for (const Unread& span : std::views::reverse(unread_)) {
    if (span.media_us == kUnknownSegmentTime ||
        span.microseconds_per_frame <= 0.0) {
      break;
    }
    const double kept =
        FramesBefore(boundary, static_cast<double>(span.media_us),
                     span.microseconds_per_frame);
    if (kept >= static_cast<double>(end - span.start_frame)) {
      break;
    }
    cut = span.start_frame + static_cast<int64_t>(kept);
    if (kept > 0.0 || span.start_frame <= read) {
      break;
    }
    end = span.start_frame;
  }
  cut = std::max(cut, read);
  if (cut >= written) {
    return std::nullopt;
  }
  head_.store(static_cast<uint64_t>(cut), std::memory_order_release);
  const uint64_t taken =
      tail_.fetch_add(kTruncationStep, std::memory_order_acq_rel) & kFrameMask;
  cut = std::max(cut, static_cast<int64_t>(taken));
  head_.store(static_cast<uint64_t>(cut), std::memory_order_release);
  if (cut >= written) {
    return std::nullopt;
  }
  uint64_t retained = segment_head;
  while (retained > 0) {
    const Located segment = SegmentAt(retained - 1);
    if (!segment.valid || segment.start_frame < cut) {
      break;
    }
    --retained;
  }
  if (segment_head > kSegmentSlots) {
    segment_floor_.store(
        std::max(segment_floor_.load(std::memory_order_relaxed),
                 segment_head - kSegmentSlots + 1),
        std::memory_order_release);
  }
  segment_head_.store(retained, std::memory_order_release);
  while (!unread_.empty() && unread_.back().start_frame >= cut) {
    unread_.pop_back();
  }
  MediaTime kept_until = MediaTime::Unknown();
  if (!unread_.empty()) {
    const Unread& last = unread_.back();
    if (last.media_us != kUnknownSegmentTime) {
      kept_until = TimeAfter(last.media_us, last.microseconds_per_frame,
                             cut - last.start_frame);
    }
  }
  return kept_until.is_finite() ? kept_until : from;
}

void AudioRing::SetPaused(bool paused) noexcept {
  paused_.store(paused, std::memory_order_release);
  if (paused) {
    starved_.store(false, std::memory_order_release);
  }
}

void AudioRing::SetRecordsUnderruns(bool records) noexcept {
  records_underruns_.store(records, std::memory_order_release);
}

AudioReadRecord AudioRing::LatestRead() const noexcept {
  for (;;) {
    const uint64_t before = record_sequence_.load(std::memory_order_acquire);
    if ((before & 1U) != 0U) {
      continue;
    }
    AudioReadRecord record;
    record.sequence = before / 2;
    const int64_t media_us = record_media_us_.load(std::memory_order_acquire);
    record.media_time = media_us == kUnknownSegmentTime
                            ? MediaTime::Unknown()
                            : MediaTime::FromMicroseconds(media_us);
    record.frames = record_frames_.load(std::memory_order_acquire);
    record.observed_at_us = record_observed_us_.load(std::memory_order_acquire);
    record.media_rate = record_media_rate_.load(std::memory_order_acquire);
    record.rate_change_at_us =
        record_rate_change_us_.load(std::memory_order_acquire);
    if (before == record_sequence_.load(std::memory_order_acquire)) {
      return record;
    }
  }
}

size_t AudioRing::BufferedFrames() const noexcept {
  const uint64_t tail = tail_.load(std::memory_order_acquire) & kFrameMask;
  const uint64_t head = head_.load(std::memory_order_acquire);
  return head > tail ? static_cast<size_t>(head - tail) : 0;
}

bool AudioRing::Starved() const noexcept {
  return starved_.load(std::memory_order_acquire);
}

bool AudioRing::Paused() const noexcept {
  return paused_.load(std::memory_order_acquire);
}

uint64_t AudioRing::ReadCalls() const noexcept {
  return read_calls_.load(std::memory_order_relaxed);
}

uint64_t AudioRing::DroppedFrames() const noexcept {
  return dropped_frames_.load(std::memory_order_relaxed);
}

}
