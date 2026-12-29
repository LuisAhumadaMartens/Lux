#include "penumbra/android/video_decoder.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/codec_input.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/output_lease.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

constexpr int32_t kUnknownWidth = 1920;
constexpr int32_t kUnknownHeight = 1080;

struct CodedSize {
  int32_t width = 0;
  int32_t height = 0;
};

CodedSize SizeOf(const VideoInfo& video) {
  if (video.coded_width > 0 && video.coded_height > 0) {
    return {.width = video.coded_width, .height = video.coded_height};
  }
  if (video.display_width > 0 && video.display_height > 0) {
    return {.width = video.display_width, .height = video.display_height};
  }
  return {.width = kUnknownWidth, .height = kUnknownHeight};
}

bool CarriesParameterSets(CodecId codec) {
  return codec == CodecId::kH264 || codec == CodecId::kHevc;
}

}

class AndroidVideoDecoder::Core final
    : public CodecListener,
      public SurfaceClient,
      public LeaseTarget,
      public std::enable_shared_from_this<AndroidVideoDecoder::Core> {
 public:
  Core(std::shared_ptr<AndroidVideoOutput> output, const StreamInfo& info,
       SeekTicket ticket, std::shared_ptr<DecoderCallbacks> callbacks)
      : output_(std::move(output)),
        sequence_(output_->Sequence()),
        callbacks_(std::move(callbacks)),
        track_id_(info.track_id),
        codec_id_(info.codec),
        ticket_(ticket),
        accepted_(info),
        active_ticket_(ticket) {}

  absl::Status Open(const std::string& decoder_name) {
    auto format = DescribeCodecInput(accepted_);
    if (!format.ok()) {
      return format.status();
    }
    format_ = *std::move(format);
    const auto* video = std::get_if<VideoInfo>(&accepted_.format);
    if (video == nullptr) {
      return absl::InvalidArgumentError("not a video stream");
    }
    const CodedSize size = SizeOf(*video);
    width_ = size.width;
    height_ = size.height;
    color_ = video->color;
    const auto surface = output_->CurrentSurface();
    if (!surface.ok()) {
      return surface.status();
    }
    const CodecSetup setup{
        .decoder_name = decoder_name,
        .mime = std::string(format_.mime),
        .width = size.width,
        .height = size.height,
        .rotation_degrees = VideoRotationDegrees(video->rotation),
        .codec_specific_data = format_.codec_specific_data};
    auto codec =
        output_->Platform().CreateCodec(setup, **surface, weak_from_this());
    if (!codec.ok()) {
      return codec.status();
    }
    codec_ = *std::move(codec);
    limits_ = codec_->Limits();
    if (const absl::Status started = codec_->Start(); !started.ok()) {
      codec_.reset();
      return started;
    }
    output_->Attach(shared_from_this());
    Post([](Core& core) { core.Grant(); });
    return absl::OkStatus();
  }

  absl::Status Write(SeekTicket ticket,
                     std::span<const EncodedSample> samples) {
    const std::scoped_lock lock(mutex_);
    if (IsStale(ticket)) {
      return absl::OkStatus();
    }
    if (const absl::Status status = Check(ticket); !status.ok()) {
      return status;
    }
    if (samples.empty() || samples.size() > grant_) {
      return absl::InvalidArgumentError("write does not match the grant");
    }
    StreamInfo next = accepted_;
    for (const EncodedSample& sample : samples) {
      if (sample.encryption.has_value()) {
        return absl::UnimplementedError("protected samples need MediaDrm");
      }
      if (sample.config_change == nullptr) {
        continue;
      }
      if (const absl::Status status =
              CheckConfigChange(next, *sample.config_change);
          !status.ok()) {
        return status;
      }
      next = *sample.config_change;
    }
    accepted_ = std::move(next);
    grant_ = 0;
    Post([batch = std::vector<EncodedSample>(samples.begin(), samples.end()),
          ticket](Core& core) {
      if (ticket != core.active_ticket_ || core.codec_ == nullptr) {
        return;
      }
      core.queue_.insert(core.queue_.end(), batch.begin(), batch.end());
      core.Feed();
    });
    return absl::OkStatus();
  }

  absl::Status EndOfStream(SeekTicket ticket) {
    const std::scoped_lock lock(mutex_);
    if (IsStale(ticket)) {
      return absl::OkStatus();
    }
    if (const absl::Status status = Check(ticket); !status.ok()) {
      return status;
    }
    if (grant_ == 0 || eos_requested_) {
      return absl::FailedPreconditionError("end of stream without a grant");
    }
    grant_ = 0;
    eos_requested_ = true;
    Post([ticket](Core& core) {
      if (ticket != core.active_ticket_ || core.codec_ == nullptr) {
        return;
      }
      core.eos_pending_ = true;
      core.Feed();
    });
    return absl::OkStatus();
  }

  absl::Status Flush(SeekTicket ticket) {
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_) {
        return absl::FailedPreconditionError("decoder is stopped");
      }
      if (ticket <= ticket_) {
        return absl::InvalidArgumentError("flush ticket must increase");
      }
      ticket_ = ticket;
      grant_ = 0;
      eos_requested_ = false;
    }
    absl::Status status;
    sequence_->Run([this, ticket, &status] { status = Restart(ticket); });
    return status;
  }

  void Stop() {
    {
      const std::scoped_lock lock(mutex_);
      stopped_ = true;
    }
    sequence_->Run([this] { Close(); });
  }

  void OnInputAvailable(uint64_t epoch, int32_t index) override {
    Post([epoch, index](Core& core) {
      if (epoch != core.epoch_ || core.codec_ == nullptr) {
        return;
      }
      core.inputs_.push_back(index);
      core.Feed();
    });
  }

  void OnOutputAvailable(uint64_t epoch, CodecOutput output) override {
    Post([epoch, output](Core& core) {
      if (epoch != core.epoch_ || core.codec_ == nullptr) {
        return;
      }
      core.TakeOutput(output);
    });
  }

  void OnOutputSize(int32_t width, int32_t height) override {
    Post([width, height](Core& core) {
      if (width > 0 && height > 0) {
        core.width_ = width;
        core.height_ = height;
      }
    });
  }

  void OnCodecError(absl::Status status, bool transient) override {
    Post([status = std::move(status), transient](Core& core) {
      if (core.codec_ == nullptr) {
        return;
      }
      if (transient) {
        core.Feed();
        return;
      }
      core.Fail(status);
    });
  }

  absl::Status MoveTo(const VideoSurface& surface) override {
    return codec_ == nullptr ? absl::OkStatus() : codec_->SetSurface(surface);
  }

  void Abandon(const absl::Status& cause) override {
    if (codec_ != nullptr) {
      Fail(cause);
    }
  }

  void ReleaseLease(uint64_t epoch, int32_t index,
                    std::optional<int64_t> render_time_ns) override {
    if (epoch != epoch_ || codec_ == nullptr) {
      return;
    }
    if (!output_->HasWindow()) {
      render_time_ns.reset();
    }
    const absl::Status status = codec_->ReleaseOutput(index, render_time_ns);
    if (!status.ok() && !absl::IsUnavailable(status)) {
      Fail(status);
    }
  }

 private:
  template <typename Task>
  void Post(Task task) {
    sequence_->Post(
        [weak = weak_from_this(), task = std::move(task)]() mutable {
          if (const auto core = weak.lock()) {
            task(*core);
          }
        });
  }

  bool IsStale(SeekTicket ticket) const {
    return !stopped_ && ticket < ticket_;
  }

  absl::Status Check(SeekTicket ticket) const {
    if (stopped_) {
      return absl::FailedPreconditionError("decoder is stopped");
    }
    if (!failure_.ok()) {
      return failure_;
    }
    if (ticket != ticket_) {
      return absl::InvalidArgumentError("wrong decoder ticket");
    }
    return absl::OkStatus();
  }

  absl::Status CheckConfigChange(const StreamInfo& from,
                                 const StreamInfo& to) const {
    const auto* before = std::get_if<VideoInfo>(&from.format);
    const auto* after = std::get_if<VideoInfo>(&to.format);
    if (before == nullptr || after == nullptr || from.codec != to.codec ||
        from.nal_unit_framing != to.nal_unit_framing || !limits_.adaptive ||
        before->color != after->color || before->rotation != after->rotation) {
      return absl::UnimplementedError("the change needs a new codec");
    }
    const CodedSize size = SizeOf(*after);
    if (size.width > limits_.max_width || size.height > limits_.max_height) {
      return absl::UnimplementedError(
          "the new size exceeds the configured codec");
    }
    return DescribeCodecInput(to).status();
  }

  absl::Status Restart(SeekTicket ticket) {
    if (codec_ == nullptr) {
      const std::scoped_lock lock(mutex_);
      return failure_.ok()
                 ? absl::FailedPreconditionError("decoder has no codec")
                 : failure_;
    }
    for (const EncodedSample& sample : queue_) {
      if (sample.config_change != nullptr) {
        if (auto format = DescribeCodecInput(*sample.config_change);
            format.ok()) {
          format_ = *std::move(format);
        }
      }
    }
    active_ticket_ = ticket;
    ++epoch_;
    queue_.clear();
    inputs_.clear();
    durations_.clear();
    eos_pending_ = false;
    eos_queued_ = false;
    eos_reported_ = false;
    prepend_config_ = true;
    if (const absl::Status status = codec_->Flush(epoch_); !status.ok()) {
      {
        const std::scoped_lock lock(mutex_);
        failure_ = status;
      }
      Close();
      return status;
    }
    Post([](Core& core) { core.Grant(); });
    return absl::OkStatus();
  }

  void Close() {
    codec_.reset();
    queue_.clear();
    inputs_.clear();
    durations_.clear();
  }

  void Grant() {
    if (codec_ == nullptr || !queue_.empty() || eos_pending_) {
      return;
    }
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_ || ticket_ != active_ticket_ || grant_ != 0 ||
          eos_requested_) {
        return;
      }
      grant_ = kGrantSamples;
    }
    Deliver(NeedsData{.track_id = track_id_, .max_samples = kGrantSamples});
  }

  void Feed() {
    while (codec_ != nullptr && !inputs_.empty()) {
      if (!queue_.empty()) {
        if (!FeedSample()) {
          return;
        }
        continue;
      }
      if (!eos_pending_ || eos_queued_) {
        break;
      }
      const absl::Status status =
          codec_->QueueInput(inputs_.front(), {}, 0, true);
      if (!status.ok()) {
        Report(status);
        return;
      }
      inputs_.pop_front();
      eos_queued_ = true;
    }
    if (submitted_) {
      submitted_ = false;
      Grant();
    }
  }

  bool FeedSample() {
    EncodedSample& sample = queue_.front();
    if (sample.config_change != nullptr) {
      auto format = DescribeCodecInput(*sample.config_change);
      if (!format.ok()) {
        Fail(format.status());
        return false;
      }
      format_ = *std::move(format);
      prepend_config_ = true;
      sample.config_change = nullptr;
    }
    std::vector<uint8_t> storage;
    std::span<const uint8_t> data;
    const auto presentation = ToMediaTime(sample.pts, Rounding::kNearest);
    const absl::Status converted =
        ConvertCodecInput(format_, sample.data.span(), storage, data);
    if (!converted.ok() || !presentation.has_value() ||
        !presentation->is_finite()) {
      DropSample();
      Deliver(PortError{.status = absl::DataLossError("corrupted sample"),
                        .category = PortErrorCategory::kDecode,
                        .recovery = RecoveryHint::kTransient});
      return codec_ != nullptr;
    }
    std::vector<uint8_t> prefixed;
    if (prepend_config_ && sample.key_frame &&
        CarriesParameterSets(codec_id_)) {
      prefixed = JoinCodecSpecificData(format_);
      prefixed.insert(prefixed.end(), data.begin(), data.end());
      data = prefixed;
    }
    const absl::Status status = codec_->QueueInput(
        inputs_.front(), data, presentation->InMicroseconds(), false);
    if (!status.ok()) {
      Report(status);
      return false;
    }
    if (sample.key_frame) {
      prepend_config_ = false;
    }
    durations_[presentation->InMicroseconds()] =
        ToTimeDelta(sample.duration, Rounding::kNearest)
            .value_or(TimeDelta::Unknown());
    inputs_.pop_front();
    DropSample();
    return true;
  }

  void DropSample() {
    queue_.pop_front();
    submitted_ = submitted_ || queue_.empty();
  }

  void Report(const absl::Status& status) {
    if (!absl::IsUnavailable(status)) {
      Fail(status);
    }
  }

  void TakeOutput(const CodecOutput& output) {
    if (output.has_picture) {
      DecodedVideoFrame frame;
      frame.presentation_time =
          MediaTime::FromMicroseconds(output.presentation_us);
      if (const auto found = durations_.find(output.presentation_us);
          found != durations_.end()) {
        frame.duration = found->second;
        durations_.erase(durations_.begin(), std::next(found));
      }
      frame.width = width_;
      frame.height = height_;
      frame.format = PixelFormat::kOpaque;
      frame.color = color_;
      frame.storage = std::make_shared<const OutputLease>(
          sequence_, weak_from_this(), epoch_, output.index);
      Deliver(std::move(frame));
    } else if (const absl::Status status =
                   codec_->ReleaseOutput(output.index, std::nullopt);
               !status.ok()) {
      Report(status);
    }
    if (output.end_of_stream && !eos_reported_ && codec_ != nullptr) {
      eos_reported_ = true;
      Deliver(StateChanged{.state = PlayerState::kEndOfStream,
                           .track_id = track_id_});
      return;
    }
    Feed();
  }

  void Fail(const absl::Status& status) {
    {
      const std::scoped_lock lock(mutex_);
      failure_ = status;
    }
    Close();
    Deliver(PortError{.status = status,
                      .category = PortErrorCategory::kDecode,
                      .recovery = RecoveryHint::kRecreate});
  }

  void Deliver(decltype(DecoderEvent::detail) detail) {
    const absl::Status status = callbacks_->OnDecoded(
        {.ticket = active_ticket_, .detail = std::move(detail)});
    if (!status.ok()) {
      const std::scoped_lock lock(mutex_);
      if (failure_.ok()) {
        failure_ = status;
      }
    }
  }

  const std::shared_ptr<AndroidVideoOutput> output_;
  const std::shared_ptr<CodecSequence> sequence_;
  const std::shared_ptr<DecoderCallbacks> callbacks_;
  const uint32_t track_id_;
  const CodecId codec_id_;

  mutable std::mutex mutex_;
  bool stopped_ = false;
  SeekTicket ticket_;
  size_t grant_ = 0;
  bool eos_requested_ = false;
  absl::Status failure_;
  StreamInfo accepted_;

  std::unique_ptr<VideoCodec> codec_;
  CodecLimits limits_;
  CodecInputFormat format_;
  SeekTicket active_ticket_;
  uint64_t epoch_ = 0;
  std::deque<int32_t> inputs_;
  std::deque<EncodedSample> queue_;
  std::map<int64_t, TimeDelta> durations_;
  ColorSpace color_;
  int32_t width_ = 0;
  int32_t height_ = 0;
  bool submitted_ = false;
  bool prepend_config_ = false;
  bool eos_pending_ = false;
  bool eos_queued_ = false;
  bool eos_reported_ = false;
};

absl::StatusOr<std::unique_ptr<Decoder>> AndroidVideoDecoder::Create(
    std::shared_ptr<AndroidVideoOutput> output, std::string decoder_name,
    const StreamConfig& config, SeekTicket ticket,
    std::shared_ptr<DecoderCallbacks> callbacks) {
  if (output == nullptr || callbacks == nullptr) {
    return absl::InvalidArgumentError("a decoder needs output and callbacks");
  }
  if (config.encryption_scheme.has_value()) {
    return absl::UnimplementedError("protected streams need MediaDrm");
  }
  if (config.output_mode != OutputMode::kPunchOut) {
    return absl::UnimplementedError("MediaCodec video is punch-out only");
  }
  const std::shared_ptr<CodecSequence> sequence = output->Sequence();
  auto core = std::make_shared<Core>(std::move(output), config.info, ticket,
                                     std::move(callbacks));
  absl::Status status;
  sequence->Run(
      [&core, &decoder_name, &status] { status = core->Open(decoder_name); });
  if (!status.ok()) {
    return status;
  }
  return std::unique_ptr<Decoder>(new AndroidVideoDecoder(std::move(core)));
}

AndroidVideoDecoder::AndroidVideoDecoder(std::shared_ptr<Core> core)
    : core_(std::move(core)) {}

AndroidVideoDecoder::~AndroidVideoDecoder() { core_->Stop(); }

absl::Status AndroidVideoDecoder::WriteSamples(
    SeekTicket ticket, std::span<const EncodedSample> samples) {
  return core_->Write(ticket, samples);
}

absl::Status AndroidVideoDecoder::EndOfStream(SeekTicket ticket) {
  return core_->EndOfStream(ticket);
}

absl::Status AndroidVideoDecoder::Flush(SeekTicket ticket) {
  return core_->Flush(ticket);
}

absl::Status AndroidVideoDecoder::Stop() {
  core_->Stop();
  return absl::OkStatus();
}

}
