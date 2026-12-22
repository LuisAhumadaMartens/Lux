#include "penumbra/apple/audio_session_attachment.h"

#import <Foundation/Foundation.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/apple/audio_session_controller.h"
#include "penumbra/apple/audio_session_notifications.h"

namespace penumbra::apple {
namespace {

struct BackendLog {
  std::mutex mutex;
  std::vector<std::string> calls;
  absl::Status activation_status;

  [[nodiscard]] std::vector<std::string> Calls() {
    const std::scoped_lock lock(mutex);
    return calls;
  }
};

class SpyBackend final : public AudioSessionBackend {
 public:
  explicit SpyBackend(std::shared_ptr<BackendLog> log) : log_(std::move(log)) {}

  absl::Status Configure([[maybe_unused]] const AudioSessionConfig& config) override {
    const std::scoped_lock lock(log_->mutex);
    log_->calls.emplace_back("configure");
    return absl::OkStatus();
  }

  absl::Status SetActive(bool active) override {
    const std::scoped_lock lock(log_->mutex);
    log_->calls.emplace_back(active ? "activate" : "deactivate");
    return active ? log_->activation_status : absl::OkStatus();
  }

 private:
  std::shared_ptr<BackendLog> log_;
};

class SpyPlayback final : public PlaybackControl {
 public:
  [[nodiscard]] bool IsPlaying() const override {
    const std::scoped_lock lock(mutex_);
    return playing_;
  }

  void Pause() override { Record(false, "pause"); }
  void Resume() override { Record(true, "play"); }

  [[nodiscard]] std::vector<std::string> Events() const {
    const std::scoped_lock lock(mutex_);
    return events_;
  }

  bool WaitForEvents(size_t count) {
    std::unique_lock lock(mutex_);
    return changed_.wait_for(lock, std::chrono::seconds(20),
                             [&] { return events_.size() >= count; });
  }

 private:
  void Record(bool playing, const char* name) {
    {
      const std::scoped_lock lock(mutex_);
      playing_ = playing;
      events_.emplace_back(name);
    }
    changed_.notify_all();
  }

  mutable std::mutex mutex_;
  std::condition_variable changed_;
  bool playing_ = true;
  std::vector<std::string> events_;
};

struct Harness {
  explicit Harness(AudioSessionConfig config = {})
      : center([[NSNotificationCenter alloc] init]), log(std::make_shared<BackendLog>()) {
    Create(config);
  }

  void Create(const AudioSessionConfig& config) {
    auto created = CreateAudioSessionAttachment(
        config, playback,
        AudioSessionAttachmentOptions{.backend = std::make_unique<SpyBackend>(log),
                                      .notification_center = (__bridge void*)center});
    status = created.status();
    if (created.ok()) {
      attachment = *std::move(created);
    }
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
  std::shared_ptr<BackendLog> log;
  SpyPlayback playback;
  absl::Status status;
  std::unique_ptr<AudioSessionAttachment> attachment;
};

TEST(AudioSessionAttachmentTest, ConfiguresAndActivatesAManagedSessionAndReleasesIt) {
  auto harness = std::make_unique<Harness>();
  ASSERT_TRUE(harness->status.ok());
  EXPECT_EQ(harness->log->Calls(), (std::vector<std::string>{"configure", "activate"}));
  const std::shared_ptr<BackendLog> log = harness->log;
  harness.reset();
  EXPECT_EQ(log->Calls(), (std::vector<std::string>{"configure", "activate", "deactivate"}));
}

TEST(AudioSessionAttachmentTest, AnUnmanagedSessionNeverTouchesTheBackend) {
  auto harness = std::make_unique<Harness>(
      AudioSessionConfig{.manage = false,
                         .category = AudioSessionCategory::kPlayback,
                         .mode = AudioSessionMode::kMoviePlayback,
                         .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                         .resume_after_interruption = true,
                         .pause_on_route_loss = true});
  ASSERT_TRUE(harness->status.ok());
  harness->PostInterruption(kInterruptionTypeBegan, 0);
  ASSERT_TRUE(harness->playback.WaitForEvents(1));
  harness->PostInterruption(kInterruptionTypeEnded, kInterruptionOptionShouldResume);
  ASSERT_TRUE(harness->playback.WaitForEvents(2));
  const std::shared_ptr<BackendLog> log = harness->log;
  harness.reset();
  EXPECT_TRUE(log->Calls().empty());
}

TEST(AudioSessionAttachmentTest, AnInterruptionPausesAndAShouldResumeEndResumes) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  ASSERT_TRUE(harness.playback.WaitForEvents(1));
  harness.PostInterruption(kInterruptionTypeEnded, kInterruptionOptionShouldResume);
  ASSERT_TRUE(harness.playback.WaitForEvents(2));
  EXPECT_EQ(harness.playback.Events(), (std::vector<std::string>{"pause", "play"}));
}

TEST(AudioSessionAttachmentTest, AnInterruptionEndWithoutTheOptionStaysPaused) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.PostInterruption(kInterruptionTypeEnded, 0);
  harness.attachment.reset();
  EXPECT_EQ(harness.playback.Events(), (std::vector<std::string>{"pause"}));
}

TEST(AudioSessionAttachmentTest, LosingTheOldRouteDevicePauses) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.PostRouteChange(2);
  ASSERT_TRUE(harness.playback.WaitForEvents(1));
  EXPECT_EQ(harness.playback.Events(), (std::vector<std::string>{"pause"}));
}

TEST(AudioSessionAttachmentTest, ALivePolicyChangeStopsTheRouteLossPause) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.attachment->SetPolicy(true, false);
  harness.PostRouteChange(2);
  harness.attachment.reset();
  EXPECT_TRUE(harness.playback.Events().empty());
}

TEST(AudioSessionAttachmentTest, ALivePolicyChangeStopsTheResumeAfterAnInterruption) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.attachment->SetPolicy(false, true);
  harness.PostInterruption(kInterruptionTypeEnded, kInterruptionOptionShouldResume);
  harness.attachment.reset();
  EXPECT_EQ(harness.playback.Events(), (std::vector<std::string>{"pause"}));
}

TEST(AudioSessionAttachmentTest, ANotificationAfterReleaseIsIgnored) {
  Harness harness;
  ASSERT_TRUE(harness.status.ok());
  harness.attachment.reset();
  harness.PostInterruption(kInterruptionTypeBegan, 0);
  harness.PostRouteChange(2);
  EXPECT_TRUE(harness.playback.Events().empty());
}

TEST(AudioSessionAttachmentTest, AFailedActivationIsReported) {
  auto log = std::make_shared<BackendLog>();
  log->activation_status = absl::UnavailableError("another app holds the session");
  SpyPlayback playback;
  NSNotificationCenter* const center = [[NSNotificationCenter alloc] init];
  const auto created = CreateAudioSessionAttachment(
      AudioSessionConfig{}, playback,
      AudioSessionAttachmentOptions{.backend = std::make_unique<SpyBackend>(log),
                                    .notification_center = (__bridge void*)center});
  EXPECT_EQ(created.status().code(), absl::StatusCode::kUnavailable);
}

TEST(AudioSessionAttachmentTest, ABackendIsRequired) {
  SpyPlayback playback;
  const auto created = CreateAudioSessionAttachment(
      AudioSessionConfig{}, playback,
      AudioSessionAttachmentOptions{.backend = nullptr, .notification_center = nullptr});
  EXPECT_EQ(created.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(AudioSessionAttachmentTest, TheSystemSessionAttachesAndReleases) {
  SpyPlayback playback;
  auto created = CreateSystemAudioSession(
      AudioSessionConfig{.manage = false,
                         .category = AudioSessionCategory::kPlayback,
                         .mode = AudioSessionMode::kMoviePlayback,
                         .route_sharing_policy = RouteSharingPolicy::kLongFormVideo,
                         .resume_after_interruption = true,
                         .pause_on_route_loss = true},
      playback);
  ASSERT_TRUE(created.ok()) << created.status();
  (*created)->SetPolicy(false, false);
  created->reset();
}

}
}
