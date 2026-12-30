#include "penumbra/web/webcodecs/canvas_video_sink.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include "absl/status/status.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/web/webcodecs/frame_output.h"

namespace penumbra::web {
namespace {

constexpr int64_t kMaxLookaheadMicros = 250'000;
constexpr int64_t kMaxSampleAspectTerm = std::numeric_limits<int32_t>::max();

}

TimeDelta FrameLookahead(double interval_ms, double rate) {
  if (!std::isfinite(interval_ms) || !std::isfinite(rate) ||
      interval_ms <= 0.0 || rate <= 0.0) {
    return TimeDelta::Zero();
  }
  const double micros = std::round((interval_ms * rate) * 1000.0);
  if (!(micros > 0.0)) {
    return TimeDelta::Zero();
  }
  const double bounded =
      std::min(micros, static_cast<double>(kMaxLookaheadMicros));
  return TimeDelta::FromMicroseconds(static_cast<int64_t>(bounded));
}

DrawRequest MakeDrawRequest(uint32_t frame, int32_t width, int32_t height,
                            Rational sample_aspect_ratio, VideoFit fit,
                            const VideoColour& fill) {
  DrawRequest request{.frame = frame,
                      .display_width = width,
                      .display_height = height,
                      .fit = fit,
                      .fill = fill,
                      .rotation = VideoRotation::kNone};
  if (width <= 0 || height <= 0 || !sample_aspect_ratio.is_positive() ||
      sample_aspect_ratio.numerator() > kMaxSampleAspectTerm ||
      sample_aspect_ratio.denominator() > kMaxSampleAspectTerm) {
    return request;
  }
  const int64_t numerator = sample_aspect_ratio.numerator();
  const int64_t denominator = sample_aspect_ratio.denominator();
  const int64_t scaled =
      ((static_cast<int64_t>(width) * numerator) + (denominator / 2)) /
      denominator;
  request.display_width = static_cast<int32_t>(
      std::clamp<int64_t>(scaled, 1, std::numeric_limits<int32_t>::max()));
  return request;
}

WebCodecsFrameLoop::WebCodecsFrameLoop(CanvasVideoSink* sink, MediaClock clock)
    : sink_(sink), clock_(std::move(clock)) {}

void WebCodecsFrameLoop::OnTick(const AnimationTick& tick) {
  if (sink_ == nullptr) {
    return;
  }
  ++ticks_;
  if (clock_ == nullptr) {
    return;
  }
  const std::optional<MediaClockReading> reading = clock_();
  if (!reading.has_value() || !reading->time.is_finite()) {
    return;
  }
  static_cast<void>(sink_->RunFrame(
      reading->time + FrameLookahead(tick.interval_ms, reading->rate)));
}

void WebCodecsFrameLoop::OnContextRestored() {
  if (sink_ != nullptr) {
    sink_->OnContextRestored();
  }
}

void WebCodecsFrameLoop::Detach() { sink_ = nullptr; }

CanvasVideoSink::CanvasVideoSink(std::shared_ptr<CanvasDriver> driver,
                                 MediaClock clock)
    : driver_(std::move(driver)), clock_(std::move(clock)) {}

CanvasVideoSink::~CanvasVideoSink() { Release(); }

absl::Status CanvasVideoSink::Start(std::shared_ptr<VideoFrameSource> frames) {
  if (driver_ == nullptr) {
    return absl::FailedPreconditionError("The video sink is stopped");
  }
  if (frames == nullptr) {
    return absl::InvalidArgumentError("A video sink needs a frame source");
  }
  if (frames_ != nullptr) {
    return absl::FailedPreconditionError("The video sink is already started");
  }
  auto loop = std::make_shared<WebCodecsFrameLoop>(this, clock_);
  absl::Status started = driver_->Start(loop);
  if (!started.ok()) {
    loop->Detach();
    return started;
  }
  loop_ = std::move(loop);
  frames_ = std::move(frames);
  return absl::OkStatus();
}

absl::Status CanvasVideoSink::SetBounds(OutputBounds bounds) {
  if (bounds.width < 0 || bounds.height < 0) {
    return absl::InvalidArgumentError("Video bounds cannot be negative");
  }
  return absl::OkStatus();
}

absl::Status CanvasVideoSink::Stop() {
  Release();
  return absl::OkStatus();
}

void CanvasVideoSink::Release() {
  if (stopped_) {
    return;
  }
  stopped_ = true;
  if (loop_ != nullptr) {
    loop_->Detach();
    if (on_screen_.has_value()) {
      driver_->Clear();
    }
    driver_->Stop();
    loop_.reset();
  }
  frames_.reset();
  driver_.reset();
  on_screen_.reset();
}

void CanvasVideoSink::SetVideoInfo(const VideoInfo& info) {
  video_info_ = info;
}

absl::Status CanvasVideoSink::DrawFrame(const DecodedVideoFrame& frame,
                                        uint32_t id) {
  const VideoInfo& info = frame.video_info ? *frame.video_info : video_info_;
  const bool has_display_size =
      info.display_width > 0 && info.display_height > 0;
  DrawRequest request = MakeDrawRequest(
      id, has_display_size ? info.display_width : frame.width,
      has_display_size ? info.display_height : frame.height,
      has_display_size ? Rational::Of(1, 1) : info.sample_aspect_ratio, fit_,
      fill_);
  request.rotation = info.rotation;
  return driver_->Draw(request);
}

absl::Status CanvasVideoSink::RunFrame(MediaTime media_time) {
  if (frames_ == nullptr || driver_ == nullptr) {
    return absl::FailedPreconditionError("The video sink is not started");
  }
  std::optional<DecodedVideoFrame> due = frames_->TakeDueFrame(media_time);
  if (!due.has_value()) {
    return absl::OkStatus();
  }
  const VideoFrameHandle* handle = FrameHandleOf(*due);
  if (handle == nullptr) {
    ++refused_frames_;
    frames_->OnFrameRefused(*due);
    return absl::InvalidArgumentError(
        "The canvas draws only frames named by the frame output");
  }
  if (!due->video_info.has_value()) {
    due->video_info = video_info_;
  }
  const absl::Status drawn = DrawFrame(*due, handle->Frame());
  if (!drawn.ok()) {
    ++refused_frames_;
    frames_->OnFrameRefused(*due);
  } else {
    ++presented_frames_;
  }
  on_screen_ = std::move(due);
  return drawn;
}

void CanvasVideoSink::OnContextRestored() { RedrawHeldFrame(); }

void CanvasVideoSink::RedrawHeldFrame() {
  if (driver_ == nullptr || !on_screen_.has_value()) {
    return;
  }
  const VideoFrameHandle* handle = FrameHandleOf(*on_screen_);
  if (handle == nullptr) {
    return;
  }
  static_cast<void>(DrawFrame(*on_screen_, handle->Frame()));
}

void CanvasVideoSink::SetDisplaySettings(const DisplaySettings& display) {
  if (display.fit == fit_ && display.fill.colour == fill_) {
    return;
  }
  fit_ = display.fit;
  fill_ = display.fill.colour;
  RedrawHeldFrame();
}

VideoPlaybackQuality CanvasVideoSink::PlaybackQuality() const {
  return VideoPlaybackQuality{.presented_frames = presented_frames_,
                              .dropped_frames = refused_frames_};
}

}
