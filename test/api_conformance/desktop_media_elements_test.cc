#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "element_harness.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/desktop_port.h"
#include "task_queue.h"
#include "umbra/player/events.h"
#include "umbra/player/media_error.h"
#include "umbra/player/media_state.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/source/file_url.h"

namespace umbra::player::conformance {
namespace {

using ::testing::ElementsAre;

class DesktopMediaElements : public ::testing::Test {
 protected:
  void SetUp() override {
    PlayerOptions options;
    options.headless = true;
    options.post_task = [this](std::function<void()> task,
                               std::chrono::microseconds delay) {
      queue_.Post(std::move(task), delay);
    };
    options.runs_on_sequence = [this] {
      return queue_.RunsOnCurrentSequence();
    };
    player_ = Player::Create(std::move(options));
    ASSERT_NE(player_, nullptr);
    const auto port = internal::PlayerAccess::GetPort(*player_);
    ASSERT_NE(port, nullptr);
    const auto clock = penumbra::desktop::SetMonotonicClockForTesting(
        *port, [this] { return clock_us_.load(); });
    ASSERT_TRUE(clock.ok()) << clock;
    log_ = std::make_unique<EventLog>(*player_);
  }

  template <typename Predicate>
  bool PumpUntil(Predicate done) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(15);
    do {
      queue_.RunReady();
      player_->DispatchEvents();
      if (done()) {
        return true;
      }
      queue_.Wait();
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
  }

  void LoadClip() {
    const auto url = source::FileUrlFromPath(LUX_PROGRESSIVE_FIXTURE_DIR
                                             "/video_120fps.mp4");
    ASSERT_TRUE(url.ok()) << url.status();
    player_->set_src(*url);
    ASSERT_TRUE(PumpUntil([this] {
      return player_->ready_state() >= ReadyState::kHaveFutureData;
    }));
  }

  std::atomic<std::int64_t> clock_us_{1'000'000};
  lux::cli::TaskQueue queue_;
  std::optional<PlayResultCode> play_result_;
  std::unique_ptr<Player> player_;
  std::unique_ptr<EventLog> log_;
};

TEST_F(DesktopMediaElements, LoadReportsDurationAndReadyStates) {
  EXPECT_EQ(player_->ready_state(), ReadyState::kHaveNothing);
  ASSERT_NO_FATAL_FAILURE(LoadClip());
  EXPECT_DOUBLE_EQ(player_->duration(), 2.0);

  const auto events = log_->Take();
  std::vector<std::string> load_events;
  for (const auto& event : events) {
    if (event.name == "loadedmetadata") {
      EXPECT_EQ(event.state.ready_state, ReadyState::kHaveMetadata);
      EXPECT_DOUBLE_EQ(event.state.duration, 2.0);
      load_events.push_back(event.name);
    } else if (event.name == "loadeddata" || event.name == "canplay") {
      EXPECT_GE(event.state.ready_state, ReadyState::kHaveCurrentData);
      load_events.push_back(event.name);
    }
  }
  EXPECT_THAT(load_events,
              ElementsAre("loadedmetadata", "loadeddata", "canplay"));
}

TEST_F(DesktopMediaElements, PlayAdvancesTimeAndPauseHoldsIt) {
  ASSERT_NO_FATAL_FAILURE(LoadClip());
  EXPECT_TRUE(player_->paused());
  const double initial_time = player_->current_time();
  player_->Play([this](PlayResult result) { play_result_ = result.code; });
  ASSERT_TRUE(PumpUntil([this] { return play_result_.has_value(); }));
  ASSERT_EQ(*play_result_, PlayResultCode::kOk);
  clock_us_ += 250'000;
  ASSERT_TRUE(
      PumpUntil([&] { return player_->current_time() >= initial_time + 0.2; }));
  EXPECT_FALSE(player_->paused());
  EXPECT_FALSE(player_->ended());

  player_->Pause();
  player_->DispatchEvents();
  ASSERT_TRUE(player_->paused());
  const double paused_time = player_->current_time();
  const auto events = log_->Take();
  std::vector<std::string> playback_events;
  for (const auto& event : events) {
    if (event.name == "play" || event.name == "playing" ||
        event.name == "pause") {
      playback_events.push_back(event.name);
    }
  }
  EXPECT_THAT(playback_events, ElementsAre("play", "playing", "pause"));
  clock_us_ += 500'000;
  queue_.RunReady();
  EXPECT_DOUBLE_EQ(player_->current_time(), paused_time);
}

TEST_F(DesktopMediaElements, PausedSeekUpdatesTimeBeforeSeeked) {
  ASSERT_NO_FATAL_FAILURE(LoadClip());
  static_cast<void>(log_->Take());
  constexpr double kTarget = 1.0;
  ASSERT_TRUE(player_->set_current_time(kTarget));
  EXPECT_TRUE(player_->seeking());
  ASSERT_TRUE(PumpUntil([this] { return !player_->seeking(); }));
  EXPECT_TRUE(player_->paused());
  EXPECT_NEAR(player_->current_time(), kTarget, 0.05);

  std::vector<std::string> seek_events;
  for (const auto& event : log_->Take()) {
    if (event.name == "seeking" || event.name == "timeupdate" ||
        event.name == "seeked") {
      seek_events.push_back(event.name);
      if (event.name == "seeked") {
        EXPECT_FALSE(event.state.seeking);
        EXPECT_NEAR(event.state.current_time, kTarget, 0.05);
      }
    }
  }
  EXPECT_THAT(seek_events, ElementsAre("seeking", "timeupdate", "seeked"));
}

TEST_F(DesktopMediaElements, MissingLocalFileReportsPublicMediaError) {
  std::optional<MediaError> reported;
  const auto listener = player_->AddEventListener<ErrorEvent>(
      [&reported](const ErrorEvent& event) { reported = event.error; });
  const auto url = source::FileUrlFromPath(LUX_PROGRESSIVE_FIXTURE_DIR
                                           "/missing-desktop-conformance.mp4");
  ASSERT_TRUE(url.ok()) << url.status();
  player_->set_src(*url);
  ASSERT_TRUE(PumpUntil([&reported] { return reported.has_value(); }));
  const auto error = player_->error();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code(), MediaErrorCode::kSrcNotSupported);
  EXPECT_EQ(reported->code(), error->code());
  EXPECT_FALSE(error->message().empty());
  EXPECT_EQ(player_->ready_state(), ReadyState::kHaveNothing);
}

}
}
