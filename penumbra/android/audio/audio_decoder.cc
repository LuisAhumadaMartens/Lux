#include "penumbra/android/audio_decoder.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_codec_input.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/codec_platform.h"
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

constexpr float kS16Scale = 1.0F / 32768.0F;
constexpr uint32_t kAndroidMaskShift = 2;
constexpr uint32_t kSpeakerBits = 11;

uint64_t SpeakerMask(uint32_t android_mask, int32_t channels) {
  const uint32_t mask = android_mask >> kAndroidMaskShift;
  if ((android_mask & ((1U << kAndroidMaskShift) - 1U)) != 0 ||
      (mask >> kSpeakerBits) != 0 || std::popcount(mask) != channels) {
    return 0;
  }
  return mask;
}

void DescribeSpeakers(DecodedAudioBuffer& buffer) {
  size_t channel = 0;
  for (uint32_t bit = 0; bit < kSpeakerBits; ++bit) {
    if (((buffer.channel_mask >> bit) & 1U) != 0 &&
        channel < buffer.channel_layout.size()) {
      buffer.channel_layout.at(channel++) = static_cast<AudioChannel>(bit + 1U);
    }
  }
}

bool SameAudioConfiguration(const StreamInfo& from, const StreamInfo& to) {
  const auto* before = std::get_if<AudioInfo>(&from.format);
  const auto* after = std::get_if<AudioInfo>(&to.format);
  return before != nullptr && after != nullptr && from.codec == to.codec &&
         from.aac_framing == to.aac_framing &&
         before->sample_rate == after->sample_rate &&
         before->channel_count == after->channel_count &&
         before->sample_format == after->sample_format &&
         std::ranges::equal(from.codec_config.span(), to.codec_config.span());
}

}

class AndroidAudioDecoder::Core final
    : public AudioCodecListener,
      public std::enable_shared_from_this<AndroidAudioDecoder::Core> {
 public:
  Core(std::shared_ptr<CodecSequence> sequence, const StreamInfo& info,
       SeekTicket ticket, std::shared_ptr<DecoderCallbacks> callbacks)
      : sequence_(std::move(sequence)),
        callbacks_(std::move(callbacks)),
        accepted_(info),
        track_id_(info.track_id),
        ticket_(ticket),
        active_ticket_(ticket) {}

  absl::Status Open(AudioCodecPlatform& platform,
                    const AudioCodecSetup& setup) {
    auto codec = platform.CreateCodec(setup, weak_from_this());
    if (!codec.ok()) {
      return codec.status();
    }
    codec_ = *std::move(codec);
    if (const absl::Status started = codec_->Start(); !started.ok()) {
      codec_.reset();
      return started;
    }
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
    for (const EncodedSample& sample : samples) {
      if (sample.encryption.has_value()) {
        return absl::UnimplementedError("protected samples need MediaDrm");
      }
      if (sample.config_change != nullptr &&
          !SameAudioConfiguration(accepted_, *sample.config_change)) {
        return absl::UnimplementedError("the change needs a new codec");
      }
    }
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

  void OnOutput(uint64_t epoch, AudioCodecOutput output) override {
    Post([epoch, output = std::move(output)](Core& core) {
      if (epoch != core.epoch_ || core.codec_ == nullptr) {
        return;
      }
      core.TakeOutput(output);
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

  absl::Status Restart(SeekTicket ticket) {
    if (codec_ == nullptr) {
      const std::scoped_lock lock(mutex_);
      return failure_.ok()
                 ? absl::FailedPreconditionError("decoder has no codec")
                 : failure_;
    }
    active_ticket_ = ticket;
    ++epoch_;
    queue_.clear();
    inputs_.clear();
    submitted_ = false;
    eos_pending_ = false;
    eos_queued_ = false;
    eos_reported_ = false;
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
    const EncodedSample& sample = queue_.front();
    const auto presentation = ToMediaTime(sample.pts, Rounding::kNearest);
    if (sample.data.span().empty() || !presentation.has_value() ||
        !presentation->is_finite()) {
      DropSample();
      Deliver(PortError{.status = absl::DataLossError("corrupted sample"),
                        .category = PortErrorCategory::kDecode,
                        .recovery = RecoveryHint::kTransient});
      return codec_ != nullptr;
    }
    const absl::Status status =
        codec_->QueueInput(inputs_.front(), sample.data.span(),
                           presentation->InMicroseconds(), false);
    if (!status.ok()) {
      Report(status);
      return false;
    }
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

  void TakeOutput(const AudioCodecOutput& output) {
    if (!output.data.empty()) {
      if (output.sample_rate <= 0 || output.channel_count <= 0) {
        Fail(absl::InternalError("the codec reported no output format"));
        return;
      }
      Emit(output);
    }
    if (output.end_of_stream && !eos_reported_ && codec_ != nullptr) {
      eos_reported_ = true;
      Deliver(StateChanged{.state = PlayerState::kEndOfStream,
                           .track_id = track_id_});
      return;
    }
    Feed();
  }

  void Emit(const AudioCodecOutput& output) {
    const size_t width = output.float_samples ? sizeof(float) : sizeof(int16_t);
    const auto channels = static_cast<size_t>(output.channel_count);
    const size_t frames = output.data.size() / (width * channels);
    if (frames == 0) {
      return;
    }
    auto samples = std::make_shared<std::vector<float>>(frames * channels);
    if (output.float_samples) {
      std::memcpy(samples->data(), output.data.data(),
                  samples->size() * sizeof(float));
    } else {
      for (size_t index = 0; index < samples->size(); ++index) {
        int16_t value = 0;
        std::memcpy(&value, &output.data[index * sizeof(value)], sizeof(value));
        (*samples)[index] = static_cast<float>(value) * kS16Scale;
      }
    }
    DecodedAudioBuffer buffer;
    buffer.presentation_time =
        MediaTime::FromMicroseconds(output.presentation_us);
    buffer.frame_count = static_cast<int32_t>(frames);
    buffer.sample_rate = output.sample_rate;
    buffer.channel_count = output.channel_count;
    buffer.channel_mask =
        SpeakerMask(output.channel_mask, output.channel_count);
    DescribeSpeakers(buffer);
    buffer.format = SampleFormat::kF32;
    buffer.planes.at(0) = reinterpret_cast<const uint8_t*>(samples->data());
    buffer.storage = std::move(samples);
    Deliver(std::move(buffer));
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

  const std::shared_ptr<CodecSequence> sequence_;
  const std::shared_ptr<DecoderCallbacks> callbacks_;
  const StreamInfo accepted_;
  const uint32_t track_id_;

  mutable std::mutex mutex_;
  bool stopped_ = false;
  SeekTicket ticket_;
  size_t grant_ = 0;
  bool eos_requested_ = false;
  absl::Status failure_;

  std::unique_ptr<AudioCodec> codec_;
  SeekTicket active_ticket_;
  uint64_t epoch_ = 0;
  std::deque<int32_t> inputs_;
  std::deque<EncodedSample> queue_;
  bool submitted_ = false;
  bool eos_pending_ = false;
  bool eos_queued_ = false;
  bool eos_reported_ = false;
};

absl::StatusOr<std::unique_ptr<Decoder>> AndroidAudioDecoder::Create(
    AudioCodecPlatform& platform,
    const std::shared_ptr<CodecSequence>& sequence, std::string decoder_name,
    const StreamConfig& config, SeekTicket ticket,
    std::shared_ptr<DecoderCallbacks> callbacks) {
  if (sequence == nullptr || callbacks == nullptr) {
    return absl::InvalidArgumentError(
        "a decoder needs a sequence and callbacks");
  }
  if (config.encryption_scheme.has_value()) {
    return absl::UnimplementedError("protected streams need MediaDrm");
  }
  auto setup = DescribeAudioInput(config.info);
  if (!setup.ok()) {
    return setup.status();
  }
  setup->decoder_name = std::move(decoder_name);
  auto core = std::make_shared<Core>(sequence, config.info, ticket,
                                     std::move(callbacks));
  absl::Status status;
  sequence->Run([&core, &platform, &setup, &status] {
    status = core->Open(platform, *setup);
  });
  if (!status.ok()) {
    return status;
  }
  return std::unique_ptr<Decoder>(new AndroidAudioDecoder(std::move(core)));
}

AndroidAudioDecoder::AndroidAudioDecoder(std::shared_ptr<Core> core)
    : core_(std::move(core)) {}

AndroidAudioDecoder::~AndroidAudioDecoder() { core_->Stop(); }

absl::Status AndroidAudioDecoder::WriteSamples(
    SeekTicket ticket, std::span<const EncodedSample> samples) {
  return core_->Write(ticket, samples);
}

absl::Status AndroidAudioDecoder::EndOfStream(SeekTicket ticket) {
  return core_->EndOfStream(ticket);
}

absl::Status AndroidAudioDecoder::Flush(SeekTicket ticket) {
  return core_->Flush(ticket);
}

absl::Status AndroidAudioDecoder::Stop() {
  core_->Stop();
  return absl::OkStatus();
}

}
