#ifndef PENUMBRA_ANDROID_CODEC_PLATFORM_H_
#define PENUMBRA_ANDROID_CODEC_PLATFORM_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace penumbra::android {

class CodecSequence {
 public:
  using Task = absl::AnyInvocable<void() &&>;
  virtual ~CodecSequence() = default;
  virtual void Post(Task task) = 0;
  virtual void Run(Task task) = 0;
};

class VideoSurface {
 public:
  virtual ~VideoSurface() = default;
};

struct FrameRateRequest {
  float frames_per_second = 0.0F;
  bool allow_blanking_switch = false;

  friend bool operator==(const FrameRateRequest&,
                         const FrameRateRequest&) = default;
};

struct CodecSetup {
  std::string decoder_name;
  std::string mime;
  int32_t width = 0;
  int32_t height = 0;
  int32_t rotation_degrees = 0;
  std::vector<std::vector<uint8_t>> codec_specific_data;
};

struct CodecLimits {
  bool adaptive = false;
  int32_t max_width = 0;
  int32_t max_height = 0;
};

struct CodecOutput {
  int32_t index = 0;
  int64_t presentation_us = 0;
  bool has_picture = false;
  bool end_of_stream = false;
};

class CodecListener {
 public:
  virtual ~CodecListener() = default;
  virtual void OnInputAvailable(uint64_t epoch, int32_t index) = 0;
  virtual void OnOutputAvailable(uint64_t epoch, CodecOutput output) = 0;
  virtual void OnOutputSize(int32_t width, int32_t height) = 0;
  virtual void OnCodecError(absl::Status status, bool transient) = 0;
};

class VideoCodec {
 public:
  virtual ~VideoCodec() = default;
  [[nodiscard]] virtual CodecLimits Limits() const = 0;
  virtual absl::Status Start() = 0;
  virtual absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                                  int64_t presentation_us,
                                  bool end_of_stream) = 0;
  virtual absl::Status ReleaseOutput(int32_t index,
                                     std::optional<int64_t> render_time_ns) = 0;
  virtual absl::Status SetSurface(const VideoSurface& surface) = 0;
  virtual absl::Status Flush(uint64_t epoch) = 0;
};

class CodecPlatform {
 public:
  virtual ~CodecPlatform() = default;
  virtual absl::StatusOr<std::unique_ptr<VideoCodec>> CreateCodec(
      const CodecSetup& setup, const VideoSurface& surface,
      std::weak_ptr<CodecListener> listener) = 0;
  virtual absl::StatusOr<std::shared_ptr<const VideoSurface>> WindowSurface(
      void* native_window) = 0;
  virtual absl::StatusOr<std::shared_ptr<const VideoSurface>>
  PlaceholderSurface() = 0;
  virtual void RequestFrameRate(const VideoSurface& surface,
                                const FrameRateRequest& request) = 0;
};

}

#endif
