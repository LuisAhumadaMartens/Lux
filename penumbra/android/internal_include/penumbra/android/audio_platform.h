#ifndef PENUMBRA_ANDROID_AUDIO_PLATFORM_H_
#define PENUMBRA_ANDROID_AUDIO_PLATFORM_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

struct AudioCodecSetup {
  std::string decoder_name;
  std::string mime;
  int32_t sample_rate = 0;
  int32_t channel_count = 0;
  bool adts = false;
  SampleFormat sample_format = SampleFormat::kUnknown;
  uint32_t channel_mask = 0;
  std::vector<std::vector<uint8_t>> codec_specific_data;
};

struct AudioCodecOutput {
  int64_t presentation_us = 0;
  int32_t sample_rate = 0;
  int32_t channel_count = 0;
  uint32_t channel_mask = 0;
  bool float_samples = false;
  std::vector<uint8_t> data;
  bool end_of_stream = false;
};

class AudioCodecListener {
 public:
  virtual ~AudioCodecListener() = default;
  virtual void OnInputAvailable(uint64_t epoch, int32_t index) = 0;
  virtual void OnOutput(uint64_t epoch, AudioCodecOutput output) = 0;
  virtual void OnCodecError(absl::Status status, bool transient) = 0;
};

class AudioCodec {
 public:
  virtual ~AudioCodec() = default;
  virtual absl::Status Start() = 0;
  virtual absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                                  int64_t presentation_us,
                                  bool end_of_stream) = 0;
  virtual absl::Status Flush(uint64_t epoch) = 0;
};

class AudioCodecPlatform {
 public:
  virtual ~AudioCodecPlatform() = default;
  virtual absl::StatusOr<std::unique_ptr<AudioCodec>> CreateCodec(
      const AudioCodecSetup& setup,
      std::weak_ptr<AudioCodecListener> listener) = 0;
};

struct AudioTrackConfig {
  int32_t sample_rate = 0;
  int32_t channel_count = 0;
};

struct AudioTrackTimestamp {
  int64_t frames = 0;
  int64_t nanoseconds = 0;
};

class AudioOutputTrack {
 public:
  virtual ~AudioOutputTrack() = default;
  [[nodiscard]] virtual int32_t BufferFrames() const = 0;
  virtual absl::Status Play() = 0;
  virtual absl::StatusOr<int32_t> Write(std::span<const float> interleaved) = 0;
  virtual uint32_t PlaybackHead() = 0;
  virtual std::optional<AudioTrackTimestamp> Timestamp() = 0;
  virtual int64_t Underruns() = 0;
  virtual bool TakeRouteChange() = 0;
};

class AudioTrackPlatform {
 public:
  virtual ~AudioTrackPlatform() = default;
  virtual absl::StatusOr<std::unique_ptr<AudioOutputTrack>> CreateTrack(
      const AudioTrackConfig& config) = 0;
  [[nodiscard]] virtual int64_t NowNanoseconds() const = 0;
};

class AudioPacer {
 public:
  using Tick = absl::AnyInvocable<TimeDelta()>;
  virtual ~AudioPacer() = default;
  virtual void Start(Tick tick) = 0;
  virtual void Stop() = 0;
};

}

#endif
