#include "penumbra/android/video_sink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <utility>

#include "absl/status/status.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/output_lease.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

constexpr int64_t kDefaultPeriodNs = 16'666'667;
constexpr int64_t kShortestPeriodNs = 4'000'000;
constexpr int64_t kLongestPeriodNs = 50'000'000;
constexpr int64_t kNanosecondsPerMicrosecond = 1000;
constexpr int64_t kReleaseEarlyTenths = 8;
constexpr int64_t kTenths = 10;

}

AndroidVideoSink::AndroidVideoSink(std::unique_ptr<VsyncSource> vsync,
                                   std::shared_ptr<AndroidVideoOutput> output)
    : vsync_(std::move(vsync)), output_(std::move(output)) {}

AndroidVideoSink::~AndroidVideoSink() { (void)AndroidVideoSink::Stop(); }

void AndroidVideoSink::SetVideoInfo(const VideoInfo& info) {
  {
    const std::scoped_lock lock(mutex_);
    content_rate_ = info.frame_rate;
  }
  RequestFrameRate();
}

void AndroidVideoSink::SetDisplaySettings(const DisplaySettings& display) {
  {
    const std::scoped_lock lock(mutex_);
    rate_match_ = display.rate_match;
  }
  RequestFrameRate();
}

void AndroidVideoSink::RequestFrameRate() {
  FrameRateRequest request;
  {
    const std::scoped_lock lock(mutex_);
    if (frames_ != nullptr && rate_match_ != DisplayRateMatch::kOff &&
        content_rate_.is_positive()) {
      request = {
          .frames_per_second = static_cast<float>(
              static_cast<double>(content_rate_.numerator()) /
              static_cast<double>(content_rate_.denominator())),
          .allow_blanking_switch = rate_match_ == DisplayRateMatch::kAlways};
    }
  }
  output_->RequestFrameRate(request);
}

absl::Status AndroidVideoSink::Start(std::shared_ptr<VideoFrameSource> frames) {
  if (frames == nullptr) {
    return absl::InvalidArgumentError("a video sink needs a frame source");
  }
  {
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      return absl::FailedPreconditionError("the video sink is stopped");
    }
    if (frames_ != nullptr) {
      return absl::FailedPreconditionError("the video sink already runs");
    }
    frames_ = std::move(frames);
    interval_count_ = 0;
    previous_frame_ns_ = 0;
  }
  absl::Status started =
      vsync_->Start([this](int64_t frame_time_ns) { OnVsync(frame_time_ns); });
  if (!started.ok()) {
    const std::scoped_lock lock(mutex_);
    frames_.reset();
    return started;
  }
  RequestFrameRate();
  return absl::OkStatus();
}

absl::Status AndroidVideoSink::SetBounds(OutputBounds bounds) {
  if (bounds.width < 0 || bounds.height < 0) {
    return absl::InvalidArgumentError("negative output bounds");
  }
  return absl::OkStatus();
}

absl::Status AndroidVideoSink::Stop() {
  vsync_->Stop();
  std::shared_ptr<VideoFrameSource> frames;
  {
    const std::scoped_lock lock(mutex_);
    stopped_ = true;
    frames = std::move(frames_);
    frames_.reset();
  }
  if (frames != nullptr) {
    RequestFrameRate();
  }
  return absl::OkStatus();
}

int64_t AndroidVideoSink::MeasurePeriod(int64_t frame_time_ns) {
  const int64_t interval = frame_time_ns - previous_frame_ns_;
  if (previous_frame_ns_ != 0 && interval >= kShortestPeriodNs &&
      interval <= kLongestPeriodNs) {
    intervals_.at(interval_count_ % kIntervals) = interval;
    ++interval_count_;
  }
  previous_frame_ns_ = frame_time_ns;
  if (interval_count_ == 0) {
    return kDefaultPeriodNs;
  }
  return std::ranges::min(
      std::span(intervals_).first(std::min(interval_count_, kIntervals)));
}

void AndroidVideoSink::OnVsync(int64_t frame_time_ns) {
  const std::scoped_lock lock(mutex_);
  if (frames_ == nullptr) {
    return;
  }
  const int64_t period = MeasurePeriod(frame_time_ns);
  const int64_t now = vsync_->NowNanoseconds();
  int64_t target = frame_time_ns + period;
  if (target <= now) {
    target += ((now - target) / period + 1) * period;
  }
  const auto frame = frames_->TakeDueFrameAhead(
      TimeDelta::FromMicroseconds((target - now) / kNanosecondsPerMicrosecond),
      MediaTime::Unknown());
  if (!frame.has_value()) {
    return;
  }
  if (frame->format != PixelFormat::kOpaque || frame->storage == nullptr) {
    frames_->OnFrameRefused(*frame);
    return;
  }
  std::static_pointer_cast<const OutputLease>(frame->storage)
      ->Render(target - (period * kReleaseEarlyTenths / kTenths));
}

}
