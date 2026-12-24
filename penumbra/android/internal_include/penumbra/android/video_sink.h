#ifndef PENUMBRA_ANDROID_VIDEO_SINK_H_
#define PENUMBRA_ANDROID_VIDEO_SINK_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

class VsyncSource {
 public:
  using Callback = absl::AnyInvocable<void(int64_t frame_time_ns)>;
  virtual ~VsyncSource() = default;
  virtual absl::Status Start(Callback callback) = 0;
  virtual void Stop() = 0;
  [[nodiscard]] virtual int64_t NowNanoseconds() const = 0;
};

class AndroidVideoSink final : public VideoSink {
 public:
  AndroidVideoSink(std::unique_ptr<VsyncSource> vsync,
                   std::shared_ptr<AndroidVideoOutput> output);
  AndroidVideoSink(const AndroidVideoSink&) = delete;
  AndroidVideoSink& operator=(const AndroidVideoSink&) = delete;
  ~AndroidVideoSink() override;

  void SetVideoInfo(const VideoInfo& info) override;
  void SetDisplaySettings(const DisplaySettings& display) override;
  absl::Status Start(std::shared_ptr<VideoFrameSource> frames) override;
  absl::Status SetBounds(OutputBounds bounds) override;
  absl::Status Stop() override;

 private:
  static constexpr size_t kIntervals = 8;

  void OnVsync(int64_t frame_time_ns);
  void RequestFrameRate();
  [[nodiscard]] int64_t MeasurePeriod(int64_t frame_time_ns);

  const std::unique_ptr<VsyncSource> vsync_;
  const std::shared_ptr<AndroidVideoOutput> output_;
  std::mutex mutex_;
  std::shared_ptr<VideoFrameSource> frames_;
  bool stopped_ = false;
  Rational content_rate_;
  DisplayRateMatch rate_match_ = DisplayRateMatch::kSeamless;
  std::array<int64_t, kIntervals> intervals_{};
  size_t interval_count_ = 0;
  int64_t previous_frame_ns_ = 0;
};

}

#endif
