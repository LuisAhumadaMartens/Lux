#include "penumbra/android/pcm_audio_codec.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

constexpr float kU8Midpoint = 128.0F;
constexpr float kU8Scale = 1.0F / 128.0F;
constexpr float kS16Scale = 1.0F / 32768.0F;
constexpr float kS32Scale = 1.0F / 2147483648.0F;
constexpr int32_t kInput = 0;

size_t BytesPerSample(SampleFormat format) {
  switch (format) {
    case SampleFormat::kU8:
      return sizeof(uint8_t);
    case SampleFormat::kS16:
      return sizeof(int16_t);
    case SampleFormat::kS32:
      return sizeof(int32_t);
    case SampleFormat::kF32:
      return sizeof(float);
    default:
      return 0;
  }
}

template <typename Sample>
Sample Read(std::span<const uint8_t> data, size_t index) {
  Sample sample{};
  std::memcpy(&sample, data.subspan(index * sizeof(Sample)).data(),
              sizeof(Sample));
  return sample;
}

float ToFloat(std::span<const uint8_t> data, size_t index,
              SampleFormat format) {
  switch (format) {
    case SampleFormat::kU8:
      return (static_cast<float>(data[index]) - kU8Midpoint) * kU8Scale;
    case SampleFormat::kS16:
      return static_cast<float>(Read<int16_t>(data, index)) * kS16Scale;
    case SampleFormat::kS32:
      return static_cast<float>(Read<int32_t>(data, index)) * kS32Scale;
    default:
      return Read<float>(data, index);
  }
}

class PcmAudioCodec final : public AudioCodec {
 public:
  PcmAudioCodec(const AudioCodecSetup& setup,
                std::weak_ptr<AudioCodecListener> listener)
      : format_(setup.sample_format),
        sample_rate_(setup.sample_rate),
        channel_count_(setup.channel_count),
        channel_mask_(setup.channel_mask),
        listener_(std::move(listener)) {}

  absl::Status Start() override {
    OfferInput();
    return absl::OkStatus();
  }

  absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                          int64_t presentation_us,
                          bool end_of_stream) override {
    const auto listener = listener_.lock();
    if (listener == nullptr) {
      return absl::OkStatus();
    }
    if (end_of_stream) {
      listener->OnOutput(epoch_, {.presentation_us = presentation_us,
                                  .sample_rate = sample_rate_,
                                  .channel_count = channel_count_,
                                  .channel_mask = channel_mask_,
                                  .float_samples = true,
                                  .data = {},
                                  .end_of_stream = true});
      return absl::OkStatus();
    }
    listener->OnOutput(epoch_, {.presentation_us = presentation_us,
                                .sample_rate = sample_rate_,
                                .channel_count = channel_count_,
                                .channel_mask = channel_mask_,
                                .float_samples = true,
                                .data = Convert(data),
                                .end_of_stream = false});
    listener->OnInputAvailable(epoch_, index);
    return absl::OkStatus();
  }

  absl::Status Flush(uint64_t epoch) override {
    epoch_ = epoch;
    OfferInput();
    return absl::OkStatus();
  }

 private:
  void OfferInput() {
    if (const auto listener = listener_.lock()) {
      listener->OnInputAvailable(epoch_, kInput);
    }
  }

  std::vector<uint8_t> Convert(std::span<const uint8_t> data) const {
    const auto channels = static_cast<size_t>(channel_count_);
    const size_t frames = data.size() / (BytesPerSample(format_) * channels);
    std::vector<uint8_t> converted(frames * channels * sizeof(float));
    for (size_t index = 0; index < frames * channels; ++index) {
      const float value = ToFloat(data, index, format_);
      std::memcpy(&converted[index * sizeof(float)], &value, sizeof(float));
    }
    return converted;
  }

  const SampleFormat format_;
  const int32_t sample_rate_;
  const int32_t channel_count_;
  const uint32_t channel_mask_;
  const std::weak_ptr<AudioCodecListener> listener_;
  uint64_t epoch_ = 0;
};

}

bool IsInterleavedPcm(SampleFormat format) {
  return BytesPerSample(format) != 0;
}

absl::StatusOr<std::unique_ptr<AudioCodec>> PcmAudioCodecPlatform::CreateCodec(
    const AudioCodecSetup& setup, std::weak_ptr<AudioCodecListener> listener) {
  if (setup.mime != kPcmMimeType || !IsInterleavedPcm(setup.sample_format) ||
      setup.sample_rate <= 0 || setup.channel_count <= 0) {
    return absl::InvalidArgumentError("not an interleaved PCM stream");
  }
  return std::make_unique<PcmAudioCodec>(setup, std::move(listener));
}

}
