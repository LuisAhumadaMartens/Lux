#ifndef LUX_TEST_PENUMBRA_ANDROID_AUDIO_FAKE_AUDIO_H_
#define LUX_TEST_PENUMBRA_ANDROID_AUDIO_FAKE_AUDIO_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::android {

struct TrackRecord {
  AudioTrackConfig config;
  std::vector<float> samples;
  uint32_t head = 0;
  std::optional<AudioTrackTimestamp> stamp;
  int64_t underruns = 0;
  bool route_changed = false;
  bool dead = false;
  bool playing = false;
  bool released = false;
  int64_t written = 0;
  int64_t frames_at_play = -1;
};

struct TrackScript {
  int32_t buffer_frames = 4800;
  int32_t max_write_frames = 1 << 20;
  uint32_t initial_head = 0;
  bool refuse_create = false;
  int64_t now_ns = 0;
  std::vector<std::shared_ptr<TrackRecord>> tracks;
};

class FakeTrack final : public AudioOutputTrack {
 public:
  FakeTrack(std::shared_ptr<TrackScript> script,
            std::shared_ptr<TrackRecord> record)
      : script_(std::move(script)), record_(std::move(record)) {}
  FakeTrack(const FakeTrack&) = delete;
  FakeTrack& operator=(const FakeTrack&) = delete;
  ~FakeTrack() override { record_->released = true; }

  [[nodiscard]] int32_t BufferFrames() const override {
    return script_->buffer_frames;
  }
  absl::Status Play() override {
    record_->playing = true;
    record_->frames_at_play = record_->written;
    return absl::OkStatus();
  }
  absl::StatusOr<int32_t> Write(std::span<const float> interleaved) override {
    if (record_->dead) {
      return absl::UnavailableError("dead object");
    }
    const auto channels = static_cast<size_t>(record_->config.channel_count);
    const int64_t queued =
        record_->written -
        static_cast<int64_t>(record_->head - script_->initial_head);
    const int64_t frames =
        std::min<int64_t>({static_cast<int64_t>(interleaved.size() / channels),
                           script_->buffer_frames - queued,
                           static_cast<int64_t>(script_->max_write_frames)});
    if (frames <= 0) {
      return 0;
    }
    const std::span<const float> taken =
        interleaved.first(static_cast<size_t>(frames) * channels);
    record_->samples.insert(record_->samples.end(), taken.begin(), taken.end());
    record_->written += frames;
    return static_cast<int32_t>(frames);
  }
  uint32_t PlaybackHead() override { return record_->head; }
  std::optional<AudioTrackTimestamp> Timestamp() override {
    return record_->stamp;
  }
  int64_t Underruns() override { return record_->underruns; }
  bool TakeRouteChange() override {
    return std::exchange(record_->route_changed, false);
  }

 private:
  std::shared_ptr<TrackScript> script_;
  std::shared_ptr<TrackRecord> record_;
};

class FakeTrackPlatform final : public AudioTrackPlatform {
 public:
  explicit FakeTrackPlatform(std::shared_ptr<TrackScript> script)
      : script_(std::move(script)) {}

  absl::StatusOr<std::unique_ptr<AudioOutputTrack>> CreateTrack(
      const AudioTrackConfig& config) override {
    if (script_->refuse_create) {
      return absl::UnavailableError("no output");
    }
    auto record = std::make_shared<TrackRecord>();
    record->config = config;
    record->head = script_->initial_head;
    script_->tracks.push_back(record);
    return std::make_unique<FakeTrack>(script_, std::move(record));
  }
  [[nodiscard]] int64_t NowNanoseconds() const override {
    return script_->now_ns;
  }

 private:
  std::shared_ptr<TrackScript> script_;
};

struct PacerState {
  AudioPacer::Tick tick;
  bool running = false;
  TimeDelta delay;

  void Run() {
    if (running) {
      delay = tick();
    }
  }
};

class ManualPacer final : public AudioPacer {
 public:
  explicit ManualPacer(std::shared_ptr<PacerState> state)
      : state_(std::move(state)) {}

  void Start(Tick tick) override {
    state_->tick = std::move(tick);
    state_->running = true;
  }
  void Stop() override { state_->running = false; }

 private:
  std::shared_ptr<PacerState> state_;
};

class CountingSource final : public AudioSource {
 public:
  explicit CountingSource(size_t channels) : channels_(channels) {}

  size_t Read(std::span<uint8_t> destination) noexcept override {
    const size_t frame_bytes = channels_ * sizeof(float);
    const size_t frames =
        std::min(destination.size() / frame_bytes, available_);
    for (size_t index = 0; index < frames * channels_; ++index) {
      const auto value = static_cast<float>(++next_);
      std::memcpy(
          destination.subspan(index * sizeof(float), sizeof(float)).data(),
          &value, sizeof(value));
    }
    available_ -= frames;
    return frames * frame_bytes;
  }

  void Offer(size_t frames) { available_ += frames; }

 private:
  size_t channels_;
  size_t available_ = 0;
  int64_t next_ = 0;
};

struct QueuedAudio {
  int32_t index = 0;
  std::vector<uint8_t> data;
  int64_t presentation_us = 0;
  bool end_of_stream = false;
};

struct AudioCodecScript {
  AudioCodecSetup setup;
  std::weak_ptr<AudioCodecListener> listener;
  std::vector<QueuedAudio> queued;
  std::vector<uint64_t> flushes;
  int created = 0;
  int released = 0;
  bool started = false;
  bool refuse_create = false;
  absl::Status start_status;
  absl::Status queue_status;
  absl::Status flush_status;
};

class FakeAudioCodec final : public AudioCodec {
 public:
  explicit FakeAudioCodec(std::shared_ptr<AudioCodecScript> script)
      : script_(std::move(script)) {}
  FakeAudioCodec(const FakeAudioCodec&) = delete;
  FakeAudioCodec& operator=(const FakeAudioCodec&) = delete;
  ~FakeAudioCodec() override { ++script_->released; }

  absl::Status Start() override {
    script_->started = true;
    return script_->start_status;
  }
  absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                          int64_t presentation_us,
                          bool end_of_stream) override {
    if (!script_->queue_status.ok()) {
      return script_->queue_status;
    }
    script_->queued.push_back(
        {.index = index,
         .data = std::vector<uint8_t>(data.begin(), data.end()),
         .presentation_us = presentation_us,
         .end_of_stream = end_of_stream});
    return absl::OkStatus();
  }
  absl::Status Flush(uint64_t epoch) override {
    script_->flushes.push_back(epoch);
    return script_->flush_status;
  }

 private:
  std::shared_ptr<AudioCodecScript> script_;
};

class FakeAudioCodecPlatform final : public AudioCodecPlatform {
 public:
  explicit FakeAudioCodecPlatform(std::shared_ptr<AudioCodecScript> script)
      : script_(std::move(script)) {}

  absl::StatusOr<std::unique_ptr<AudioCodec>> CreateCodec(
      const AudioCodecSetup& setup,
      std::weak_ptr<AudioCodecListener> listener) override {
    if (script_->refuse_create) {
      return absl::InternalError("cannot configure");
    }
    ++script_->created;
    script_->setup = setup;
    script_->listener = std::move(listener);
    return std::make_unique<FakeAudioCodec>(script_);
  }

 private:
  std::shared_ptr<AudioCodecScript> script_;
};

}

#endif
