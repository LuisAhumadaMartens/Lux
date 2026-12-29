#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/capability_provider.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_component_factory.h"
#include "penumbra/desktop/software_decoder_probe.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/reference_player/decoder_chain.h"

#ifdef __APPLE__
#include "penumbra/desktop/video/videotoolbox_support.h"
#endif

namespace penumbra::desktop {
namespace {

using decode_test::ClipStream;
using decode_test::EventCollector;

constexpr SeekTicket kTicket = 1;
constexpr uint32_t kTrack = 1;
constexpr auto kEventTimeout = std::chrono::seconds(20);

class ManualRunner final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task,
                        [[maybe_unused]] absl::Duration delay) override {
    const std::scoped_lock lock(mutex_);
    tasks_.push_back(std::move(task));
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

  void RunPending() {
    while (auto task = Take()) {
      std::move (*task)();
    }
  }

 private:
  std::optional<Task> Take() {
    const std::scoped_lock lock(mutex_);
    if (tasks_.empty()) {
      return std::nullopt;
    }
    Task task = std::move(tasks_.front());
    tasks_.pop_front();
    return task;
  }

  std::mutex mutex_;
  std::deque<Task> tasks_;
};

class Downstream final : public DecoderCallbacks {
 public:
  absl::Status OnDecoded(DecoderEvent event) override {
    events.push_back(std::move(event));
    return absl::OkStatus();
  }

  std::deque<DecoderEvent> events;
};

class Forwarder final : public ControlTaskRunner {
 public:
  Forwarder(std::shared_ptr<ManualRunner> runner,
            std::shared_ptr<EventCollector> wake)
      : runner_(std::move(runner)), wake_(std::move(wake)) {}

  absl::Status PostTask(Task task, absl::Duration delay) override {
    auto status = runner_->PostTask(std::move(task), delay);
    if (!status.ok()) {
      return status;
    }
    return wake_->OnDecoded({.ticket = kTicket, .detail = NeedsData{}});
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

 private:
  std::shared_ptr<ManualRunner> runner_;
  std::shared_ptr<EventCollector> wake_;
};

struct ChainOutput {
  size_t video_frames = 0;
  size_t audio_frames = 0;
  std::vector<int32_t> widths;
  std::vector<std::pair<MediaTime, VideoRotation>> rotations;
  size_t recreations = 0;
  std::string decoder_name;
  bool ended = false;
};

ChainOutput Decode(ComponentFactory& factory,
                   const std::vector<EncodedSample>& samples,
                   const StreamInfo& info) {
  const DesktopCapabilityProvider capabilities(
      {}, std::make_shared<SoftwareDecoderProbe>());
  auto tasks = std::make_shared<ManualRunner>();
  auto wake = std::make_shared<EventCollector>();
  auto downstream = std::make_shared<Downstream>();
  DecoderChainConfig config;
  config.factory = &factory;
  config.capabilities = &capabilities;
  config.control = std::make_shared<Forwarder>(tasks, wake);
  config.downstream = downstream;
  config.stream.info = info;
  config.capability_request.stream = info;

  ChainOutput output;
  auto chain = DecoderChain::Create(std::move(config), kTicket);
  EXPECT_TRUE(chain.ok()) << chain.status();
  if (!chain.ok()) {
    return output;
  }
  size_t written = 0;
  while (!output.ended) {
    tasks->RunPending();
    if (downstream->events.empty()) {
      if (!wake->Next(kEventTimeout).has_value()) {
        ADD_FAILURE() << "the decoder chain stalled after " << written
                      << " samples";
        break;
      }
      continue;
    }
    const DecoderEvent event = std::move(downstream->events.front());
    downstream->events.pop_front();
    if (const auto* needs = std::get_if<NeedsData>(&event.detail)) {
      if (written == samples.size()) {
        EXPECT_TRUE((*chain)->EndOfStream(kTicket).ok());
        continue;
      }
      const size_t count =
          std::min<size_t>(needs->max_samples, samples.size() - written);
      EXPECT_TRUE((*chain)
                      ->WriteSamples(kTicket,
                                     std::span(samples).subspan(written, count))
                      .ok());
      written += count;
    } else if (const auto* frame =
                   std::get_if<DecodedVideoFrame>(&event.detail)) {
      ++output.video_frames;
      if (frame->video_info.has_value()) {
        output.rotations.emplace_back(frame->presentation_time,
                                      frame->video_info->rotation);
      }
      if (output.widths.empty() || output.widths.back() != frame->width) {
        output.widths.push_back(frame->width);
      }
    } else if (const auto* buffer =
                   std::get_if<DecodedAudioBuffer>(&event.detail)) {
      output.audio_frames += static_cast<size_t>(buffer->frame_count);
    } else if (const auto* error = std::get_if<PortError>(&event.detail)) {
      ADD_FAILURE() << error->status;
      break;
    } else {
      output.ended = true;
    }
  }
  const DecoderChainStats stats = (*chain)->GetStats();
  output.recreations = stats.recreations;
  output.decoder_name = stats.decoder_name;
  EXPECT_TRUE((*chain)->Stop().ok());
  return output;
}

ChainOutput Decode(const std::vector<EncodedSample>& samples,
                   const StreamInfo& info) {
  DesktopComponentFactory factory;
  return Decode(factory, samples, info);
}

ClipStream Load(std::string_view fixture, StreamType type) {
  auto stream = decode_test::ReadFirstStream(fixture, type);
  EXPECT_TRUE(stream.ok()) << stream.status();
  if (!stream.ok()) {
    return {};
  }
  stream->info.track_id = kTrack;
  for (EncodedSample& sample : stream->samples) {
    sample.track_id = kTrack;
  }
  return *std::move(stream);
}

std::vector<EncodedSample> Joined(const ClipStream& first,
                                  const ClipStream& second) {
  std::vector<EncodedSample> samples = first.samples;
  const size_t change = samples.size();
  samples.insert(samples.end(), second.samples.begin(), second.samples.end());
  samples.at(change).config_change =
      std::make_shared<const StreamInfo>(second.info);
  return samples;
}

void ExpectChangeAllowed(const StreamInfo& from, const StreamInfo& to) {
  const DesktopCapabilityProvider capabilities(
      {}, std::make_shared<SoftwareDecoderProbe>());
  StreamConfig before;
  before.info = from;
  StreamConfig after;
  after.info = to;
  const auto allowed = capabilities.CanChangeType(before, after);
  ASSERT_TRUE(allowed.ok()) << allowed.status();
  EXPECT_TRUE(*allowed);
}

void ExpectPacketRotation(std::string_view fixture) {
  ClipStream stream = Load(fixture, StreamType::kVideo);
  constexpr size_t kChange = 3;
  ASSERT_GT(stream.samples.size(), kChange);
  auto changed = std::make_shared<StreamInfo>(stream.info);
  std::get<VideoInfo>(changed->format).rotation = VideoRotation::k90;
  stream.samples[kChange].config_change = changed;
  std::vector<std::pair<MediaTime, VideoRotation>> expected;
  for (size_t i = 0; i < stream.samples.size(); ++i) {
    const auto pts = ToMediaTime(stream.samples[i].pts, Rounding::kNearest);
    ASSERT_TRUE(pts.has_value());
    expected.emplace_back(
        pts.value_or(MediaTime::Unknown()),
        i < kChange ? VideoRotation::kNone : VideoRotation::k90);
  }
  std::ranges::sort(expected);
  const ChainOutput output = Decode(stream.samples, stream.info);
  ASSERT_TRUE(output.ended);
  EXPECT_EQ(output.rotations, expected);
}

TEST(DecoderReconfigurationTest, H264BFramesCarryTheirInputPacketRotation) {
  ExpectPacketRotation("h264_high_bframes.mp4");
}

TEST(DecoderReconfigurationTest, Av1PicturesCarryTheirInputPacketRotation) {
  ExpectPacketRotation("av1_main.mp4");
}

constexpr std::array<uint8_t, 1> kVp9ShowSlotZero = {0x88};
constexpr std::array<uint8_t, 3> kAv1ShowSlotZero = {0x1A, 0x01, 0x88};

void ExpectShowExistingUsesTheDisplayPacket(ComponentFactory& factory,
                                            std::string_view fixture,
                                            std::span<const uint8_t> display,
                                            std::string_view decoder) {
  ClipStream stream = Load(fixture, StreamType::kVideo);
  ASSERT_GE(stream.samples.size(), 2U);
  stream.samples.resize(2);
  ASSERT_TRUE(stream.samples.front().key_frame);
  auto changed = std::make_shared<StreamInfo>(stream.info);
  std::get<VideoInfo>(changed->format).rotation = VideoRotation::k90;
  auto& shown = stream.samples.back();
  shown.data = SharedBytes::Copy(display);
  shown.key_frame = false;
  shown.config_change = changed;
  const auto display_time = ToMediaTime(shown.pts, Rounding::kNearest);
  ASSERT_TRUE(display_time.has_value());

  const ChainOutput output = Decode(factory, stream.samples, stream.info);
  ASSERT_TRUE(output.ended);
  EXPECT_EQ(output.decoder_name, decoder);
  ASSERT_EQ(output.rotations.size(), 2U);
  EXPECT_EQ(output.rotations.front().second, VideoRotation::kNone);
  EXPECT_EQ(output.rotations.back(),
            std::make_pair(*display_time, VideoRotation::k90));
}

TEST(DecoderReconfigurationTest, Vp9ShowExistingFrameUsesTheDisplayPacket) {
  DesktopComponentFactory factory;
  ExpectShowExistingUsesTheDisplayPacket(factory, "vp9_profile0.webm",
                                         kVp9ShowSlotZero, "ffmpeg.vp9");
}

TEST(DecoderReconfigurationTest, Av1ShowExistingFrameUsesTheDisplayPacket) {
  DesktopComponentFactory factory;
  ExpectShowExistingUsesTheDisplayPacket(factory, "av1_main.mp4",
                                         kAv1ShowSlotZero, "dav1d");
}

TEST(DecoderReconfigurationTest, DecodesAVp9PictureSizeChangeInBothDirections) {
  const ClipStream small = Load("vp9_profile0.webm", StreamType::kVideo);
  const ClipStream large =
      Load("vp9_profile0_320x192.webm", StreamType::kVideo);
  ASSERT_FALSE(small.samples.empty());
  ASSERT_FALSE(large.samples.empty());
  ExpectChangeAllowed(small.info, large.info);
  ExpectChangeAllowed(large.info, small.info);

  const ChainOutput up = Decode(Joined(small, large), small.info);
  EXPECT_TRUE(up.ended);
  EXPECT_EQ(up.video_frames, small.samples.size() + large.samples.size());
  EXPECT_EQ(up.widths, (std::vector<int32_t>{160, 320}));

  const ChainOutput down = Decode(Joined(large, small), large.info);
  EXPECT_TRUE(down.ended);
  EXPECT_EQ(down.video_frames, small.samples.size() + large.samples.size());
  EXPECT_EQ(down.widths, (std::vector<int32_t>{320, 160}));
}

TEST(DecoderReconfigurationTest, DecodesAnAudioCodecChangeWithoutLosingAudio) {
  const ClipStream aac = Load("aac_lc.m4a", StreamType::kAudio);
  const ClipStream opus = Load("opus.ogg", StreamType::kAudio);
  ASSERT_FALSE(aac.samples.empty());
  ASSERT_FALSE(opus.samples.empty());
  ExpectChangeAllowed(aac.info, opus.info);
  ExpectChangeAllowed(opus.info, aac.info);
  const size_t aac_alone = Decode(aac.samples, aac.info).audio_frames;
  const size_t opus_alone = Decode(opus.samples, opus.info).audio_frames;
  ASSERT_GT(aac_alone, 0U);
  ASSERT_GT(opus_alone, 0U);

  const ChainOutput to_opus = Decode(Joined(aac, opus), aac.info);
  EXPECT_TRUE(to_opus.ended);
  EXPECT_EQ(to_opus.audio_frames, aac_alone + opus_alone);
  EXPECT_EQ(to_opus.recreations, 1U);

  const ChainOutput to_aac = Decode(Joined(opus, aac), opus.info);
  EXPECT_TRUE(to_aac.ended);
  EXPECT_EQ(to_aac.audio_frames, aac_alone + opus_alone);
  EXPECT_EQ(to_aac.recreations, 1U);
}

#ifdef __APPLE__
TEST(DecoderReconfigurationTest,
     ReplacesAVideoToolboxDecoderWithoutLosingFrames) {
  const VideoToolboxProbe probe;
  if (!probe.IsHardwareDecodeSupported(CodecId::kH264)) {
    GTEST_SKIP() << "VideoToolbox has no hardware H.264 decoder";
  }
  const ClipStream small = Load(
      "../../umbra/demux/fixtures/abr_baseline_160x90.mp4", StreamType::kVideo);
  const ClipStream large = Load(
      "../../umbra/demux/fixtures/abr_high_320x180.mp4", StreamType::kVideo);
  ASSERT_FALSE(small.samples.empty());
  ASSERT_FALSE(large.samples.empty());
  DesktopDecoderOptions options;
  options.videotoolbox_frame_wrapper = CoreVideoFrameWrapper();
  DesktopComponentFactory factory(options,
                                  std::make_shared<VideoToolboxProbe>());

  const ChainOutput output = Decode(factory, Joined(small, large), small.info);

  EXPECT_TRUE(output.ended);
  EXPECT_EQ(output.decoder_name, "videotoolbox.h264");
  EXPECT_EQ(output.recreations, 1U);
  EXPECT_EQ(output.video_frames, small.samples.size() + large.samples.size());
  EXPECT_EQ(output.widths, (std::vector<int32_t>{160, 320}));
}

TEST(DecoderReconfigurationTest,
     VideoToolboxAv1ShowExistingFrameUsesTheDisplayPacket) {
  const VideoToolboxProbe probe;
  if (!probe.IsHardwareDecodeSupported(CodecId::kAv1)) {
    GTEST_SKIP() << "VideoToolbox has no hardware AV1 decoder";
  }
  DesktopDecoderOptions options;
  options.videotoolbox_frame_wrapper = CoreVideoFrameWrapper();
  DesktopComponentFactory factory(options,
                                  std::make_shared<VideoToolboxProbe>());
  ExpectShowExistingUsesTheDisplayPacket(factory, "av1_main.mp4",
                                         kAv1ShowSlotZero, "videotoolbox.av1");
}
#endif

}
}
