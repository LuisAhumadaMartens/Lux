#ifndef PENUMBRA_REFERENCE_PLAYER_AUDIO_RING_H_
#define PENUMBRA_REFERENCE_PLAYER_AUDIO_RING_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "penumbra/interface/components.h"
#include "penumbra/interface/evidence.h"
#include "penumbra/interface/media_time.h"

namespace penumbra {

struct AudioReadRecord {
  uint64_t sequence = 0;
  MediaTime media_time = MediaTime::Unknown();
  int64_t frames = 0;
  int64_t observed_at_us = 0;
  double media_rate = 0.0;
  int64_t rate_change_at_us = 0;
};

struct AudioRecording {
  std::shared_ptr<EvidenceRecorder> recorder;
  uint32_t track_id = 0;
};

class AudioRing final : public AudioSource {
 public:
  static constexpr size_t kSegmentSlots = 4096;

  AudioRing(size_t channels, size_t capacity_frames, int32_t sample_rate,
            bool paused, std::function<int64_t()> monotonic_micros,
            AudioRecording recording = {});

  size_t Push(std::span<const float> samples, MediaTime start,
              double media_microseconds_per_frame, uint64_t ticket = 0,
              bool silence = false);
  size_t Read(std::span<uint8_t> destination) noexcept override;
  void Clear() noexcept;
  [[nodiscard]] std::optional<MediaTime> TruncateFrom(MediaTime from) noexcept;
  [[nodiscard]] static double FramesBefore(
      double boundary_us, double start_us,
      double microseconds_per_frame) noexcept;
  void SetPaused(bool paused) noexcept;
  void SetRecordsUnderruns(bool records) noexcept;

  [[nodiscard]] AudioReadRecord LatestRead() const noexcept;
  [[nodiscard]] size_t BufferedFrames() const noexcept;
  [[nodiscard]] size_t Channels() const noexcept { return channels_; }
  [[nodiscard]] int32_t SampleRate() const noexcept { return sample_rate_; }
  [[nodiscard]] size_t CapacityFrames() const noexcept {
    return capacity_frames_;
  }
  [[nodiscard]] bool Starved() const noexcept;
  [[nodiscard]] bool Paused() const noexcept;
  [[nodiscard]] uint64_t ReadCalls() const noexcept;
  [[nodiscard]] uint64_t DroppedFrames() const noexcept;

 private:
  struct Segment {
    std::atomic<int64_t> start_frame{0};
    std::atomic<int64_t> media_us{0};
    std::atomic<double> microseconds_per_frame{0.0};
    std::atomic<uint64_t> ticket{0};
    std::atomic<bool> silence{false};
  };

  struct Located {
    uint64_t index = 0;
    int64_t start_frame = 0;
    int64_t media_us = 0;
    double microseconds_per_frame = 0.0;
    uint64_t ticket = 0;
    bool silence = false;
    bool valid = false;
  };

  struct Written {
    int64_t start_frame = 0;
    int64_t media_us = 0;
    double microseconds_per_frame = 0.0;
    uint64_t ticket = 0;
    bool silence = false;
  };

  static void Store(Segment& segment, const Written& written) noexcept;
  [[nodiscard]] size_t ReadUnread(std::span<uint8_t> destination) noexcept;
  [[nodiscard]] std::optional<MediaTime> CutUnread(MediaTime from) noexcept;
  void RestoreSegments(uint64_t segment_head) noexcept;
  [[nodiscard]] int64_t NowMicros() const noexcept;
  [[nodiscard]] Located Locate(int64_t frame) noexcept;
  [[nodiscard]] Located SegmentAt(uint64_t index) const noexcept;
  [[nodiscard]] Located LastRateRun(const Located& first,
                                    int64_t end) const noexcept;
  [[nodiscard]] double RateOf(const Located& located) const noexcept;
  [[nodiscard]] static MediaTime TimeIn(const Located& located,
                                        int64_t frame) noexcept;
  [[nodiscard]] static MediaTime TimeAfter(int64_t media_us,
                                           double microseconds_per_frame,
                                           int64_t frames) noexcept;
  [[nodiscard]] MediaTime MediaTimeAt(int64_t frame) noexcept;
  void RecordRead(int64_t first_frame, size_t count, size_t wanted,
                  bool paused) noexcept;
  void Publish(const AudioReadRecord& record) noexcept;

  size_t channels_;
  int32_t sample_rate_;
  size_t capacity_frames_;
  size_t fade_frames_;
  std::function<int64_t()> monotonic_micros_;
  std::vector<std::atomic<float>> samples_;
  std::vector<Segment> segments_;
  AudioRecording recording_;
  std::deque<Written> written_;

  std::atomic<uint64_t> head_{0};
  std::atomic<uint64_t> tail_{0};
  std::atomic<uint64_t> segment_head_{0};
  std::atomic<uint64_t> dropped_frames_{0};
  std::atomic<uint64_t> read_calls_{0};
  std::atomic<bool> paused_{false};
  std::atomic<bool> starved_{false};
  std::atomic<bool> records_underruns_{true};
  std::atomic<bool> reading_{false};
  std::atomic<bool> truncating_{false};

  std::atomic<uint64_t> record_sequence_{0};
  std::atomic<int64_t> record_media_us_{0};
  std::atomic<int64_t> record_frames_{0};
  std::atomic<int64_t> record_observed_us_{0};
  std::atomic<double> record_media_rate_{0.0};
  std::atomic<int64_t> record_rate_change_us_{0};

  uint64_t segment_floor_ = 0;
  uint64_t segment_hint_ = 0;
  float gain_ = 1.0F;
};

}

#endif
