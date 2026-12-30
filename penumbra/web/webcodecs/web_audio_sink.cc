#include "penumbra/web/webcodecs/web_audio_sink.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/web/webcodecs/frame_output.h"

namespace penumbra::web {
namespace {

constexpr double kMicrosecondsPerSecond = 1'000'000.0;
constexpr int64_t kMaxDemandSamples =
    static_cast<int64_t>((size_t{1024} * 1024) / sizeof(float));
constexpr double kMaxDrainIntervalMs = 250.0;
constexpr double kMillisecondsPerSecond = 1'000.0;

TimeDelta DemandOutputLatency(const AudioDemand& demand, double context_time_s,
                              int32_t sample_rate) {
  if (sample_rate <= 0 || !std::isfinite(context_time_s) ||
      !std::isfinite(demand.context_time_s) ||
      !std::isfinite(demand.output_delay_s)) {
    return TimeDelta::Unknown();
  }
  const double elapsed_s =
      std::max(context_time_s - demand.context_time_s, 0.0);
  const double queued_s =
      static_cast<double>(std::max<int64_t>(demand.frames_queued, 0)) /
      sample_rate;
  const double latency_s =
      std::max(demand.output_delay_s + std::max(queued_s, elapsed_s), 0.0);
  const double micros = latency_s * kMicrosecondsPerSecond;
  if (micros >= static_cast<double>(std::numeric_limits<int64_t>::max())) {
    return TimeDelta::Unknown();
  }
  return TimeDelta::FromMicroseconds(std::llround(micros));
}

}

class WebAudioSink::DemandHandler final : public AudioOutputSink {
 public:
  explicit DemandHandler(WebAudioSink* sink) : sink_(sink) {}

  void OnDemand(const AudioDemand& demand) override {
    if (sink_ != nullptr) {
      sink_->OnDemand(demand);
    }
  }

  void OnStateChanged(AudioOutputState state,
                      std::string_view message) override {
    if (sink_ != nullptr) {
      sink_->OnStateChanged(state, message);
    }
  }

  void Detach() { sink_ = nullptr; }

 private:
  WebAudioSink* sink_;
};

WebAudioSink::WebAudioSink(std::unique_ptr<AudioOutputDriver> driver,
                           AudioErrorCallback on_error,
                           AudioOutputSettings settings)
    : driver_(std::move(driver)),
      on_error_(std::move(on_error)),
      settings_(settings) {}

WebAudioSink::~WebAudioSink() { Release(); }

absl::Status WebAudioSink::Start(AudioInfo format,
                                 std::shared_ptr<AudioSource> audio) {
  if (driver_ == nullptr) {
    return absl::FailedPreconditionError("The audio sink is stopped");
  }
  if (source_ != nullptr) {
    return absl::FailedPreconditionError("The audio sink is already started");
  }
  if (audio == nullptr) {
    return absl::InvalidArgumentError("An audio sink needs an audio source");
  }
  if (format.sample_rate <= 0 || format.channel_count <= 0) {
    return absl::InvalidArgumentError(
        "An audio sink needs a positive sample rate and channel count");
  }
  if (format.channel_count > kMaxDemandSamples) {
    return absl::UnimplementedError(
        "An audio frame exceeds the transfer buffer");
  }
  if (format.sample_format != SampleFormat::kF32) {
    return absl::UnimplementedError(
        "The web audio sink plays interleaved 32-bit float samples");
  }
  auto handler = std::make_shared<DemandHandler>(this);
  absl::Status opened =
      driver_->Open(AudioOutputFormat{.sample_rate = format.sample_rate,
                                      .channel_count = format.channel_count,
                                      .latency_hint = settings_.latency_hint,
                                      .queue_ms = std::clamp(settings_.queue_ms,
                                                             kMinAudioQueueMs,
                                                             kMaxAudioQueueMs)},
                    handler);
  if (!opened.ok()) {
    handler->Detach();
    driver_->Close();
    return opened;
  }
  handler_ = std::move(handler);
  source_ = std::move(audio);
  format_ = format;
  return absl::OkStatus();
}

absl::StatusOr<TimeDelta> WebAudioSink::GetOutputLatency() const {
  return latency_;
}

bool WebAudioSink::OutputLatencyIncludesQueue() const {
  return latency_includes_queue_;
}

absl::Status WebAudioSink::Stop() {
  Release();
  return absl::OkStatus();
}

void WebAudioSink::Release() {
  if (handler_ != nullptr) {
    handler_->Detach();
    handler_.reset();
  }
  source_.reset();
  latency_ = TimeDelta::Unknown();
  latency_includes_queue_ = false;
  StopDraining();
  unmuted_without_sound_ = false;
  resume_requested_ = false;
  awaiting_first_demand_ = false;
  if (driver_ != nullptr) {
    driver_->Close();
    driver_.reset();
  }
  std::vector<float>().swap(scratch_);
}

void WebAudioSink::Resume() {
  if (source_ == nullptr) {
    return;
  }
  resume_requested_ = true;
  if (!paused_ && driver_->State() == AudioOutputState::kRunning) {
    return;
  }
  if (paused_) {
    awaiting_first_demand_ = !driver_->HasPendingFrames();
  }
  paused_ = false;
  driver_->Resume();
}

bool WebAudioSink::StartRefused() const {
  return source_ != nullptr && resume_requested_ && !paused_ && !Silent() &&
         driver_->State() == AudioOutputState::kNotAllowed;
}

bool WebAudioSink::AwaitingFirstDemand() const {
  if (source_ == nullptr || !awaiting_first_demand_ || paused_ || Silent()) {
    return false;
  }
  const AudioOutputState state = driver_->State();
  return state == AudioOutputState::kSuspended ||
         state == AudioOutputState::kRunning;
}

void WebAudioSink::Pause() {
  if (source_ == nullptr || paused_) {
    return;
  }
  paused_ = true;
  driver_->Pause();
}

bool WebAudioSink::HasPendingFrames() const {
  return source_ != nullptr && driver_->HasPendingFrames();
}

void WebAudioSink::Flush() {
  if (source_ == nullptr) {
    return;
  }
  epoch_ = driver_->Discard();
  awaiting_first_demand_ = true;
  latency_ = TimeDelta::Unknown();
  latency_includes_queue_ = false;
  drain_remainder_frames_ = 0.0;
}

void WebAudioSink::SetMuted(bool muted) {
  if (muted == muted_) {
    return;
  }
  muted_ = muted;
  if (muted) {
    unmuted_without_sound_ = false;
    return;
  }
  if (source_ == nullptr || !resume_requested_) {
    return;
  }
  const AudioOutputState state = driver_->State();
  if (state != AudioOutputState::kSuspended &&
      state != AudioOutputState::kNotAllowed) {
    return;
  }
  unmuted_without_sound_ = true;
  driver_->Resume();
}

bool WebAudioSink::Silent() const { return muted_ || unmuted_without_sound_; }

bool WebAudioSink::Draining() const {
  if (source_ == nullptr || paused_ || !resume_requested_ || !Silent()) {
    return false;
  }
  const AudioOutputState state = driver_->State();
  return state == AudioOutputState::kSuspended ||
         state == AudioOutputState::kNotAllowed;
}

void WebAudioSink::StopDraining() {
  drained_at_ms_.reset();
  drain_remainder_frames_ = 0.0;
}

void WebAudioSink::Drain(double timestamp_ms) {
  if (!Draining()) {
    StopDraining();
    return;
  }
  if (!std::isfinite(timestamp_ms)) {
    return;
  }
  if (!drained_at_ms_.has_value() || timestamp_ms < *drained_at_ms_) {
    drained_at_ms_ = timestamp_ms;
    return;
  }
  const double elapsed_ms =
      std::min(timestamp_ms - *drained_at_ms_, kMaxDrainIntervalMs);
  drained_at_ms_ = timestamp_ms;
  const double exact_frames =
      (elapsed_ms * static_cast<double>(format_.sample_rate) /
       kMillisecondsPerSecond) +
      drain_remainder_frames_;
  const double whole_frames = std::floor(exact_frames);
  drain_remainder_frames_ = exact_frames - whole_frames;
  const int64_t channels = format_.channel_count;
  const int64_t chunk_frames = kMaxDemandSamples / channels;
  const auto frame_bytes = static_cast<size_t>(channels) * sizeof(float);
  auto remaining = static_cast<int64_t>(whole_frames);
  bool read_frames = false;
  while (remaining > 0) {
    const int64_t frames = std::min(remaining, chunk_frames);
    scratch_.resize(static_cast<size_t>(frames * channels));
    const std::span<uint8_t> destination(
        reinterpret_cast<uint8_t*>(scratch_.data()),
        scratch_.size() * sizeof(float));
    const size_t bytes =
        std::min(source_->Read(destination), destination.size());
    const auto frames_read = static_cast<int64_t>(bytes / frame_bytes);
    read_frames = read_frames || frames_read > 0;
    if (frames_read < frames) {
      break;
    }
    remaining -= frames;
  }
  if (read_frames) {
    latency_ = TimeDelta::Zero();
    latency_includes_queue_ = false;
  }
}

void WebAudioSink::OnDemand(const AudioDemand& demand) {
  if (source_ == nullptr || demand.epoch < epoch_) {
    return;
  }
  epoch_ = demand.epoch;
  const int64_t channels = format_.channel_count;
  const auto frames =
      std::min<int64_t>({demand.frames_wanted, format_.sample_rate,
                         kMaxDemandSamples / channels});
  if (frames <= 0) {
    return;
  }
  awaiting_first_demand_ = false;
  scratch_.resize(static_cast<size_t>(frames * channels));
  const std::span<uint8_t> destination(
      reinterpret_cast<uint8_t*>(scratch_.data()),
      scratch_.size() * sizeof(float));
  const double read_time = driver_->ContextTime();
  const size_t bytes = std::min(source_->Read(destination), destination.size());
  const auto frame_bytes = static_cast<size_t>(channels) * sizeof(float);
  const size_t frames_read = bytes / frame_bytes;
  if (frames_read == 0) {
    return;
  }
  const absl::Status written = driver_->Write(
      demand.epoch,
      std::span<const float>(scratch_.data(),
                             frames_read * static_cast<size_t>(channels)));
  if (written.ok()) {
    latency_ = DemandOutputLatency(demand, read_time, format_.sample_rate);
    latency_includes_queue_ = latency_.is_finite();
    return;
  }
  latency_ = TimeDelta::Unknown();
  latency_includes_queue_ = false;
  if (on_error_ != nullptr) {
    on_error_(PortError{.status = written,
                        .category = PortErrorCategory::kOutput,
                        .recovery = RecoveryHint::kRecreate});
  }
}

void WebAudioSink::OnStateChanged(AudioOutputState state,
                                  std::string_view message) {
  if (source_ == nullptr) {
    return;
  }
  if (state == AudioOutputState::kRunning) {
    unmuted_without_sound_ = false;
    StopDraining();
    return;
  }
  if (on_error_ == nullptr) {
    return;
  }
  if (state == AudioOutputState::kFailed) {
    on_error_(PortError{.status = absl::UnavailableError(message),
                        .category = PortErrorCategory::kOutput,
                        .recovery = RecoveryHint::kRecreate});
    return;
  }
  if (state != AudioOutputState::kNotAllowed || Silent()) {
    return;
  }
  on_error_(PortError{
      .status = absl::PermissionDeniedError(
          message.empty() ? std::string("The browser did not allow audio to "
                                        "start without a user gesture")
                          : std::string(message)),
      .category = PortErrorCategory::kPlatform,
      .recovery = RecoveryHint::kTransient});
}

}
