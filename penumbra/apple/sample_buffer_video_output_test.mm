#include "penumbra/apple/sample_buffer_video_output.h"

#import <AVFoundation/AVFoundation.h>
#include <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>

#if TARGET_OS_IOS || TARGET_OS_TV
#import <UIKit/UIKit.h>
#endif

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/apple/core_media_convert.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

constexpr std::chrono::seconds kWait(60);

struct Clip {
  StreamInfo info;
  std::vector<EncodedSample> samples;
};

Clip LoadClip(const std::string& name) {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << name;
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  Clip clip;
  for (const StreamInfo& stream : output.streams) {
    if (std::holds_alternative<VideoInfo>(stream.format)) {
      clip.info = stream;
      clip.samples = output.SamplesOf(stream.track_id);
      break;
    }
  }
  EXPECT_FALSE(clip.samples.empty()) << name;
  return clip;
}

class Signal {
 public:
  Signal() : semaphore_(dispatch_semaphore_create(0)) {}
  void Raise() { dispatch_semaphore_signal(semaphore_); }
  bool Wait() {
    return dispatch_semaphore_wait(
               semaphore_,
               dispatch_time(DISPATCH_TIME_NOW, std::chrono::nanoseconds(kWait).count())) == 0;
  }

 private:
  dispatch_semaphore_t semaphore_;
};

std::vector<SampleBuffer> BuildBuffers(const Clip& clip) {
  absl::StatusOr<VideoFormatDescription> format = CreateVideoFormatDescription(clip.info);
  EXPECT_TRUE(format.ok()) << format.status();
  std::vector<SampleBuffer> buffers;
  for (const EncodedSample& sample : clip.samples) {
    absl::StatusOr<SampleBuffer> buffer = CreateVideoSampleBuffer(sample, clip.info, format->get());
    EXPECT_TRUE(buffer.ok()) << buffer.status();
    buffers.push_back(std::move(*buffer));
  }
  return buffers;
}

MediaTime PresentationOf(const EncodedSample& sample) {
  return FromCoreMediaTime(ToCoreMediaTime(sample.pts));
}

absl::Status FeedAll(SampleBufferVideoOutput& output, SampleBufferVideoFeed& feed,
                     const std::vector<SampleBuffer>& buffers, size_t first, size_t last,
                     uint64_t ticket, MediaTime now) {
  const auto ready = std::make_shared<Signal>();
  output.SetReadyCallback([ready] { ready->Raise(); });
  absl::Status result = absl::OkStatus();
  for (size_t i = first; i < last; ++i) {
    for (;;) {
      result = feed.Enqueue(ticket, buffers[i].get(), now);
      if (result.code() != absl::StatusCode::kResourceExhausted) {
        break;
      }
      if (!ready->Wait()) {
        result = absl::DeadlineExceededError("The renderer never became ready");
        break;
      }
    }
    if (!result.ok()) {
      break;
    }
  }
  output.ClearReadyCallback();
  return result;
}

class SampleBufferVideoOutputTest : public ::testing::TestWithParam<const char*> {};

TEST_P(SampleBufferVideoOutputTest, PlaysTheClipToTheEndWithoutErrors) {
  const Clip clip = LoadClip(GetParam());
  const std::vector<SampleBuffer> buffers = BuildBuffers(clip);
  SampleBufferVideoOutput output;
  SampleBufferVideoFeed feed(output);
  ASSERT_TRUE(output.Status().ok());
  const uint64_t ticket = feed.Flush();
  ASSERT_TRUE(FeedAll(output, feed, buffers, 0, buffers.size(), ticket, MediaTime::Zero()).ok());
  EXPECT_EQ(feed.Stats().enqueued, buffers.size());
  MediaTime last = MediaTime::Zero();
  for (const EncodedSample& sample : clip.samples) {
    last = std::max(last, PresentationOf(sample));
  }
  const auto reached = std::make_shared<Signal>();
  output.NotifyWhenReached(last, [reached] { reached->Raise(); });
  ASSERT_TRUE(output.Play(MediaTime::Zero(), 4.0).ok());
  EXPECT_TRUE(reached->Wait());
  output.Pause();
  EXPECT_TRUE(output.Status().ok()) << output.Status();
  EXPECT_GE(output.CurrentTime(), last);
}

INSTANTIATE_TEST_SUITE_P(Codecs, SampleBufferVideoOutputTest,
                         ::testing::Values("h264_high_bframes.mp4", "hevc_main_bframes.mp4",
                                           "hevc_main10_bframes.mp4"));

std::vector<size_t> KeyFramesOf(const Clip& clip) {
  std::vector<size_t> key_frames;
  for (size_t i = 0; i < clip.samples.size(); ++i) {
    if (clip.samples[i].key_frame) {
      key_frames.push_back(i);
    }
  }
  return key_frames;
}

size_t KeyFrameAtOrBefore(const std::vector<size_t>& key_frames, size_t target) {
  size_t start = 0;
  for (const size_t key : key_frames) {
    if (key <= target) {
      start = key;
    }
  }
  return start;
}

absl::Status SeekTo(SampleBufferVideoOutput& output, SampleBufferVideoFeed& feed, const Clip& clip,
                    const std::vector<SampleBuffer>& buffers, size_t start, size_t target) {
  const uint64_t stale = feed.Ticket();
  const uint64_t ticket = feed.Flush();
  if (feed.Enqueue(stale, buffers[start].get(), MediaTime::Zero()).code() !=
      absl::StatusCode::kAborted) {
    return absl::InternalError("A stale ticket was accepted");
  }
  const MediaTime at = PresentationOf(clip.samples[target]);
  const size_t end = std::min(buffers.size(), target + 4);
  if (absl::Status fed = FeedAll(output, feed, buffers, start, end, ticket, at); !fed.ok()) {
    return fed;
  }
  if (absl::Status played = output.Play(at, 1.0); !played.ok()) {
    return played;
  }
  return output.Status();
}

std::vector<size_t> SeekTargets(size_t count, uint32_t seed) {
  std::mt19937 random(seed);
  std::vector<size_t> targets;
  targets.reserve(100);
  for (size_t i = 0; i < 100; ++i) {
    targets.push_back(random() % count);
  }
  return targets;
}

TEST(SampleBufferVideoOutputSeekTest, HundredRandomSeeksKeepThePipelineAlive) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const std::vector<SampleBuffer> buffers = BuildBuffers(clip);
  const std::vector<size_t> key_frames = KeyFramesOf(clip);
  ASSERT_FALSE(key_frames.empty());
  SampleBufferVideoOutput output;
  SampleBufferVideoFeed feed(output);
  int seek = 0;
  for (const size_t target : SeekTargets(buffers.size(), 99)) {
    const absl::Status result =
        SeekTo(output, feed, clip, buffers, KeyFrameAtOrBefore(key_frames, target), target);
    ASSERT_TRUE(result.ok()) << result << " at seek " << seek;
    ++seek;
  }
  output.Pause();
  EXPECT_EQ(feed.Stats().stale, 100U);
}

TEST(SampleBufferVideoOutputSharedClockTest, FollowsAnExternalSynchroniser) {
  AVSampleBufferRenderSynchronizer* const clock = [[AVSampleBufferRenderSynchronizer alloc] init];
  SampleBufferVideoOutput output((__bridge CFTypeRef)clock);
  [clock setRate:1.0F time:CMTimeMake(5, 1)];
  EXPECT_GE(output.CurrentTime(), MediaTime::FromSeconds(5));
  EXPECT_LT(output.CurrentTime(), MediaTime::FromSeconds(6));
  output.Pause();
  const auto deadline = std::chrono::steady_clock::now() + kWait;
  while (clock.rate != 0.0F && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  EXPECT_EQ(clock.rate, 0.0F);
}

TEST(SampleBufferVideoOutputHoldTest, SetsTheTimeWithoutStartingTheClock) {
  SampleBufferVideoOutput output;
  ASSERT_TRUE(output.Play(MediaTime::Zero(), 1.0).ok());
  output.Hold(MediaTime::FromSeconds(12));
  EXPECT_EQ(output.CurrentTime(), MediaTime::FromSeconds(12));
}

TEST(SampleBufferVideoOutputResumptionTest, ReportsAChangedFlushRequirementOfItsOwnRenderer) {
  SampleBufferVideoOutput output;
  const SampleBufferVideoOutput other;
  auto* const layer = (__bridge AVSampleBufferDisplayLayer*)output.DisplayLayer();
  auto* const other_layer = (__bridge AVSampleBufferDisplayLayer*)other.DisplayLayer();
  int calls = 0;
  output.SetDecodingResumptionCallback([&calls] { ++calls; });
  const auto post = [](AVSampleBufferDisplayLayer* target) {
    [NSNotificationCenter.defaultCenter
        postNotificationName:
            AVSampleBufferVideoRendererRequiresFlushToResumeDecodingDidChangeNotification
                      object:target.sampleBufferRenderer];
  };
  post(layer);
  EXPECT_EQ(calls, 1);
  post(other_layer);
  EXPECT_EQ(calls, 1);
  output.SetDecodingResumptionCallback({});
  post(layer);
  EXPECT_EQ(calls, 1);
  EXPECT_TRUE(output.CanResumeDecoding());
}

#if TARGET_OS_IOS || TARGET_OS_TV
TEST(SampleBufferVideoOutputResumptionTest, WaitsForTheForegroundBeforeDecodingAgain) {
  SampleBufferVideoOutput output;
  int calls = 0;
  output.SetDecodingResumptionCallback([&calls] { ++calls; });
  NSNotificationCenter* const center = NSNotificationCenter.defaultCenter;
  [center postNotificationName:UIApplicationDidEnterBackgroundNotification object:nil];
  EXPECT_FALSE(output.CanResumeDecoding());
  EXPECT_EQ(calls, 0);
  [center postNotificationName:UIApplicationWillEnterForegroundNotification object:nil];
  EXPECT_TRUE(output.CanResumeDecoding());
  EXPECT_EQ(calls, 1);
  [center postNotificationName:UIApplicationDidBecomeActiveNotification object:nil];
  EXPECT_EQ(calls, 2);
}
#endif

TEST(SampleBufferVideoOutputRejectTest, RefusesRatesAndTimesItCannotUse) {
  SampleBufferVideoOutput output;
  EXPECT_EQ(output.Play(MediaTime::Zero(), 0.0).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(output.Play(MediaTime::Unknown(), 1.0).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_NE(output.DisplayLayer(), nullptr);
}

}
}
