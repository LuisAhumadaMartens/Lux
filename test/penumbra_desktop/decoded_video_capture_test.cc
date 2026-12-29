#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/decode_session.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

using decode_test::ClipStream;
using decode_test::ConfigOf;
using decode_test::DecodeOutput;
using decode_test::EventCollector;

struct Capture {
  std::mutex mutex;
  std::vector<std::string> digests;
  std::vector<int64_t> times_us;
};

absl::StatusOr<std::unique_ptr<Port>> CapturingPort(
    const std::shared_ptr<Capture>& capture) {
  DesktopPortOptions options;
  options.headless = true;
  options.decoded_video_capture = [capture](const DecodedVideoFrame& frame) {
    const std::scoped_lock lock(capture->mutex);
    capture->digests.push_back(decode_test::DigestVideoFrame(frame));
    capture->times_us.push_back(frame.presentation_time.InMicroseconds());
  };
  return CreatePort(std::move(options));
}

DecodeOutput Decode(Port& port, const ClipStream& stream) {
  auto events = std::make_shared<EventCollector>();
  auto decoder = port.CreateDecoder(
      decode_test::FindCandidate(port, stream.info.type(),
                                 stream.info.type() == StreamType::kVideo
                                     ? "ffmpeg.vp9"
                                     : "ffmpeg.opus"),
      ConfigOf(stream), 1, events);
  EXPECT_TRUE(decoder.ok()) << decoder.status();
  if (!decoder.ok()) {
    return {};
  }
  DecodeOutput output = decode_test::RunDecode({.decoder = decoder->get(),
                                                .events = events.get(),
                                                .ticket = 1,
                                                .samples = stream.samples,
                                                .end_stream = true,
                                                .stop_after_writes = 0});
  EXPECT_TRUE((*decoder)->Stop().ok());
  return output;
}

TEST(DecodedVideoCaptureTest, SeesEveryDecodedVideoFrameInOutputOrder) {
  const ClipStream stream =
      decode_test::Load("vp9_profile0.webm", StreamType::kVideo);
  ASSERT_FALSE(stream.samples.empty());
  auto capture = std::make_shared<Capture>();
  auto port = CapturingPort(capture);
  ASSERT_TRUE(port.ok()) << port.status();

  const DecodeOutput output = Decode(**port, stream);

  ASSERT_FALSE(output.timed_out);
  ASSERT_TRUE(output.end_of_stream);
  ASSERT_TRUE(output.errors.empty());
  ASSERT_EQ(output.video.size(), stream.samples.size());
  std::vector<int64_t> delivered_us;
  delivered_us.reserve(output.video.size());
  for (const DecodedVideoFrame& frame : output.video) {
    delivered_us.push_back(frame.presentation_time.InMicroseconds());
  }
  const std::scoped_lock lock(capture->mutex);
  EXPECT_EQ(capture->digests, decode_test::Digests(output.video));
  EXPECT_EQ(capture->times_us, delivered_us);
}

TEST(DecodedVideoCaptureTest, LeavesAudioDecodersAlone) {
  const ClipStream stream = decode_test::Load("opus.ogg", StreamType::kAudio);
  ASSERT_FALSE(stream.samples.empty());
  auto capture = std::make_shared<Capture>();
  auto port = CapturingPort(capture);
  ASSERT_TRUE(port.ok()) << port.status();

  const DecodeOutput output = Decode(**port, stream);

  ASSERT_FALSE(output.timed_out);
  ASSERT_TRUE(output.end_of_stream);
  EXPECT_FALSE(output.audio.empty());
  const std::scoped_lock lock(capture->mutex);
  EXPECT_TRUE(capture->digests.empty());
}

TEST(DecodedVideoCaptureTest, StillRefusesADecoderWithoutCallbacks) {
  const ClipStream stream =
      decode_test::Load("vp9_profile0.webm", StreamType::kVideo);
  auto port = CapturingPort(std::make_shared<Capture>());
  ASSERT_TRUE(port.ok()) << port.status();

  const auto decoder = (*port)->CreateDecoder(
      decode_test::FindCandidate(**port, StreamType::kVideo, "ffmpeg.vp9"),
      ConfigOf(stream), 1, nullptr);

  EXPECT_FALSE(decoder.ok());
}

}
}
