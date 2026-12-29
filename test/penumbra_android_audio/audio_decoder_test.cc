#include "penumbra/android/audio_decoder.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "fake_audio.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/pcm_audio_codec.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra_android_video/fake_codec.h"

namespace penumbra::android {
namespace {

constexpr uint32_t kTrack = 2;

class Recorder final : public DecoderCallbacks {
 public:
  absl::Status OnDecoded(DecoderEvent event) override {
    events.push_back(std::move(event));
    return delivery;
  }

  absl::Status delivery;

  template <typename T>
  [[nodiscard]] std::vector<T> All() const {
    std::vector<T> matching;
    for (const DecoderEvent& event : events) {
      if (const auto* detail = std::get_if<T>(&event.detail)) {
        matching.push_back(*detail);
      }
    }
    return matching;
  }

  std::vector<DecoderEvent> events;
};

StreamInfo Aac() {
  StreamInfo info;
  info.track_id = kTrack;
  info.codec = CodecId::kAac;
  info.aac_framing = AacFraming::kRaw;
  const std::vector<uint8_t> config = {0x11, 0x90};
  info.codec_config = SharedBytes::Copy(config);
  info.format = AudioInfo{.sample_rate = 48'000,
                          .channel_count = 2,
                          .channel_mask = 0,
                          .sample_format = SampleFormat::kF32};
  return info;
}

EncodedSample Sample(int64_t micros) {
  EncodedSample sample;
  sample.track_id = kTrack;
  sample.pts = {.value = micros, .time_base = kMicrosecondTimeBase};
  sample.dts = sample.pts;
  sample.duration = {.value = 21'333, .time_base = kMicrosecondTimeBase};
  sample.key_frame = true;
  const std::vector<uint8_t> payload = {1, 2, 3};
  sample.data = SharedBytes::Copy(payload);
  return sample;
}

template <typename T>
std::vector<uint8_t> Pcm(const std::vector<T>& values) {
  std::vector<uint8_t> bytes(values.size() * sizeof(T));
  std::memcpy(bytes.data(), values.data(), bytes.size());
  return bytes;
}

std::vector<float> Samples(const DecodedAudioBuffer& buffer) {
  std::vector<float> samples(static_cast<size_t>(buffer.frame_count) *
                             static_cast<size_t>(buffer.channel_count));
  std::memcpy(samples.data(), buffer.planes.at(0),
              samples.size() * sizeof(float));
  return samples;
}

class AudioDecoderTest : public testing::Test {
 protected:
  AudioDecoderTest()
      : script_(std::make_shared<AudioCodecScript>()),
        platform_(script_),
        sequence_(std::make_shared<FakeSequence>()),
        recorder_(std::make_shared<Recorder>()) {}

  absl::StatusOr<std::unique_ptr<Decoder>> Create(const StreamConfig& config) {
    return AndroidAudioDecoder::Create(platform_, sequence_, "c2.test.decoder",
                                       config, 1, recorder_);
  }

  void Open() {
    StreamConfig config;
    config.info = Aac();
    auto decoder = Create(config);
    ASSERT_TRUE(decoder.ok()) << decoder.status();
    decoder_ = *std::move(decoder);
    sequence_->Drain();
  }

  AudioCodecListener& Codec() { return *script_->listener.lock(); }

  void Offer(uint64_t epoch, int32_t index) {
    Codec().OnInputAvailable(epoch, index);
    sequence_->Drain();
  }

  void Produce(uint64_t epoch, AudioCodecOutput output) {
    Codec().OnOutput(epoch, std::move(output));
    sequence_->Drain();
  }

  static AudioCodecOutput Stereo(std::vector<uint8_t> data) {
    AudioCodecOutput output;
    output.presentation_us = 1'000;
    output.sample_rate = 48'000;
    output.channel_count = 2;
    output.channel_mask = 0xC;
    output.data = std::move(data);
    return output;
  }

  std::shared_ptr<AudioCodecScript> script_;
  FakeAudioCodecPlatform platform_;
  std::shared_ptr<FakeSequence> sequence_;
  std::shared_ptr<Recorder> recorder_;
  std::unique_ptr<Decoder> decoder_;
};

StreamInfo PcmInfo(SampleFormat format, uint64_t channel_mask = 0) {
  StreamInfo info;
  info.track_id = kTrack;
  info.codec = CodecId::kPcm;
  info.format = AudioInfo{.sample_rate = 48'000,
                          .channel_count = 2,
                          .channel_mask = channel_mask,
                          .sample_format = format};
  return info;
}

EncodedSample PcmSample(int64_t micros, const std::vector<uint8_t>& payload) {
  EncodedSample sample = Sample(micros);
  sample.data = SharedBytes::Copy(payload);
  return sample;
}

class PcmAudioDecoderTest : public testing::Test {
 protected:
  void Open(SampleFormat format, uint64_t channel_mask = 0) {
    StreamConfig config;
    config.info = PcmInfo(format, channel_mask);
    auto decoder = AndroidAudioDecoder::Create(platform_, sequence_,
                                               std::string(kPcmDecoderName),
                                               config, 1, recorder_);
    ASSERT_TRUE(decoder.ok()) << decoder.status();
    decoder_ = *std::move(decoder);
    sequence_->Drain();
  }

  std::vector<float> Decode(const std::vector<uint8_t>& payload) {
    const std::vector<EncodedSample> samples = {PcmSample(5'000, payload)};
    EXPECT_TRUE(decoder_->WriteSamples(1, samples).ok());
    sequence_->Drain();
    const auto buffers = recorder_->All<DecodedAudioBuffer>();
    return buffers.empty() ? std::vector<float>{} : Samples(buffers.back());
  }

  PcmAudioCodecPlatform platform_;
  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::shared_ptr<Recorder> recorder_ = std::make_shared<Recorder>();
  std::unique_ptr<Decoder> decoder_;
};

TEST_F(PcmAudioDecoderTest, ConvertsUnsignedEightBitSamples) {
  Open(SampleFormat::kU8);
  EXPECT_EQ(Decode({0, 128, 192, 255}),
            (std::vector<float>{-1.0F, 0.0F, 0.5F, 127.0F / 128.0F}));
}

TEST_F(PcmAudioDecoderTest, ConvertsSixteenBitSamples) {
  Open(SampleFormat::kS16);
  EXPECT_EQ(Decode(Pcm<int16_t>({-32768, 0, 16384, -8192})),
            (std::vector<float>{-1.0F, 0.0F, 0.5F, -0.25F}));
}

TEST_F(PcmAudioDecoderTest, ConvertsThirtyTwoBitSamples) {
  Open(SampleFormat::kS32);
  EXPECT_EQ(Decode(Pcm<int32_t>({INT32_MIN, 0, 1 << 30, -(1 << 29)})),
            (std::vector<float>{-1.0F, 0.0F, 0.5F, -0.25F}));
}

TEST_F(PcmAudioDecoderTest, PassesFloatSamplesThrough) {
  Open(SampleFormat::kF32);
  EXPECT_EQ(Decode(Pcm<float>({-1.0F, 0.125F, 0.75F, 0.0F})),
            (std::vector<float>{-1.0F, 0.125F, 0.75F, 0.0F}));
}

TEST_F(PcmAudioDecoderTest, KeepsTheTimeFormatAndSpeakersAndGrantsAgain) {
  Open(SampleFormat::kS16, 0x3);
  Decode(Pcm<int16_t>({1, 2, 3, 4}));
  const auto buffers = recorder_->All<DecodedAudioBuffer>();
  ASSERT_EQ(buffers.size(), 1U);
  EXPECT_EQ(buffers[0].presentation_time, MediaTime::FromMicroseconds(5'000));
  EXPECT_EQ(buffers[0].frame_count, 2);
  EXPECT_EQ(buffers[0].sample_rate, 48'000);
  EXPECT_EQ(buffers[0].channel_count, 2);
  EXPECT_EQ(buffers[0].channel_mask, 0x3U);
  EXPECT_EQ(buffers[0].format, SampleFormat::kF32);
  EXPECT_EQ(recorder_->All<NeedsData>().size(), 2U);
}

TEST_F(PcmAudioDecoderTest, DecodesAWholeGrantAndEndsTheStreamOnce) {
  Open(SampleFormat::kS16);
  const std::vector<EncodedSample> samples(AndroidAudioDecoder::kGrantSamples,
                                           PcmSample(0, Pcm<int16_t>({1, 2})));
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  sequence_->Drain();
  EXPECT_EQ(recorder_->All<DecodedAudioBuffer>().size(),
            AndroidAudioDecoder::kGrantSamples);
  ASSERT_TRUE(decoder_->EndOfStream(1).ok());
  sequence_->Drain();
  const auto states = recorder_->All<StateChanged>();
  ASSERT_EQ(states.size(), 1U);
  EXPECT_EQ(states[0].state, PlayerState::kEndOfStream);
}

TEST_F(PcmAudioDecoderTest, FlushIgnoresTheOldTicketAndGrantsAfresh) {
  Open(SampleFormat::kS16);
  const std::vector<EncodedSample> samples = {
      PcmSample(0, Pcm<int16_t>({1, 2}))};
  ASSERT_TRUE(decoder_->Flush(2).ok());
  sequence_->Drain();
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  sequence_->Drain();
  EXPECT_TRUE(recorder_->All<DecodedAudioBuffer>().empty());
  ASSERT_TRUE(decoder_->WriteSamples(2, samples).ok());
  sequence_->Drain();
  EXPECT_EQ(recorder_->All<DecodedAudioBuffer>().size(), 1U);
}

TEST_F(PcmAudioDecoderTest, ADifferentSampleFormatNeedsANewDecoder) {
  Open(SampleFormat::kS16);
  EncodedSample changed = PcmSample(0, Pcm<int32_t>({1, 2}));
  changed.config_change =
      std::make_shared<const StreamInfo>(PcmInfo(SampleFormat::kS32));
  EXPECT_EQ(decoder_->WriteSamples(1, {&changed, 1}).code(),
            absl::StatusCode::kUnimplemented);
}

TEST_F(PcmAudioDecoderTest, RefusesAPlanarOrUnknownFormat) {
  for (const SampleFormat format :
       {SampleFormat::kUnknown, SampleFormat::kS16Planar}) {
    StreamConfig config;
    config.info = PcmInfo(format);
    EXPECT_EQ(AndroidAudioDecoder::Create(platform_, sequence_,
                                          std::string(kPcmDecoderName), config,
                                          1, recorder_)
                  .status()
                  .code(),
              absl::StatusCode::kUnimplemented);
  }
}

TEST_F(AudioDecoderTest, ConfiguresTheCodecAndAsksForSamples) {
  Open();
  EXPECT_TRUE(script_->started);
  EXPECT_EQ(script_->setup.decoder_name, "c2.test.decoder");
  EXPECT_EQ(script_->setup.mime, "audio/mp4a-latm");
  const auto needs = recorder_->All<NeedsData>();
  ASSERT_EQ(needs.size(), 1U);
  EXPECT_EQ(needs[0].track_id, kTrack);
  EXPECT_EQ(needs[0].max_samples, AndroidAudioDecoder::kGrantSamples);
}

TEST_F(AudioDecoderTest, ReportsACodecThatCannotBeCreatedOrStarted) {
  StreamConfig config;
  config.info = Aac();
  script_->refuse_create = true;
  EXPECT_EQ(Create(config).status().code(), absl::StatusCode::kInternal);
  script_->refuse_create = false;
  script_->start_status = absl::InternalError("no");
  EXPECT_EQ(Create(config).status().code(), absl::StatusCode::kInternal);
  EXPECT_EQ(script_->released, 1);
}

TEST_F(AudioDecoderTest, RefusesProtectedStreams) {
  StreamConfig config;
  config.info = Aac();
  config.encryption_scheme = EncryptionScheme::kCenc;
  EXPECT_EQ(Create(config).status().code(), absl::StatusCode::kUnimplemented);
  EXPECT_EQ(script_->created, 0);
}

TEST_F(AudioDecoderTest, FeedsSamplesAsInputsAppearAndGrantsAgain) {
  Open();
  const std::vector<EncodedSample> samples = {Sample(0), Sample(21'333)};
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  Offer(0, 5);
  EXPECT_EQ(recorder_->All<NeedsData>().size(), 1U);
  Offer(0, 6);
  ASSERT_EQ(script_->queued.size(), 2U);
  EXPECT_EQ(script_->queued[1].index, 6);
  EXPECT_EQ(script_->queued[1].presentation_us, 21'333);
  EXPECT_EQ(script_->queued[1].data, (std::vector<uint8_t>{1, 2, 3}));
  EXPECT_EQ(recorder_->All<NeedsData>().size(), 2U);
}

TEST_F(AudioDecoderTest, RejectsWritesBeyondTheGrant) {
  Open();
  const std::vector<EncodedSample> too_many(
      AndroidAudioDecoder::kGrantSamples + 1, Sample(0));
  EXPECT_EQ(decoder_->WriteSamples(1, too_many).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(decoder_->WriteSamples(2, {too_many.data(), 1}).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_F(AudioDecoderTest, ConvertsSixteenBitOutputToFloat) {
  Open();
  Produce(0, Stereo(Pcm<int16_t>({16'384, -16'384, -32'768, 0})));
  const auto buffers = recorder_->All<DecodedAudioBuffer>();
  ASSERT_EQ(buffers.size(), 1U);
  EXPECT_EQ(buffers[0].format, SampleFormat::kF32);
  EXPECT_EQ(buffers[0].frame_count, 2);
  EXPECT_EQ(buffers[0].sample_rate, 48'000);
  EXPECT_EQ(buffers[0].presentation_time.InMicroseconds(), 1'000);
  EXPECT_EQ(Samples(buffers[0]), (std::vector<float>{0.5F, -0.5F, -1.0F, 0}));
  EXPECT_EQ(buffers[0].channel_mask, 0x3U);
  EXPECT_EQ(buffers[0].channel_layout[0], AudioChannel::kFrontLeft);
  EXPECT_EQ(buffers[0].channel_layout[1], AudioChannel::kFrontRight);
}

TEST_F(AudioDecoderTest, PassesFloatSurroundWithItsSpeakers) {
  Open();
  AudioCodecOutput output =
      Stereo(Pcm<float>({0.1F, 0.2F, 0.3F, 0.4F, 0.5F, 0.6F}));
  output.channel_count = 6;
  output.channel_mask = 0xFC;
  output.float_samples = true;
  Produce(0, output);
  const auto buffers = recorder_->All<DecodedAudioBuffer>();
  ASSERT_EQ(buffers.size(), 1U);
  EXPECT_EQ(buffers[0].frame_count, 1);
  EXPECT_EQ(Samples(buffers[0]),
            (std::vector<float>{0.1F, 0.2F, 0.3F, 0.4F, 0.5F, 0.6F}));
  EXPECT_EQ(buffers[0].channel_mask, 0x3FU);
  EXPECT_EQ(buffers[0].channel_layout[3], AudioChannel::kLowFrequency);
  EXPECT_EQ(buffers[0].channel_layout[5], AudioChannel::kBackRight);
}

TEST_F(AudioDecoderTest, LeavesSpeakersUnknownForAMaskThatDoesNotFit) {
  Open();
  AudioCodecOutput output = Stereo(Pcm<int16_t>({0, 0}));
  output.channel_mask = 0;
  Produce(0, output);
  const auto buffers = recorder_->All<DecodedAudioBuffer>();
  ASSERT_EQ(buffers.size(), 1U);
  EXPECT_EQ(buffers[0].channel_mask, 0U);
  EXPECT_EQ(buffers[0].channel_layout[0], AudioChannel::kUnknown);
}

TEST_F(AudioDecoderTest, EndsTheStreamOnce) {
  Open();
  ASSERT_TRUE(decoder_->EndOfStream(1).ok());
  Offer(0, 3);
  Offer(0, 4);
  ASSERT_EQ(script_->queued.size(), 1U);
  EXPECT_TRUE(script_->queued[0].end_of_stream);
  AudioCodecOutput last;
  last.end_of_stream = true;
  Produce(0, last);
  Produce(0, last);
  const auto states = recorder_->All<StateChanged>();
  ASSERT_EQ(states.size(), 1U);
  EXPECT_EQ(states[0].state, PlayerState::kEndOfStream);
  EXPECT_TRUE(recorder_->All<DecodedAudioBuffer>().empty());
}

TEST_F(AudioDecoderTest, FlushIgnoresTheOldEpochAndGrantsAfresh) {
  Open();
  const std::vector<EncodedSample> samples = {Sample(0)};
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  ASSERT_TRUE(decoder_->Flush(2).ok());
  sequence_->Drain();
  EXPECT_EQ(script_->flushes, std::vector<uint64_t>{1});
  EXPECT_EQ(recorder_->events.back().ticket, 2U);
  Offer(0, 1);
  Produce(0, Stereo(Pcm<int16_t>({1, 1})));
  EXPECT_TRUE(script_->queued.empty());
  EXPECT_TRUE(recorder_->All<DecodedAudioBuffer>().empty());
  ASSERT_TRUE(decoder_->WriteSamples(2, samples).ok());
  Offer(1, 1);
  EXPECT_EQ(script_->queued.size(), 1U);
  EXPECT_EQ(decoder_->Flush(2).code(), absl::StatusCode::kInvalidArgument);
}

TEST_F(AudioDecoderTest, IgnoresStaleTicketsAndRefusesFutureOnes) {
  Open();
  ASSERT_TRUE(decoder_->Flush(2).ok());
  sequence_->Drain();
  const std::vector<EncodedSample> samples = {Sample(0)};
  EXPECT_TRUE(decoder_->WriteSamples(1, samples).ok());
  EXPECT_TRUE(decoder_->EndOfStream(1).ok());
  EXPECT_EQ(decoder_->WriteSamples(3, samples).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(decoder_->EndOfStream(3).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(decoder_->WriteSamples(2, samples).ok());
}

TEST_F(AudioDecoderTest, ReportsAnEventThatCouldNotBeDelivered) {
  Open();
  recorder_->delivery = absl::ResourceExhaustedError("the runner is full");
  const std::vector<EncodedSample> samples = {Sample(0)};
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  Produce(0, Stereo(Pcm<int16_t>({1, 1})));
  EXPECT_EQ(decoder_->WriteSamples(1, samples).code(),
            absl::StatusCode::kResourceExhausted);
}

TEST_F(AudioDecoderTest, ADifferentConfigurationNeedsANewCodec) {
  Open();
  EncodedSample same = Sample(0);
  same.config_change = std::make_shared<const StreamInfo>(Aac());
  ASSERT_TRUE(decoder_->WriteSamples(1, {&same, 1}).ok());
  Offer(0, 1);
  EncodedSample changed = Sample(21'333);
  StreamInfo next = Aac();
  next.format = AudioInfo{.sample_rate = 44'100,
                          .channel_count = 2,
                          .channel_mask = 0,
                          .sample_format = SampleFormat::kF32};
  changed.config_change = std::make_shared<const StreamInfo>(next);
  EXPECT_EQ(decoder_->WriteSamples(1, {&changed, 1}).code(),
            absl::StatusCode::kUnimplemented);
}

TEST_F(AudioDecoderTest, DropsACorruptedSampleAndCarriesOn) {
  Open();
  EncodedSample empty = Sample(0);
  empty.data = SharedBytes();
  const std::vector<EncodedSample> samples = {empty, Sample(21'333)};
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  Offer(0, 1);
  const auto errors = recorder_->All<PortError>();
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors[0].recovery, RecoveryHint::kTransient);
  ASSERT_EQ(script_->queued.size(), 1U);
  EXPECT_EQ(script_->queued[0].presentation_us, 21'333);
}

TEST_F(AudioDecoderTest, RetriesATransientErrorAndFailsOnAFatalOne) {
  Open();
  const std::vector<EncodedSample> samples = {Sample(0)};
  ASSERT_TRUE(decoder_->WriteSamples(1, samples).ok());
  script_->queue_status = absl::UnavailableError("busy");
  Offer(0, 1);
  EXPECT_TRUE(recorder_->All<PortError>().empty());
  script_->queue_status = absl::OkStatus();
  Codec().OnCodecError(absl::InternalError("busy"), true);
  sequence_->Drain();
  EXPECT_EQ(script_->queued.size(), 1U);
  const std::shared_ptr<AudioCodecListener> listener = script_->listener.lock();
  listener->OnCodecError(absl::InternalError("broken"), false);
  sequence_->Drain();
  const auto errors = recorder_->All<PortError>();
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors[0].recovery, RecoveryHint::kRecreate);
  EXPECT_EQ(script_->released, 1);
  EXPECT_EQ(decoder_->WriteSamples(1, samples).code(),
            absl::StatusCode::kInternal);
}

TEST_F(AudioDecoderTest, FailsWhenOutputHasNoFormat) {
  Open();
  AudioCodecOutput output;
  output.data = {0, 0};
  Produce(0, output);
  EXPECT_EQ(recorder_->All<PortError>().size(), 1U);
}

TEST_F(AudioDecoderTest, StopReleasesTheCodecAndRefusesMoreWork) {
  Open();
  ASSERT_TRUE(decoder_->Stop().ok());
  EXPECT_EQ(script_->released, 1);
  EXPECT_EQ(decoder_->Flush(2).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(decoder_->EndOfStream(1).code(),
            absl::StatusCode::kFailedPrecondition);
}

}
}
