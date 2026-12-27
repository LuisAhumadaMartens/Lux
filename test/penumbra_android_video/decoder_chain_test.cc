#include "penumbra/reference_player/decoder_chain.h"

#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_codec.h"
#include "gtest/gtest.h"
#include "penumbra/android/video_decoder.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "test_streams.h"

namespace penumbra::android {
namespace {

class QueueRunner final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    EXPECT_EQ(delay, absl::ZeroDuration());
    tasks.push_back(std::move(task));
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

  void Drain() {
    while (!tasks.empty()) {
      Task task = std::move(tasks.front());
      tasks.pop_front();
      std::move(task)();
    }
  }

  std::deque<Task> tasks;
};

class AnyCapability final : public CapabilityProvider {
 public:
  [[nodiscard]] absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override {
    DecodingCapability capability;
    capability.supported = !request.stream.codec_string.starts_with("no");
    return capability;
  }

  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const override {
    return from.output_mode != to.output_mode;
  }
};

class Factory final : public ComponentFactory {
 public:
  explicit Factory(std::shared_ptr<AndroidVideoOutput> output)
      : output_(std::move(output)) {}

  [[nodiscard]] absl::StatusOr<std::vector<DecoderCandidate>>
  GetDecoderCandidates(StreamType type) const override {
    if (type != StreamType::kVideo) {
      return std::vector<DecoderCandidate>{};
    }
    std::vector<DecoderCandidate> candidates;
    for (const char* name : {"c2.first", "c2.second"}) {
      DecoderCandidate candidate;
      candidate.name = name;
      candidate.kind = DecoderKind::kHardware;
      candidate.output = DecoderOutput::kGpuSurface;
      candidate.codecs = {CodecId::kH264};
      candidate.max_width = 1920;
      candidate.max_height = 1080;
      candidates.push_back(std::move(candidate));
    }
    return candidates;
  }

  absl::StatusOr<std::unique_ptr<Decoder>> CreateDecoder(
      const DecoderCandidate& candidate, StreamConfig config, SeekTicket ticket,
      std::shared_ptr<DecoderCallbacks> callbacks) override {
    return AndroidVideoDecoder::Create(output_, candidate.name, config, ticket,
                                       std::move(callbacks));
  }

  absl::StatusOr<std::unique_ptr<VideoSink>> CreateVideoSink(
      OutputMode mode) override {
    return absl::UnimplementedError(std::to_string(static_cast<int>(mode)));
  }

  absl::StatusOr<std::unique_ptr<AudioSink>> CreateAudioSink() override {
    return absl::UnimplementedError("no sink");
  }

 private:
  std::shared_ptr<AndroidVideoOutput> output_;
};

class AndroidDecoderChainTest : public ::testing::Test {
 protected:
  void Create() {
    DecoderChainConfig config;
    config.factory = &factory_;
    config.capabilities = &capability_;
    config.control = control_;
    config.downstream = callbacks_;
    config.stream = H264Stream();
    config.capability_request.stream = config.stream.info;
    auto created = DecoderChain::Create(std::move(config), 1);
    ASSERT_TRUE(created.ok()) << created.status();
    chain_ = *std::move(created);
    Drain();
  }

  void TearDown() override {
    if (chain_ != nullptr) {
      EXPECT_TRUE(chain_->Stop().ok());
    }
  }

  void Drain() {
    for (int round = 0; round < 8; ++round) {
      sequence_->Drain();
      control_->Drain();
    }
  }

  std::shared_ptr<FakeSequence> sequence_ = std::make_shared<FakeSequence>();
  std::shared_ptr<FakePlatform> platform_ = std::make_shared<FakePlatform>();
  std::shared_ptr<AndroidVideoOutput> output_ =
      std::make_shared<AndroidVideoOutput>(platform_, sequence_);
  std::shared_ptr<QueueRunner> control_ = std::make_shared<QueueRunner>();
  std::shared_ptr<RecordingCallbacks> callbacks_ =
      std::make_shared<RecordingCallbacks>();
  AnyCapability capability_;
  Factory factory_{output_};
  std::unique_ptr<DecoderChain> chain_;
};

TEST_F(AndroidDecoderChainTest, UsesTheNextCodecWhenOneCannotBeConfigured) {
  platform_->failing_codecs = {"c2.first"};
  Create();
  EXPECT_EQ(chain_->GetStats().decoder_name, "c2.second");
  EXPECT_EQ(chain_->GetStats().fallbacks, 1U);
}

TEST_F(AndroidDecoderChainTest, RecreatesTheCodecWhenRotationChanges) {
  Create();
  ASSERT_EQ(platform_->codecs.size(), 1U);
  auto first = platform_->codecs[0]->listener.lock();
  ASSERT_NE(first, nullptr);
  first->OnInputAvailable(0, 0);
  Drain();

  StreamInfo rotated = H264Info(640, 360);
  std::get<VideoInfo>(rotated.format).rotation = VideoRotation::k270;
  EncodedSample changed = Sample(1, true);
  changed.config_change = std::make_shared<const StreamInfo>(rotated);
  ASSERT_TRUE(chain_->WriteSamples(1, {&changed, 1}).ok());
  Drain();
  ASSERT_EQ(platform_->codecs[0]->inputs.size(), 1U);
  EXPECT_TRUE(platform_->codecs[0]->inputs[0].end_of_stream);
  first->OnOutputAvailable(0, {.index = 1,
                               .presentation_us = 0,
                               .has_picture = false,
                               .end_of_stream = true});
  Drain();

  ASSERT_EQ(platform_->codecs.size(), 2U);
  EXPECT_TRUE(platform_->codecs[0]->destroyed);
  EXPECT_EQ(platform_->codecs[1]->setup.rotation_degrees, 270);
  auto second = platform_->codecs[1]->listener.lock();
  ASSERT_NE(second, nullptr);
  second->OnInputAvailable(0, 0);
  Drain();
  ASSERT_EQ(platform_->codecs[1]->inputs.size(), 1U);
  EXPECT_EQ(platform_->codecs[1]->inputs[0].presentation_us, kFrameUs);
  EXPECT_TRUE(callbacks_->All<PortError>().empty());
}

TEST_F(AndroidDecoderChainTest, RefeedsTheNextCodecAfterAnEarlyCodecError) {
  Create();
  ASSERT_EQ(callbacks_->All<NeedsData>().size(), 1U);
  const std::vector<EncodedSample> samples{Sample(0, true), Sample(1)};
  ASSERT_TRUE(chain_->WriteSamples(1, samples).ok());
  Drain();
  auto first = platform_->codecs.at(0)->listener.lock();
  first->OnInputAvailable(0, 0);
  Drain();
  first->OnCodecError(absl::InternalError("injected"), false);
  Drain();
  ASSERT_EQ(platform_->codecs.size(), 2U);
  EXPECT_TRUE(platform_->codecs[0]->destroyed);
  EXPECT_EQ(chain_->GetStats().decoder_name, "c2.second");
  auto second = platform_->codecs[1]->listener.lock();
  second->OnInputAvailable(0, 0);
  second->OnInputAvailable(0, 1);
  Drain();
  ASSERT_EQ(platform_->codecs[1]->inputs.size(), 2U);
  EXPECT_EQ(platform_->codecs[1]->inputs[0].data, AnnexBSample(0));
  EXPECT_EQ(platform_->codecs[1]->inputs[1].data, AnnexBSample(1));
  EXPECT_TRUE(callbacks_->All<PortError>().empty());
}

}
}
