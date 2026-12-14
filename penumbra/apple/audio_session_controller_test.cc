#include "penumbra/apple/audio_session_controller.h"

#include <string>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"

namespace penumbra::apple {
namespace {

class SpyBackend final : public AudioSessionBackend {
 public:
  absl::Status Configure(const AudioSessionConfig& config) override {
    calls.emplace_back("configure");
    last_config = config;
    return configure_result;
  }

  absl::Status SetActive(bool active) override {
    calls.emplace_back(active ? "activate" : "deactivate");
    return active ? activate_result : absl::OkStatus();
  }

  std::vector<std::string> calls;
  AudioSessionConfig last_config;
  absl::Status configure_result;
  absl::Status activate_result;
};

class FakePlayback final : public PlaybackControl {
 public:
  [[nodiscard]] bool IsPlaying() const override { return playing; }

  void Pause() override {
    playing = false;
    ++pauses;
  }

  void Resume() override {
    playing = true;
    ++resumes;
  }

  bool playing = false;
  int pauses = 0;
  int resumes = 0;
};

struct Fixture {
  explicit Fixture(AudioSessionConfig config = {})
      : controller(config, backend, playback) {}

  SpyBackend backend;
  FakePlayback playback;
  AudioSessionController controller;
};

TEST(AudioSessionControllerTest, ActivationConfiguresThenActivatesTheSession) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  EXPECT_EQ(fixture.backend.calls,
            (std::vector<std::string>{"configure", "activate"}));
  EXPECT_TRUE(fixture.controller.Active());
  EXPECT_EQ(fixture.backend.last_config.category,
            AudioSessionCategory::kPlayback);
  EXPECT_EQ(fixture.backend.last_config.mode, AudioSessionMode::kMoviePlayback);
  EXPECT_EQ(fixture.backend.last_config.route_sharing_policy,
            RouteSharingPolicy::kLongFormVideo);
}

TEST(AudioSessionControllerTest, ActivationPassesTheConfiguredValues) {
  Fixture fixture({.manage = true,
                   .category = AudioSessionCategory::kAmbient,
                   .mode = AudioSessionMode::kSpokenAudio,
                   .route_sharing_policy = RouteSharingPolicy::kDefault,
                   .resume_after_interruption = false,
                   .pause_on_route_loss = false});
  ASSERT_TRUE(fixture.controller.Activate().ok());
  EXPECT_EQ(fixture.backend.last_config.category,
            AudioSessionCategory::kAmbient);
  EXPECT_EQ(fixture.backend.last_config.mode, AudioSessionMode::kSpokenAudio);
  EXPECT_EQ(fixture.backend.last_config.route_sharing_policy,
            RouteSharingPolicy::kDefault);
}

TEST(AudioSessionControllerTest, ActivatingTwiceTouchesTheSessionOnce) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  ASSERT_TRUE(fixture.controller.Activate().ok());
  EXPECT_EQ(fixture.backend.calls.size(), 2U);
}

TEST(AudioSessionControllerTest,
     ConfigurationFailureLeavesTheControllerInactive) {
  Fixture fixture;
  fixture.backend.configure_result = absl::InternalError("category refused");
  EXPECT_EQ(fixture.controller.Activate().code(), absl::StatusCode::kInternal);
  EXPECT_FALSE(fixture.controller.Active());
  EXPECT_EQ(fixture.backend.calls, (std::vector<std::string>{"configure"}));
}

TEST(AudioSessionControllerTest, ActivationFailureLeavesTheControllerInactive) {
  Fixture fixture;
  fixture.backend.activate_result = absl::InternalError("session busy");
  EXPECT_FALSE(fixture.controller.Activate().ok());
  EXPECT_FALSE(fixture.controller.Active());
}

TEST(AudioSessionControllerTest, DeactivationReleasesTheSession) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.controller.Deactivate();
  EXPECT_EQ(fixture.backend.calls.back(), "deactivate");
  EXPECT_FALSE(fixture.controller.Active());
  fixture.controller.Deactivate();
  EXPECT_EQ(fixture.backend.calls.size(), 3U);
}

TEST(AudioSessionControllerTest, InterruptionPausesPlayback) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  EXPECT_FALSE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.pauses, 1);
  EXPECT_TRUE(fixture.controller.Interrupted());
}

TEST(AudioSessionControllerTest, InterruptionEndWithShouldResumeResumes) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_TRUE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.resumes, 1);
  EXPECT_FALSE(fixture.controller.Interrupted());
  EXPECT_EQ(fixture.backend.calls.back(), "activate");
}

TEST(AudioSessionControllerTest,
     InterruptionEndWithoutShouldResumeStaysPaused) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionEnded(false);
  EXPECT_FALSE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.resumes, 0);
}

TEST(AudioSessionControllerTest, ResumeSettingOffKeepsPlaybackPaused) {
  Fixture fixture({.manage = true,
                   .category = AudioSessionCategory::kPlayback,
                   .mode = AudioSessionMode::kMoviePlayback,
                   .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                   .resume_after_interruption = false,
                   .pause_on_route_loss = true});
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_FALSE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.pauses, 1);
}

TEST(AudioSessionControllerTest,
     PlaybackPausedBeforeTheInterruptionStaysPaused) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_EQ(fixture.playback.pauses, 0);
  EXPECT_EQ(fixture.playback.resumes, 0);
}

TEST(AudioSessionControllerTest,
     PlaybackStartedByTheUserDuringTheInterruptionIsKept) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_EQ(fixture.playback.resumes, 0);
  EXPECT_TRUE(fixture.playback.playing);
}

TEST(AudioSessionControllerTest, ReactivationFailureKeepsPlaybackPaused) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.backend.activate_result = absl::InternalError("session busy");
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_FALSE(fixture.playback.playing);
}

TEST(AudioSessionControllerTest, RepeatedInterruptionBeginsPauseOnce) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionBegan();
  EXPECT_EQ(fixture.playback.pauses, 1);
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_EQ(fixture.playback.resumes, 1);
}

TEST(AudioSessionControllerTest, InterruptionEndWithoutBeginIsIgnored) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_EQ(fixture.playback.resumes, 0);
  EXPECT_EQ(fixture.backend.calls.size(), 2U);
}

TEST(AudioSessionControllerTest, InterruptionsBeforeActivationAreIgnored) {
  Fixture fixture;
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  EXPECT_TRUE(fixture.playback.playing);
  EXPECT_FALSE(fixture.controller.Interrupted());
}

TEST(AudioSessionControllerTest, LosingTheOldDevicePausesPlayback) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnRouteChange(RouteChangeReason::kOldDeviceUnavailable);
  EXPECT_FALSE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.pauses, 1);
}

TEST(AudioSessionControllerTest, OtherRouteChangesLeavePlaybackRunning) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  for (const RouteChangeReason reason :
       {RouteChangeReason::kUnknown, RouteChangeReason::kNewDeviceAvailable,
        RouteChangeReason::kCategoryChange, RouteChangeReason::kOverride,
        RouteChangeReason::kWakeFromSleep,
        RouteChangeReason::kNoSuitableRouteForCategory,
        RouteChangeReason::kRouteConfigurationChange}) {
    fixture.controller.OnRouteChange(reason);
  }
  EXPECT_TRUE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.pauses, 0);
}

TEST(AudioSessionControllerTest, RouteLossSettingOffKeepsPlaybackRunning) {
  Fixture fixture({.manage = true,
                   .category = AudioSessionCategory::kPlayback,
                   .mode = AudioSessionMode::kMoviePlayback,
                   .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                   .resume_after_interruption = true,
                   .pause_on_route_loss = false});
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnRouteChange(RouteChangeReason::kOldDeviceUnavailable);
  EXPECT_TRUE(fixture.playback.playing);
}

TEST(AudioSessionControllerTest,
     RouteLossDuringAnInterruptionCancelsTheResume) {
  Fixture fixture;
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnRouteChange(RouteChangeReason::kOldDeviceUnavailable);
  fixture.controller.OnInterruptionEnded(true);
  EXPECT_FALSE(fixture.playback.playing);
  EXPECT_EQ(fixture.playback.resumes, 0);
}

TEST(AudioSessionControllerTest, UnmanagedSessionNeverTouchesTheBackend) {
  Fixture fixture({.manage = false,
                   .category = AudioSessionCategory::kPlayback,
                   .mode = AudioSessionMode::kMoviePlayback,
                   .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                   .resume_after_interruption = true,
                   .pause_on_route_loss = true});
  ASSERT_TRUE(fixture.controller.Activate().ok());
  fixture.playback.playing = true;
  fixture.controller.OnInterruptionBegan();
  fixture.controller.OnInterruptionEnded(true);
  fixture.controller.OnRouteChange(RouteChangeReason::kOldDeviceUnavailable);
  fixture.controller.Deactivate();
  EXPECT_TRUE(fixture.backend.calls.empty());
  EXPECT_EQ(fixture.playback.pauses, 2);
  EXPECT_EQ(fixture.playback.resumes, 1);
}

}
}
