#include "penumbra/apple/audio_session_notifications.h"

#import <Foundation/Foundation.h>

#include <string>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/apple/audio_session_controller.h"

namespace penumbra::apple {
namespace {

class RecordingBackend final : public AudioSessionBackend {
 public:
  absl::Status Configure([[maybe_unused]] const AudioSessionConfig& config) override {
    calls.emplace_back("configure");
    return absl::OkStatus();
  }

  absl::Status SetActive(bool active) override {
    calls.emplace_back(active ? "activate" : "deactivate");
    return absl::OkStatus();
  }

  std::vector<std::string> calls;
};

class RecordingPlayback final : public PlaybackControl {
 public:
  [[nodiscard]] bool IsPlaying() const override { return playing; }

  void Pause() override {
    playing = false;
    events.emplace_back("pause");
  }

  void Resume() override {
    playing = true;
    events.emplace_back("play");
  }

  bool playing = true;
  std::vector<std::string> events;
};

struct Harness {
  explicit Harness(AudioSessionConfig config = {})
      : center([[NSNotificationCenter alloc] init]), controller(config, backend, playback) {
    EXPECT_TRUE(controller.Activate().ok());
    bridge = std::make_unique<AudioSessionNotificationBridge>(center, nil, controller);
  }

  void PostInterruption(NSUInteger type, NSUInteger options) const {
    NSMutableDictionary* const info = [NSMutableDictionary dictionary];
    info[InterruptionTypeKey()] = @(type);
    if (options != 0) {
      info[InterruptionOptionKey()] = @(options);
    }
    [center postNotificationName:InterruptionNotificationName() object:nil userInfo:info];
  }

  void PostRouteChange(NSUInteger reason) const {
    [center postNotificationName:RouteChangeNotificationName()
                          object:nil
                        userInfo:@{
                          RouteChangeReasonKey() : @(reason)
                        }];
  }

  NSNotificationCenter* center;
  RecordingBackend backend;
  RecordingPlayback playback;
  AudioSessionController controller;
  std::unique_ptr<AudioSessionNotificationBridge> bridge;
};

TEST(AudioSessionNotificationsTest, InterruptionBeginPausesAndShouldResumeResumes) {
  const Harness harness;
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  EXPECT_EQ(harness.playback.events, (std::vector<std::string>{"pause"}));
  harness.PostInterruption(kInterruptionTypeEnded, kInterruptionOptionShouldResume);
  EXPECT_EQ(harness.playback.events, (std::vector<std::string>{"pause", "play"}));
}

TEST(AudioSessionNotificationsTest, InterruptionEndWithoutTheOptionStaysPaused) {
  const Harness harness;
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.PostInterruption(kInterruptionTypeEnded, 0);
  EXPECT_EQ(harness.playback.events, (std::vector<std::string>{"pause"}));
}

TEST(AudioSessionNotificationsTest, OldDeviceUnavailablePausesPlayback) {
  const Harness harness;
  harness.PostRouteChange(2);
  EXPECT_EQ(harness.playback.events, (std::vector<std::string>{"pause"}));
}

TEST(AudioSessionNotificationsTest, NewDeviceAvailableLeavesPlaybackRunning) {
  const Harness harness;
  harness.PostRouteChange(1);
  harness.PostRouteChange(3);
  EXPECT_TRUE(harness.playback.events.empty());
}

TEST(AudioSessionNotificationsTest, MalformedNotificationsAreIgnored) {
  const Harness harness;
  [harness.center postNotificationName:InterruptionNotificationName() object:nil userInfo:nil];
  [harness.center postNotificationName:InterruptionNotificationName()
                                object:nil
                              userInfo:@{InterruptionTypeKey() : @"began"}];
  harness.PostInterruption(99, 0);
  [harness.center postNotificationName:RouteChangeNotificationName() object:nil userInfo:nil];
  [harness.center postNotificationName:RouteChangeNotificationName()
                                object:nil
                              userInfo:@{RouteChangeReasonKey() : @"unplugged"}];
  EXPECT_TRUE(harness.playback.events.empty());
}

TEST(AudioSessionNotificationsTest, UnmanagedSessionObservesWithoutTouchingTheBackend) {
  const Harness harness({.manage = false,
                         .category = AudioSessionCategory::kPlayback,
                         .mode = AudioSessionMode::kMoviePlayback,
                         .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                         .resume_after_interruption = true,
                         .pause_on_route_loss = true});
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.PostInterruption(kInterruptionTypeEnded, kInterruptionOptionShouldResume);
  harness.PostRouteChange(2);
  EXPECT_TRUE(harness.backend.calls.empty());
  EXPECT_EQ(harness.playback.events, (std::vector<std::string>{"pause", "play", "pause"}));
}

TEST(AudioSessionNotificationsTest, DestroyingTheBridgeStopsDelivery) {
  Harness harness;
  harness.bridge.reset();
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.PostRouteChange(2);
  EXPECT_TRUE(harness.playback.events.empty());
}

TEST(AudioSessionNotificationsTest, RouteChangeReasonsMapToTheirNames) {
  EXPECT_EQ(RouteChangeReasonFromRaw(0), RouteChangeReason::kUnknown);
  EXPECT_EQ(RouteChangeReasonFromRaw(1), RouteChangeReason::kNewDeviceAvailable);
  EXPECT_EQ(RouteChangeReasonFromRaw(2), RouteChangeReason::kOldDeviceUnavailable);
  EXPECT_EQ(RouteChangeReasonFromRaw(3), RouteChangeReason::kCategoryChange);
  EXPECT_EQ(RouteChangeReasonFromRaw(4), RouteChangeReason::kOverride);
  EXPECT_EQ(RouteChangeReasonFromRaw(5), RouteChangeReason::kUnknown);
  EXPECT_EQ(RouteChangeReasonFromRaw(6), RouteChangeReason::kWakeFromSleep);
  EXPECT_EQ(RouteChangeReasonFromRaw(7), RouteChangeReason::kNoSuitableRouteForCategory);
  EXPECT_EQ(RouteChangeReasonFromRaw(8), RouteChangeReason::kRouteConfigurationChange);
  EXPECT_EQ(RouteChangeReasonFromRaw(1000), RouteChangeReason::kUnknown);
}

}
}
