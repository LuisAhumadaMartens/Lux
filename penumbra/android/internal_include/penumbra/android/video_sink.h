#ifndef PENUMBRA_ANDROID_VIDEO_SINK_H_
#define PENUMBRA_ANDROID_VIDEO_SINK_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"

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
  explicit AndroidVideoSink(std::unique_ptr<VsyncSource> vsync);
  AndroidVideoSink(const AndroidVideoSink&) = delete;
  AndroidVideoSink& operator=(const AndroidVideoSink&) = delete;
  ~AndroidVideoSink() override;

  absl::Status Start(std::shared_ptr<VideoFrameSource> frames) override;
  absl::Status SetBounds(OutputBounds bounds) override;
  absl::Status Stop() override;

 private:
  static constexpr size_t kIntervals = 8;

  void OnVsync(int64_t frame_time_ns);
  [[nodiscard]] int64_t MeasurePeriod(int64_t frame_time_ns);

  const std::unique_ptr<VsyncSource> vsync_;
  std::mutex mutex_;
  std::shared_ptr<VideoFrameSource> frames_;
  bool stopped_ = false;
  std::array<int64_t, kIntervals> intervals_{};
  size_t interval_count_ = 0;
  int64_t previous_frame_ns_ = 0;
};

}

#endif
