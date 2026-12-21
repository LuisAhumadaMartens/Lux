#include "penumbra/apple/now_playing_controller.h"

#include <cstddef>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::apple {
namespace {

class SpyBackend final : public NowPlayingBackend {
 public:
  void Publish(const NowPlayingInfo& info) override {
    published.push_back(info);
  }
  void Clear() override { ++clears; }
  void SetCommandAvailability(
      const RemoteCommandAvailability& availability) override {
    availabilities.push_back(availability);
  }
  void SetCommandSink(RemoteCommandSink* next) override {
    sink = next;
    ++sink_changes;
  }

  [[nodiscard]] const RemoteCommandAvailability& Latest() const {
    return availabilities.back();
  }

  std::vector<NowPlayingInfo> published;
  std::vector<RemoteCommandAvailability> availabilities;
  RemoteCommandSink* sink = nullptr;
  int clears = 0;
  int sink_changes = 0;
};

class FakeTransport final : public TransportControl {
 public:
  void Play() override { calls.emplace_back("play"); }
  void Pause() override { calls.emplace_back("pause"); }
  void SeekTo(double position) override {
    calls.emplace_back("seek");
    last_seek = position;
  }
  [[nodiscard]] double CurrentTimeSeconds() const override { return now; }

  std::vector<std::string> calls;
  double last_seek = -1.0;
  double now = 0.0;
};

NowPlayingState Vod(double elapsed, double wall, bool playing = true) {
  NowPlayingState state;
  state.elapsed_seconds = elapsed;
  state.duration_seconds = 600.0;
  state.wall_seconds = wall;
  state.playing = playing;
  return state;
}

struct Fixture {
  explicit Fixture(NowPlayingConfig config = {})
      : controller(config, backend, transport) {}

  SpyBackend backend;
  FakeTransport transport;
  NowPlayingController controller;
};

TEST(NowPlayingControllerTest,
     RegistersAsTheSinkAndStartsWithCommandsDisabled) {
  const Fixture fixture;
  EXPECT_EQ(fixture.backend.sink, &fixture.controller);
  ASSERT_EQ(fixture.backend.availabilities.size(), 1U);
  EXPECT_EQ(fixture.backend.Latest(), RemoteCommandAvailability());
}

TEST(NowPlayingControllerTest, PublishesMetadataDurationAndRate) {
  Fixture fixture;
  fixture.controller.SetMetadata(
      {.title = "Title", .artist = "Artist", .album = "Album"});
  fixture.controller.Update(Vod(12.5, 100.0));
  ASSERT_EQ(fixture.backend.published.size(), 1U);
  const NowPlayingInfo& info = fixture.backend.published[0];
  EXPECT_EQ(info.metadata.title, "Title");
  EXPECT_EQ(info.metadata.artist, "Artist");
  EXPECT_EQ(info.metadata.album, "Album");
  EXPECT_DOUBLE_EQ(info.elapsed_seconds, 12.5);
  EXPECT_DOUBLE_EQ(info.duration_seconds, 600.0);
  EXPECT_TRUE(info.has_duration);
  EXPECT_DOUBLE_EQ(info.playback_rate, 1.0);
  EXPECT_FALSE(info.live);
}

TEST(NowPlayingControllerTest, PausedPlaybackPublishesRateZero) {
  Fixture fixture;
  fixture.controller.Update(Vod(5.0, 1.0, false));
  EXPECT_DOUBLE_EQ(fixture.backend.published.back().playback_rate, 0.0);
}

TEST(NowPlayingControllerTest, RatePassesThroughWhilePlaying) {
  Fixture fixture;
  NowPlayingState state = Vod(5.0, 1.0);
  state.playback_rate = 1.5;
  fixture.controller.Update(state);
  EXPECT_DOUBLE_EQ(fixture.backend.published.back().playback_rate, 1.5);
}

TEST(NowPlayingControllerTest, SmoothPlaybackDoesNotRepublishEachTick) {
  Fixture fixture;
  fixture.controller.Update(Vod(10.0, 100.0));
  for (int i = 1; i <= 20; ++i) {
    fixture.controller.Update(Vod(10.0 + (0.25 * i), 100.0 + (0.25 * i)));
  }
  EXPECT_EQ(fixture.backend.published.size(), 1U);
}

TEST(NowPlayingControllerTest, SeekJumpRepublishes) {
  Fixture fixture;
  fixture.controller.Update(Vod(10.0, 100.0));
  fixture.controller.Update(Vod(300.0, 100.25));
  ASSERT_EQ(fixture.backend.published.size(), 2U);
  EXPECT_DOUBLE_EQ(fixture.backend.published[1].elapsed_seconds, 300.0);
}

TEST(NowPlayingControllerTest,
     CorrectsDriftBeyondTheDefaultTimeUpdateInterval) {
  Fixture fixture;
  fixture.controller.Update(Vod(10.0, 100.0));
  fixture.controller.Update(Vod(10.0, 100.25));
  ASSERT_EQ(fixture.backend.published.size(), 1U);

  fixture.controller.Update(Vod(10.125, 100.5));
  ASSERT_EQ(fixture.backend.published.size(), 2U);
  EXPECT_DOUBLE_EQ(fixture.backend.published.back().elapsed_seconds, 10.125);

  fixture.controller.Update(Vod(10.375, 100.75));
  EXPECT_EQ(fixture.backend.published.size(), 2U);
}

TEST(NowPlayingControllerTest, ShorterTimeUpdateIntervalCorrectsDriftSooner) {
  Fixture fixture({.enabled = true,
                   .skip_interval_seconds = 10.0,
                   .position_tolerance_seconds = 0.125});
  fixture.controller.Update(Vod(10.0, 100.0));
  fixture.controller.Update(Vod(10.0, 100.125));
  ASSERT_EQ(fixture.backend.published.size(), 1U);

  fixture.controller.Update(Vod(10.0625, 100.25));
  ASSERT_EQ(fixture.backend.published.size(), 2U);
  EXPECT_DOUBLE_EQ(fixture.backend.published.back().elapsed_seconds, 10.0625);
}

TEST(NowPlayingControllerTest, PlayStateChangeRepublishes) {
  Fixture fixture;
  fixture.controller.Update(Vod(10.0, 100.0));
  fixture.controller.Update(Vod(10.0, 100.0, false));
  fixture.controller.Update(Vod(10.0, 105.0, false));
  ASSERT_EQ(fixture.backend.published.size(), 2U);
  EXPECT_DOUBLE_EQ(fixture.backend.published[1].playback_rate, 0.0);
}

TEST(NowPlayingControllerTest, MetadataChangeRepublishes) {
  Fixture fixture;
  fixture.controller.Update(Vod(10.0, 100.0));
  fixture.controller.SetMetadata({.title = "Next", .artist = "", .album = ""});
  ASSERT_EQ(fixture.backend.published.size(), 2U);
  EXPECT_EQ(fixture.backend.published[1].metadata.title, "Next");
}

TEST(NowPlayingControllerTest, MetadataBeforeAnyStateIsHeldBack) {
  Fixture fixture;
  fixture.controller.SetMetadata({.title = "Early", .artist = "", .album = ""});
  EXPECT_TRUE(fixture.backend.published.empty());
  fixture.controller.Update(Vod(0.0, 0.0));
  ASSERT_EQ(fixture.backend.published.size(), 1U);
  EXPECT_EQ(fixture.backend.published[0].metadata.title, "Early");
}

TEST(NowPlayingControllerTest, LiveStreamHasNoDurationAndIsFlagged) {
  Fixture fixture;
  NowPlayingState state = Vod(40.0, 1.0);
  state.live = true;
  fixture.controller.Update(state);
  const NowPlayingInfo& info = fixture.backend.published.back();
  EXPECT_TRUE(info.live);
  EXPECT_FALSE(info.has_duration);
  EXPECT_DOUBLE_EQ(info.duration_seconds, 0.0);
  EXPECT_FALSE(fixture.backend.Latest().change_position);
}

TEST(NowPlayingControllerTest, UnknownDurationIsNotPublished) {
  Fixture fixture;
  NowPlayingState state = Vod(1.0, 1.0);
  state.duration_seconds = 0.0;
  fixture.controller.Update(state);
  EXPECT_FALSE(fixture.backend.published.back().has_duration);
}

TEST(NowPlayingControllerTest,
     CommandsEnableWithAnItemAndCarryTheSkipInterval) {
  NowPlayingConfig config;
  config.skip_interval_seconds = 15.0;
  Fixture fixture(config);
  fixture.controller.Update(Vod(1.0, 1.0));
  const RemoteCommandAvailability& availability = fixture.backend.Latest();
  EXPECT_TRUE(availability.play);
  EXPECT_TRUE(availability.pause);
  EXPECT_TRUE(availability.toggle_play_pause);
  EXPECT_TRUE(availability.skip_forward);
  EXPECT_TRUE(availability.skip_backward);
  EXPECT_TRUE(availability.change_position);
  EXPECT_DOUBLE_EQ(availability.skip_interval_seconds, 15.0);
}

TEST(NowPlayingControllerTest, NonSkippableAdDisablesEverySeekCommand) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  NowPlayingState locked = Vod(2.0, 2.0);
  locked.seek_locked = true;
  fixture.controller.Update(locked);
  const RemoteCommandAvailability& availability = fixture.backend.Latest();
  EXPECT_TRUE(availability.play);
  EXPECT_TRUE(availability.pause);
  EXPECT_FALSE(availability.skip_forward);
  EXPECT_FALSE(availability.skip_backward);
  EXPECT_FALSE(availability.change_position);
  fixture.controller.Update(Vod(3.0, 3.0));
  EXPECT_TRUE(fixture.backend.Latest().skip_forward);
}

TEST(NowPlayingControllerTest, AvailabilityIsOnlyPushedWhenItChanges) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  const size_t count = fixture.backend.availabilities.size();
  fixture.controller.Update(Vod(2.0, 2.0));
  fixture.controller.Update(Vod(3.0, 3.0));
  EXPECT_EQ(fixture.backend.availabilities.size(), count);
}

TEST(NowPlayingControllerTest, RemoteSeekIsRejectedWhileLocked) {
  Fixture fixture;
  NowPlayingState locked = Vod(2.0, 2.0);
  locked.seek_locked = true;
  fixture.controller.Update(locked);
  EXPECT_EQ(fixture.controller.OnSkip(10.0),
            RemoteCommandResult::kCommandFailed);
  EXPECT_EQ(fixture.controller.OnChangePosition(50.0),
            RemoteCommandResult::kCommandFailed);
  EXPECT_TRUE(fixture.transport.calls.empty());
}

TEST(NowPlayingControllerTest, PlayPauseAndToggleReachTheTransport) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0, true));
  EXPECT_EQ(fixture.controller.OnPause(), RemoteCommandResult::kSuccess);
  EXPECT_EQ(fixture.controller.OnPlay(), RemoteCommandResult::kSuccess);
  EXPECT_EQ(fixture.controller.OnTogglePlayPause(),
            RemoteCommandResult::kSuccess);
  fixture.controller.Update(Vod(1.0, 1.0, false));
  EXPECT_EQ(fixture.controller.OnTogglePlayPause(),
            RemoteCommandResult::kSuccess);
  EXPECT_EQ(fixture.transport.calls,
            (std::vector<std::string>{"pause", "play", "pause", "play"}));
}

TEST(NowPlayingControllerTest, SkipUsesTheLiveEngineTimeAndClamps) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  fixture.transport.now = 100.0;
  EXPECT_EQ(fixture.controller.OnSkip(15.0), RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 115.0);
  EXPECT_EQ(fixture.controller.OnSkip(-500.0), RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 0.0);
  fixture.transport.now = 595.0;
  EXPECT_EQ(fixture.controller.OnSkip(30.0), RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 600.0);
}

TEST(NowPlayingControllerTest, ChangePositionClampsToTheDuration) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  EXPECT_EQ(fixture.controller.OnChangePosition(200.0),
            RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 200.0);
  EXPECT_EQ(fixture.controller.OnChangePosition(9999.0),
            RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 600.0);
  EXPECT_EQ(fixture.controller.OnChangePosition(-3.0),
            RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 0.0);
}

TEST(NowPlayingControllerTest, NonFiniteTargetsAreRefused) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  EXPECT_EQ(fixture.controller.OnSkip(1.0 / 0.0),
            RemoteCommandResult::kCommandFailed);
  EXPECT_EQ(fixture.controller.OnChangePosition(0.0 / 0.0),
            RemoteCommandResult::kCommandFailed);
  EXPECT_TRUE(fixture.transport.calls.empty());
}

TEST(NowPlayingControllerTest, LiveWithoutDvrRefusesRemoteSeeks) {
  Fixture fixture;
  NowPlayingState state = Vod(40.0, 1.0);
  state.live = true;
  state.seekable = false;
  fixture.controller.Update(state);
  EXPECT_FALSE(fixture.backend.Latest().skip_forward);
  EXPECT_EQ(fixture.controller.OnSkip(10.0),
            RemoteCommandResult::kCommandFailed);
}

TEST(NowPlayingControllerTest, LiveWithDvrAllowsSkipButNotAbsolutePosition) {
  Fixture fixture;
  NowPlayingState state = Vod(40.0, 1.0);
  state.live = true;
  fixture.controller.Update(state);
  EXPECT_TRUE(fixture.backend.Latest().skip_backward);
  EXPECT_FALSE(fixture.backend.Latest().change_position);
  fixture.transport.now = 40.0;
  EXPECT_EQ(fixture.controller.OnSkip(-10.0), RemoteCommandResult::kSuccess);
  EXPECT_DOUBLE_EQ(fixture.transport.last_seek, 30.0);
}

TEST(NowPlayingControllerTest, CommandsWithoutAnItemHaveNoActionableItem) {
  Fixture fixture;
  EXPECT_EQ(fixture.controller.OnPlay(),
            RemoteCommandResult::kNoActionableItem);
  EXPECT_EQ(fixture.controller.OnPause(),
            RemoteCommandResult::kNoActionableItem);
  EXPECT_EQ(fixture.controller.OnTogglePlayPause(),
            RemoteCommandResult::kNoActionableItem);
  EXPECT_EQ(fixture.controller.OnSkip(5.0),
            RemoteCommandResult::kNoActionableItem);
  EXPECT_EQ(fixture.controller.OnChangePosition(5.0),
            RemoteCommandResult::kNoActionableItem);
}

TEST(NowPlayingControllerTest, ClearRemovesTheItemAndDisablesCommands) {
  Fixture fixture;
  fixture.controller.Update(Vod(1.0, 1.0));
  fixture.controller.Clear();
  EXPECT_EQ(fixture.backend.clears, 1);
  EXPECT_EQ(fixture.backend.Latest(), RemoteCommandAvailability());
  EXPECT_EQ(fixture.controller.OnPlay(),
            RemoteCommandResult::kNoActionableItem);
  fixture.controller.Update(Vod(1.0, 1.0));
  EXPECT_EQ(fixture.backend.published.size(), 2U);
}

TEST(NowPlayingControllerTest, ClearWithoutAPublishedItemSkipsTheBackend) {
  Fixture fixture;
  fixture.controller.Clear();
  EXPECT_EQ(fixture.backend.clears, 0);
}

TEST(NowPlayingControllerTest, DisabledControllerTouchesNothing) {
  NowPlayingConfig config;
  config.enabled = false;
  Fixture fixture(config);
  fixture.controller.SetMetadata({.title = "Title", .artist = "", .album = ""});
  fixture.controller.Update(Vod(1.0, 1.0));
  fixture.controller.Clear();
  EXPECT_EQ(fixture.backend.sink_changes, 0);
  EXPECT_TRUE(fixture.backend.published.empty());
  EXPECT_TRUE(fixture.backend.availabilities.empty());
  EXPECT_EQ(fixture.controller.OnPlay(),
            RemoteCommandResult::kNoActionableItem);
}

TEST(NowPlayingControllerTest, DestructionDetachesTheSinkAndClearsTheItem) {
  SpyBackend backend;
  FakeTransport transport;
  {
    NowPlayingController controller({}, backend, transport);
    controller.Update(Vod(1.0, 1.0));
    EXPECT_EQ(backend.sink, &controller);
  }
  EXPECT_EQ(backend.sink, nullptr);
  EXPECT_EQ(backend.clears, 1);
  EXPECT_EQ(backend.Latest(), RemoteCommandAvailability());
}

}  // namespace
}  // namespace penumbra::apple
