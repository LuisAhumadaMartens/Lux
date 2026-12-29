#include "penumbra/apple/video_output.h"

#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>
#import <TargetConditionals.h>

#include <array>
#include <cstdint>
#include <deque>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/apple/apple_port.h"
#include "penumbra/apple/avplayer_url_player.h"
#include "penumbra/apple/sample_buffer_video_output.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

class ManualRunner final : public ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    static_cast<void>(delay);
    tasks_.push_back(std::move(task));
    return absl::OkStatus();
  }
  [[nodiscard]] bool RunsTasksInCurrentSequence() const override { return true; }

 private:
  std::deque<Task> tasks_;
};

class SilentCallbacks final : public PlayerCallbacks {
 public:
  absl::Status OnEvent(PlayerEvent event) override {
    static_cast<void>(event);
    return absl::OkStatus();
  }
};

CALayer* MakeHost(CGFloat width, CGFloat height) {
  CALayer* const layer = [CALayer layer];
  layer.bounds = CGRectMake(0, 0, width, height);
  return layer;
}

void ExpectFills(CALayer* content, CALayer* host) {
  EXPECT_EQ(content.superlayer, host);
  EXPECT_FALSE(content.hidden);
  EXPECT_TRUE(CGRectEqualToRect(content.frame, host.bounds));
}

TEST(VideoOutputTest, ContentShownBeforeTheHostAppearsWhenItArrives) {
  VideoOutput output;
  CALayer* const content = [CALayer layer];
  content.hidden = YES;
  output.Show((__bridge CFTypeRef)content);
  EXPECT_EQ(content.superlayer, nil);

  CALayer* const host = MakeHost(320, 180);
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  ExpectFills(content, host);
}

TEST(VideoOutputTest, ContentShownLaterGoesUnderTheHostsOwnLayers) {
  VideoOutput output;
  CALayer* const host = MakeHost(320, 180);
  CALayer* const overlay = [CALayer layer];
  [host addSublayer:overlay];
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());

  CALayer* const content = [CALayer layer];
  output.Show((__bridge CFTypeRef)content);

  ExpectFills(content, host);
  ASSERT_EQ(host.sublayers.count, 2U);
  EXPECT_EQ(host.sublayers[0], content);
  EXPECT_EQ(host.sublayers[1], overlay);
}

TEST(VideoOutputTest, ContentFollowsTheHostsBounds) {
  VideoOutput output;
  CALayer* const host = MakeHost(320, 180);
  CALayer* const content = [CALayer layer];
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  output.Show((__bridge CFTypeRef)content);

  host.bounds = CGRectMake(0, 0, 640, 360);

  EXPECT_TRUE(CGRectEqualToRect(content.frame, CGRectMake(0, 0, 640, 360)));
}

TEST(VideoOutputTest, SampleBufferRotationKeepsTheUprightLayerCentredOnResize) {
  VideoOutput output;
  SampleBufferVideoOutput video;
  auto* const layer = (__bridge AVSampleBufferDisplayLayer*)video.DisplayLayer();
  CALayer* const host = MakeHost(320, 180);
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  output.Show(video.DisplayLayer());
  const CGFloat top = TARGET_OS_OSX ? 1 : -1;
  const CGPoint top_right = CGPointMake(1, top);
  const std::array cases = {std::pair{VideoRotation::kNone, top_right},
                            std::pair{VideoRotation::k90, CGPointMake(1, -top)},
                            std::pair{VideoRotation::k180, CGPointMake(-1, -top)},
                            std::pair{VideoRotation::k270, CGPointMake(-1, top)}};
  for (const auto& [rotation, expected_corner] : cases) {
    video.SetRotation(rotation);
    const CGPoint corner = CGPointApplyAffineTransform(top_right, [layer affineTransform]);
    EXPECT_TRUE(CGPointEqualToPoint(corner, expected_corner));
    EXPECT_EQ(layer.superlayer, host);
    EXPECT_TRUE(CGPointEqualToPoint(layer.position, CGPointMake(160, 90)));
    const CGSize expected = SwapsAxes(rotation) ? CGSizeMake(180, 320) : CGSizeMake(320, 180);
    EXPECT_TRUE(CGSizeEqualToSize(layer.bounds.size, expected));
  }

  host.bounds = CGRectMake(12, 8, 640, 360);
  EXPECT_TRUE(CGSizeEqualToSize(layer.bounds.size, CGSizeMake(360, 640)));
  EXPECT_TRUE(CGPointEqualToPoint(layer.position, CGPointMake(332, 188)));
  EXPECT_TRUE([layer.videoGravity isEqualToString:AVLayerVideoGravityResizeAspect]);
  video.SetRotation(VideoRotation::kNone);
  ExpectFills(layer, host);

  CALayer* const flipped_host = MakeHost(360, 640);
  flipped_host.geometryFlipped = YES;
  video.SetRotation(VideoRotation::k90);
  ASSERT_TRUE(output.SetHost((__bridge void*)flipped_host).ok());
  const CGPoint flipped_top_right = CGPointMake(1, -top);
  EXPECT_TRUE(CGPointEqualToPoint(
      CGPointApplyAffineTransform(flipped_top_right, layer.affineTransform), top_right));
  ExpectFills(layer, flipped_host);
}

TEST(VideoOutputTest, ANewHostTakesTheContentFromTheOldOne) {
  VideoOutput output;
  CALayer* const first = MakeHost(320, 180);
  CALayer* const second = MakeHost(160, 90);
  CALayer* const content = [CALayer layer];
  output.Show((__bridge CFTypeRef)content);
  ASSERT_TRUE(output.SetHost((__bridge void*)first).ok());

  ASSERT_TRUE(output.SetHost((__bridge void*)second).ok());

  ExpectFills(content, second);
  EXPECT_EQ(first.sublayers.count, 0U);
  first.bounds = CGRectMake(0, 0, 10, 10);
  EXPECT_TRUE(CGRectEqualToRect(content.frame, second.bounds));
}

TEST(VideoOutputTest, NullDetachesAndStopsFollowing) {
  VideoOutput output;
  CALayer* const host = MakeHost(320, 180);
  CALayer* const content = [CALayer layer];
  output.Show((__bridge CFTypeRef)content);
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());

  ASSERT_TRUE(output.SetHost(nullptr).ok());

  EXPECT_EQ(content.superlayer, nil);
  host.bounds = CGRectMake(0, 0, 10, 10);
  EXPECT_TRUE(CGRectEqualToRect(content.frame, CGRectMake(0, 0, 320, 180)));
}

TEST(VideoOutputTest, AHostThatIsNotALayerIsRejectedAndDetaches) {
  VideoOutput output;
  CALayer* const host = MakeHost(320, 180);
  CALayer* const content = [CALayer layer];
  output.Show((__bridge CFTypeRef)content);
  ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  NSObject* const other = [[NSObject alloc] init];

  EXPECT_EQ(output.SetHost((__bridge void*)other).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(content.superlayer, nil);
}

TEST(VideoOutputTest, TheHostIsKeptUntilItIsDetached) {
  VideoOutput output;
  __weak CALayer* weak_host = nil;
  @autoreleasepool {
    CALayer* const host = MakeHost(320, 180);
    weak_host = host;
    ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  }
  EXPECT_NE(weak_host, nil);
  @autoreleasepool {
    ASSERT_TRUE(output.SetHost(nullptr).ok());
    [CATransaction flush];
  }
  EXPECT_EQ(weak_host, nil);
}

TEST(VideoOutputTest, DestructionDetaches) {
  CALayer* const host = MakeHost(320, 180);
  CALayer* const content = [CALayer layer];
  {
    VideoOutput output;
    output.Show((__bridge CFTypeRef)content);
    ASSERT_TRUE(output.SetHost((__bridge void*)host).ok());
  }
  EXPECT_EQ(content.superlayer, nil);
  host.bounds = CGRectMake(0, 0, 10, 10);
}

struct PortHarness {
  PortHarness() {
    ApplePortOptions options;
    options.log = [](LogLevel, std::string_view) {};
    auto created = CreateApplePort(std::move(options));
    EXPECT_TRUE(created.ok()) << created.status();
    port = *std::move(created);
    EXPECT_TRUE(port->SetControlTaskRunner(runner).ok());
  }

  std::shared_ptr<ManualRunner> runner = std::make_shared<ManualRunner>();
  std::shared_ptr<SilentCallbacks> callbacks = std::make_shared<SilentCallbacks>();
  std::unique_ptr<Port> port;
};

PlayerConfig VideoOnlyConfig() {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/h264_high_bframes.mp4",
                     std::ios::binary);
  EXPECT_TRUE(file.is_open());
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;

  PlayerConfig config;
  for (StreamInfo stream : output.streams) {
    if (stream.type() == StreamType::kVideo) {
      stream.track_id = 1;
      config.streams.push_back({.info = std::move(stream),
                                .encryption_scheme = std::nullopt,
                                .output_mode = OutputMode::kPunchOut});
    }
  }
  EXPECT_EQ(config.streams.size(), 1U);
  return config;
}

TEST(ApplePortVideoOutputTest, ShowsThePipelinePlayersLayerInTheHost) {
  PortHarness harness;
  CALayer* const host = MakeHost(320, 180);
  ASSERT_TRUE(harness.port->SetVideoOutput((__bridge void*)host).ok());

  auto player = harness.port->CreatePlayer(VideoOnlyConfig(), harness.callbacks);
  ASSERT_TRUE(player.ok()) << player.status();

  auto* const layer = (__bridge CALayer*)GetApplePlayerDisplayLayer(**player);
  ExpectFills(layer, host);

  player->reset();
  EXPECT_EQ(host.sublayers.count, 0U);
}

TEST(ApplePortVideoOutputTest, AnOutputSetAfterThePlayerShowsItsLayer) {
  PortHarness harness;
  auto player = harness.port->CreatePlayer(VideoOnlyConfig(), harness.callbacks);
  ASSERT_TRUE(player.ok()) << player.status();
  CALayer* const host = MakeHost(320, 180);

  ASSERT_TRUE(harness.port->SetVideoOutput((__bridge void*)host).ok());

  ExpectFills((__bridge CALayer*)GetApplePlayerDisplayLayer(**player), host);
  ASSERT_TRUE(harness.port->SetVideoOutput(nullptr).ok());
  EXPECT_EQ(host.sublayers.count, 0U);
}

TEST(ApplePortVideoOutputTest, ShowsTheUrlPlayersLayerInTheHost) {
  PortHarness harness;
  CALayer* const host = MakeHost(320, 180);
  ASSERT_TRUE(harness.port->SetVideoOutput((__bridge void*)host).ok());
  UrlPlayerConfig config;
  config.url = "http://127.0.0.1:9/absent.m3u8";

  auto player = harness.port->CreateUrlPlayer(std::move(config), harness.callbacks);
  ASSERT_TRUE(player.ok()) << player.status();

  ASSERT_EQ(host.sublayers.count, 1U);
  EXPECT_TRUE([host.sublayers[0] isKindOfClass:[AVPlayerLayer class]]);
  ExpectFills(host.sublayers[0], host);

  ASSERT_TRUE((*player)->Stop().ok());
  EXPECT_EQ(host.sublayers.count, 0U);
}

}
}
