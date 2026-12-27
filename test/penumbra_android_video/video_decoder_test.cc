#include "penumbra/android/video_decoder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "fake_codec.h"
#include "gtest/gtest.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/output_lease.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "test_streams.h"

namespace penumbra::android {
namespace {

constexpr int64_t kRenderNs = 123'456'789;

class VideoDecoderTest : public ::testing::Test {
 protected:
  void Create(const StreamConfig& config = H264Stream()) {
    auto created = AndroidVideoDecoder::Create(output_, "c2.test.avc", config,
                                               1, callbacks_);
    ASSERT_TRUE(created.ok()) << created.status();
    decoder_ = *std::move(created);
    sequence_->Drain();
  }

  [[nodiscard]] CodecRecord& Codec(size_t index = 0) const {
    return *platform_->codecs.at(index);
  }

  [[nodiscard]] std::shared_ptr<CodecListener> Listener() const {
    return Codec().listener.lock();
  }

  void Input(int32_t index, uint64_t epoch = 0) {
    Listener()->OnInputAvailable(epoch, index);
    sequence_->Drain();
  }

  void Output(int32_t index, int64_t presentation_us, uint64_t epoch = 0,
              bool end_of_stream = false, bool picture = true) {
    Listener()->OnOutputAvailable(epoch, {.index = index,
                                          .presentation_us = presentation_us,
                                          .has_picture = picture,
                                          .end_of_stream = end_of_stream});
    sequence_->Drain();
  }

  absl::Status Write(std::vector<EncodedSample> samples,
                     SeekTicket ticket = 1) {
    const absl::Status status = decoder_->WriteSamples(ticket, samples);
    sequence_->Drain();
    return status;
  }

  [[nodiscard]] std::vector<NeedsData> Grants() const {
    return callbacks_->All<NeedsData>();
  }

  [[nodiscard]] std::vector<DecodedVideoFrame> Frames() const {
    return callbacks_->All<DecodedVideoFrame>();
  }

  static std::shared_ptr<const OutputLease> Lease(
      const DecodedVideoFrame& frame) {
    return std::static_pointer_cast<const OutputLease>(frame.storage);
  }

  std::string window_a_ = "window-a";
  std::string window_b_ = "window-b";
  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::shared_ptr<FakePlatform> platform_ = std::make_shared<FakePlatform>();
  std::shared_ptr<AndroidVideoOutput> output_ =
      std::make_shared<AndroidVideoOutput>(platform_, sequence_);
  std::shared_ptr<RecordingCallbacks> callbacks_ =
      std::make_shared<RecordingCallbacks>();
  std::unique_ptr<Decoder> decoder_;
};

TEST_F(VideoDecoderTest, ConfiguresTheCodecWithParameterSetsAndGrants) {
  Create();
  EXPECT_EQ(Codec().setup.decoder_name, "c2.test.avc");
  EXPECT_EQ(Codec().setup.mime, "video/avc");
  EXPECT_EQ(Codec().setup.width, 640);
  EXPECT_EQ(Codec().setup.height, 360);
  ASSERT_EQ(Codec().setup.codec_specific_data.size(), 2U);
  EXPECT_EQ(Codec().setup.codec_specific_data[0],
            (std::vector<uint8_t>{0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1e}));
  EXPECT_EQ(Codec().setup.codec_specific_data[1],
            (std::vector<uint8_t>{0, 0, 0, 1, 0x68, 0xce}));
  EXPECT_TRUE(Codec().started);
  EXPECT_EQ(Codec().surface, "placeholder");
  ASSERT_EQ(Grants().size(), 1U);
  EXPECT_EQ(Grants()[0].track_id, kTrack);
  EXPECT_EQ(Grants()[0].max_samples, AndroidVideoDecoder::kGrantSamples);
}

class VideoDecoderRotationTest
    : public VideoDecoderTest,
      public ::testing::WithParamInterface<std::pair<VideoRotation, int32_t>> {
};

TEST_P(VideoDecoderRotationTest, ConfiguresSurfaceRotationWithCodedDimensions) {
  const auto [rotation, degrees] = GetParam();
  StreamConfig config = H264Stream();
  std::get<VideoInfo>(config.info.format).rotation = rotation;
  Create(config);
  EXPECT_EQ(Codec().setup.rotation_degrees, degrees);
  EXPECT_EQ(Codec().setup.width, 640);
  EXPECT_EQ(Codec().setup.height, 360);
}

INSTANTIATE_TEST_SUITE_P(QuarterTurns, VideoDecoderRotationTest,
                         ::testing::Values(std::pair{VideoRotation::kNone, 0},
                                           std::pair{VideoRotation::k90, 90},
                                           std::pair{VideoRotation::k180, 180},
                                           std::pair{VideoRotation::k270,
                                                     270}));

TEST_F(VideoDecoderTest, FeedsAnnexBSamplesAsInputBuffersArrive) {
  Create();
  ASSERT_TRUE(Write({Sample(0, true), Sample(1)}).ok());
  EXPECT_TRUE(Codec().inputs.empty());
  Input(3);
  ASSERT_EQ(Codec().inputs.size(), 1U);
  EXPECT_EQ(Codec().inputs[0].index, 3);
  EXPECT_EQ(Codec().inputs[0].data, AnnexBSample(0));
  EXPECT_EQ(Codec().inputs[0].presentation_us, 0);
  EXPECT_EQ(Grants().size(), 1U);
  Input(5);
  ASSERT_EQ(Codec().inputs.size(), 2U);
  EXPECT_EQ(Codec().inputs[1].data, AnnexBSample(1));
  EXPECT_EQ(Codec().inputs[1].presentation_us, kFrameUs);
  EXPECT_EQ(Grants().size(), 2U);
}

TEST_F(VideoDecoderTest, RejectsWritesThatDoNotMatchTheGrant) {
  Create();
  EXPECT_EQ(Write({Sample(0)}, 2).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(
      Write({Sample(0), Sample(1), Sample(2), Sample(3), Sample(4)}).code(),
      absl::StatusCode::kInvalidArgument);
  ASSERT_TRUE(Write({Sample(0, true)}).ok());
  EXPECT_EQ(Write({Sample(1)}).code(), absl::StatusCode::kInvalidArgument);
}

TEST_F(VideoDecoderTest, EmitsOpaqueFramesAndReleasesDroppedOnesUnrendered) {
  Create();
  ASSERT_TRUE(Write({Sample(1, true)}).ok());
  Input(0);
  Listener()->OnOutputSize(640, 352);
  sequence_->Drain();
  Output(9, kFrameUs);
  ASSERT_EQ(Frames().size(), 1U);
  const DecodedVideoFrame frame = Frames()[0];
  EXPECT_EQ(frame.format, PixelFormat::kOpaque);
  EXPECT_EQ(frame.presentation_time, MediaTime::FromMicroseconds(kFrameUs));
  EXPECT_EQ(frame.duration, TimeDelta::FromMicroseconds(kFrameUs));
  EXPECT_EQ(frame.width, 640);
  EXPECT_EQ(frame.height, 352);
  EXPECT_NE(frame.storage, nullptr);
  EXPECT_TRUE(Codec().released.empty());
}

TEST_F(VideoDecoderTest, RendersALeaseOnceIntoTheWindow) {
  ASSERT_TRUE(output_->SetWindow(window_a_.data()).ok());
  Create();
  EXPECT_EQ(Codec().surface, "window-a");
  Output(2, 0);
  {
    const auto lease = Lease(Frames().at(0));
    lease->Render(kRenderNs);
    lease->Render(kRenderNs + 1);
  }
  callbacks_->events.clear();
  sequence_->Drain();
  EXPECT_EQ(Codec().released,
            (std::vector<Released>{{.index = 2, .render_time_ns = kRenderNs}}));
}

TEST_F(VideoDecoderTest, ReleasesADroppedLeaseWithoutRendering) {
  Create();
  Output(4, 0);
  callbacks_->events.clear();
  sequence_->Drain();
  EXPECT_EQ(
      Codec().released,
      (std::vector<Released>{{.index = 4, .render_time_ns = std::nullopt}}));
}

TEST_F(VideoDecoderTest, NeverRendersWithoutAWindow) {
  Create();
  Output(4, 0);
  Lease(Frames().at(0))->Render(kRenderNs);
  sequence_->Drain();
  EXPECT_EQ(
      Codec().released,
      (std::vector<Released>{{.index = 4, .render_time_ns = std::nullopt}}));
}

TEST_F(VideoDecoderTest, FlushStartsANewGeneration) {
  ASSERT_TRUE(output_->SetWindow(window_a_.data()).ok());
  Create();
  ASSERT_TRUE(Write({Sample(0, true), Sample(1)}).ok());
  Input(0);
  Output(1, 0);
  const auto stale = Lease(Frames().at(0));
  ASSERT_TRUE(decoder_->Flush(2).ok());
  sequence_->Drain();
  EXPECT_EQ(Codec().flushes, std::vector<uint64_t>{1});
  EXPECT_EQ(callbacks_->events.back().ticket, 2U);
  EXPECT_EQ(Grants().size(), 2U);
  stale->Render(kRenderNs);
  Input(1, 0);
  Output(3, kFrameUs, 0);
  sequence_->Drain();
  EXPECT_TRUE(Codec().released.empty());
  EXPECT_EQ(Frames().size(), 1U);
  EXPECT_EQ(Codec().inputs.size(), 1U);
  ASSERT_TRUE(Write({Sample(2, true)}, 2).ok());
  Input(6, 1);
  std::vector<uint8_t> expected = AnnexBParameterSets();
  const std::vector<uint8_t> sample = AnnexBSample(2);
  expected.insert(expected.end(), sample.begin(), sample.end());
  ASSERT_EQ(Codec().inputs.size(), 2U);
  EXPECT_EQ(Codec().inputs[1].data, expected);
  EXPECT_EQ(decoder_->Flush(2).code(), absl::StatusCode::kInvalidArgument);
}

TEST_F(VideoDecoderTest, IgnoresStaleTicketsAndRefusesFutureOnes) {
  Create();
  ASSERT_TRUE(decoder_->Flush(2).ok());
  sequence_->Drain();
  EXPECT_TRUE(Write({Sample(0, true)}, 1).ok());
  EXPECT_TRUE(decoder_->EndOfStream(1).ok());
  EXPECT_EQ(Write({Sample(0, true)}, 3).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(decoder_->EndOfStream(3).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(Write({Sample(0, true)}, 2).ok());
}

TEST_F(VideoDecoderTest, ReportsAnEventThatCouldNotBeDelivered) {
  Create();
  callbacks_->delivery = absl::ResourceExhaustedError("the runner is full");
  ASSERT_TRUE(Write({Sample(1, true)}).ok());
  Input(0);
  Output(9, kFrameUs);
  EXPECT_EQ(Write({Sample(2)}).code(), absl::StatusCode::kResourceExhausted);
}

TEST_F(VideoDecoderTest, DrainsToEndOfStream) {
  Create();
  ASSERT_TRUE(decoder_->EndOfStream(1).ok());
  sequence_->Drain();
  Input(0);
  ASSERT_EQ(Codec().inputs.size(), 1U);
  EXPECT_TRUE(Codec().inputs[0].end_of_stream);
  Input(1);
  EXPECT_EQ(Codec().inputs.size(), 1U);
  Output(0, 0, 0, true, false);
  const auto states = callbacks_->All<StateChanged>();
  ASSERT_EQ(states.size(), 1U);
  EXPECT_EQ(states[0].state, PlayerState::kEndOfStream);
  EXPECT_EQ(states[0].track_id, kTrack);
  EXPECT_EQ(
      Codec().released,
      (std::vector<Released>{{.index = 0, .render_time_ns = std::nullopt}}));
  EXPECT_EQ(decoder_->EndOfStream(1).code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(VideoDecoderTest, SkipsACorruptSampleAndContinues) {
  Create();
  EncodedSample broken = Sample(0, true);
  broken.data = SharedBytes::Adopt({0, 0, 0, 200, 1});
  ASSERT_TRUE(Write({broken, Sample(1, true)}).ok());
  Input(0);
  const auto errors = callbacks_->All<PortError>();
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors[0].status.code(), absl::StatusCode::kDataLoss);
  EXPECT_EQ(errors[0].recovery, RecoveryHint::kTransient);
  ASSERT_EQ(Codec().inputs.size(), 1U);
  EXPECT_EQ(Codec().inputs[0].data, AnnexBSample(1));
}

TEST_F(VideoDecoderTest, ReleasesTheCodecAfterAFatalError) {
  Create();
  Listener()->OnCodecError(absl::InternalError("died"), false);
  sequence_->Drain();
  const auto errors = callbacks_->All<PortError>();
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors[0].category, PortErrorCategory::kDecode);
  EXPECT_EQ(errors[0].recovery, RecoveryHint::kRecreate);
  EXPECT_TRUE(Codec().destroyed);
  EXPECT_FALSE(Write({Sample(0)}).ok());
  EXPECT_FALSE(decoder_->Flush(2).ok());
}

TEST_F(VideoDecoderTest, KeepsTheCodecAfterATransientError) {
  Create();
  Codec().queue_status = absl::UnavailableError("busy");
  ASSERT_TRUE(Write({Sample(0, true)}).ok());
  Input(0);
  EXPECT_TRUE(Codec().inputs.empty());
  Codec().queue_status = absl::OkStatus();
  Listener()->OnCodecError(absl::UnavailableError("busy"), true);
  sequence_->Drain();
  EXPECT_EQ(Codec().inputs.size(), 1U);
  EXPECT_FALSE(Codec().destroyed);
  EXPECT_TRUE(callbacks_->All<PortError>().empty());
}

TEST_F(VideoDecoderTest, TakesAnAdaptiveChangeWithTheNextKeyFrame) {
  Create();
  EncodedSample changed = Sample(1, true);
  changed.config_change =
      std::make_shared<const StreamInfo>(H264Info(1280, 720));
  ASSERT_TRUE(Write({Sample(0, true), changed}).ok());
  Input(0);
  Input(1);
  ASSERT_EQ(Codec().inputs.size(), 2U);
  EXPECT_EQ(Codec().inputs[0].data, AnnexBSample(0));
  std::vector<uint8_t> expected = AnnexBParameterSets();
  const std::vector<uint8_t> sample = AnnexBSample(1);
  expected.insert(expected.end(), sample.begin(), sample.end());
  EXPECT_EQ(Codec().inputs[1].data, expected);
}

TEST_F(VideoDecoderTest, RefusesAChangeThatNeedsANewCodec) {
  Create();
  EncodedSample too_large = Sample(0, true);
  too_large.config_change =
      std::make_shared<const StreamInfo>(H264Info(3840, 2160));
  EXPECT_EQ(Write({too_large}).code(), absl::StatusCode::kUnimplemented);
  StreamInfo hdr = H264Info(640, 360);
  std::get<VideoInfo>(hdr.format).color.transfer = 16;
  EncodedSample recoloured = Sample(0, true);
  recoloured.config_change = std::make_shared<const StreamInfo>(hdr);
  EXPECT_EQ(Write({recoloured}).code(), absl::StatusCode::kUnimplemented);
}

TEST_F(VideoDecoderTest, RefusesEveryChangeWithoutAdaptivePlayback) {
  platform_->limits = {};
  Create();
  EncodedSample changed = Sample(0, true);
  changed.config_change =
      std::make_shared<const StreamInfo>(H264Info(320, 180));
  EXPECT_EQ(Write({changed}).code(), absl::StatusCode::kUnimplemented);
}

TEST_F(VideoDecoderTest, RefusesProtectedAndTextureStreams) {
  StreamConfig protected_stream = H264Stream();
  protected_stream.encryption_scheme = EncryptionScheme::kCbcs;
  EXPECT_EQ(AndroidVideoDecoder::Create(output_, "c2", protected_stream, 1,
                                        callbacks_)
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
  StreamConfig texture = H264Stream();
  texture.output_mode = OutputMode::kTexture;
  EXPECT_EQ(AndroidVideoDecoder::Create(output_, "c2", texture, 1, callbacks_)
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_TRUE(platform_->codecs.empty());
}

TEST_F(VideoDecoderTest, ReportsACodecThatCannotBeConfigured) {
  platform_->failing_codecs = {"c2"};
  EXPECT_EQ(
      AndroidVideoDecoder::Create(output_, "c2", H264Stream(), 1, callbacks_)
          .status()
          .code(),
      absl::StatusCode::kInternal);
}

TEST_F(VideoDecoderTest, StopReleasesTheCodecAndSilencesIt) {
  Create();
  const auto listener = Listener();
  ASSERT_TRUE(decoder_->Stop().ok());
  EXPECT_TRUE(Codec().destroyed);
  const size_t events = callbacks_->events.size();
  listener->OnInputAvailable(0, 0);
  listener->OnCodecError(absl::InternalError("late"), false);
  sequence_->Drain();
  EXPECT_EQ(callbacks_->events.size(), events);
  EXPECT_FALSE(Write({Sample(0)}).ok());
  EXPECT_TRUE(decoder_->Stop().ok());
}

TEST_F(VideoDecoderTest, MovesTheRunningCodecBetweenSurfaces) {
  Create();
  ASSERT_TRUE(output_->SetWindow(window_a_.data()).ok());
  EXPECT_EQ(Codec().surface, "window-a");
  ASSERT_TRUE(output_->SetWindow(window_b_.data()).ok());
  EXPECT_EQ(Codec().surface, "window-b");
  ASSERT_TRUE(output_->SetWindow(nullptr).ok());
  EXPECT_EQ(Codec().surface, "placeholder");
  EXPECT_FALSE(Codec().destroyed);
}

TEST_F(VideoDecoderTest, ReleasesACodecThatCannotMoveBeforeReturning) {
  Create();
  Codec().surface_status = absl::InternalError("vendor bug");
  EXPECT_TRUE(output_->SetWindow(window_a_.data()).ok());
  EXPECT_TRUE(Codec().destroyed);
  const auto errors = callbacks_->All<PortError>();
  ASSERT_EQ(errors.size(), 1U);
  EXPECT_EQ(errors[0].recovery, RecoveryHint::kRecreate);
}

TEST_F(VideoDecoderTest, LeavesNoWindowAttachedWhenWrappingItFails) {
  ASSERT_TRUE(output_->SetWindow(window_a_.data()).ok());
  Create();
  platform_->window_status = absl::InternalError("no surface");
  EXPECT_EQ(output_->SetWindow(window_b_.data()).code(),
            absl::StatusCode::kInternal);
  EXPECT_EQ(Codec().surface, "placeholder");
  Output(1, 0);
  Lease(Frames().at(0))->Render(kRenderNs);
  sequence_->Drain();
  EXPECT_EQ(
      Codec().released,
      (std::vector<Released>{{.index = 1, .render_time_ns = std::nullopt}}));
}

}
}
