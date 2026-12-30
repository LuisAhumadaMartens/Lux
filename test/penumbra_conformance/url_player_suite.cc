#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"
#include "penumbra_conformance/conformance.h"
#include "penumbra_conformance/port_harness.h"

namespace penumbra::conformance {
namespace {

constexpr absl::Duration kLoadLimit = absl::Seconds(30);

std::optional<size_t> FirstState(const std::vector<PlayerEvent>& events,
                                 PlayerState wanted, SeekTicket ticket,
                                 size_t from = 0) {
  for (size_t i = from; i < events.size(); ++i) {
    const auto* state = std::get_if<StateChanged>(&events[i].detail);
    if (state != nullptr && state->state == wanted &&
        events[i].ticket == ticket) {
      return i;
    }
  }
  return std::nullopt;
}

size_t CountState(const std::vector<PlayerEvent>& events, PlayerState wanted,
                  SeekTicket ticket) {
  size_t count = 0;
  for (const auto& event : events) {
    const auto* state = std::get_if<StateChanged>(&event.detail);
    if (state != nullptr && state->state == wanted && event.ticket == ticket) {
      ++count;
    }
  }
  return count;
}

std::optional<PortError> LastError(const std::vector<PlayerEvent>& events) {
  std::optional<PortError> result;
  for (const auto& event : events) {
    if (const auto* error = std::get_if<PortError>(&event.detail)) {
      result = *error;
    }
  }
  return result;
}

auto Reached(PlayerState state, SeekTicket ticket) {
  return [state, ticket](const std::vector<PlayerEvent>& events) {
    return FirstState(events, state, ticket).has_value();
  };
}

size_t Selected(const std::vector<UrlTrack>& tracks) {
  size_t count = 0;
  for (const auto& track : tracks) {
    count += track.selected ? 1 : 0;
  }
  return count;
}

}

TEST_P(UrlPlayerConformance, CapabilitiesAreSelfConsistent) {
  absl::StatusOr<UrlPlayerCapabilities> capabilities =
      absl::UnknownError("not queried");
  Run([&] { capabilities = Harness().UnderTest().GetUrlPlayerCapabilities(); });
  ASSERT_TRUE(capabilities.ok()) << capabilities.status();
  if (!capabilities->supported) {
    EXPECT_EQ(*capabilities, UrlPlayerCapabilities{});
    EXPECT_FALSE(Has(Capability::kUrlPlayerFixture));
    return;
  }
  EXPECT_TRUE(Has(Capability::kUrlPlayerFixture));
  EXPECT_TRUE(capabilities->protocols.hls);
  EXPECT_GE(capabilities->max_players, 1U);
  EXPECT_GT(capabilities->minimum_rate, 0.0);
  EXPECT_LE(capabilities->minimum_rate, 1.0);
  EXPECT_GE(capabilities->maximum_rate, 1.0);
  EXPECT_TRUE(std::isfinite(capabilities->maximum_rate));
  absl::StatusOr<UrlPlayerCapabilities> again =
      absl::UnknownError("not queried");
  Run([&] { again = Harness().UnderTest().GetUrlPlayerCapabilities(); });
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(*again, *capabilities);
}

TEST_P(UrlPlayerConformance, APortWithoutAUrlPlayerAnswersUnimplemented) {
  if (Has(Capability::kUrlPlayerFixture)) {
    GTEST_SKIP() << "port declares "
                 << CapabilityName(Capability::kUrlPlayerFixture);
  }
  auto receiver = std::make_shared<RecordingReceiver>(Control());
  const std::weak_ptr<RecordingReceiver> weak = receiver;
  const absl::Status status =
      TryCreateUrl({.api_version = kApiVersion,
                    .initial_ticket = 1,
                    .url = "https://conformance.invalid/master.m3u8",
                    .start_position = MediaTime::Unknown(),
                    .video_ceiling = std::nullopt,
                    .display = {},
                    .allow_external_playback = false,
                    .preserves_pitch = true,
                    .playback_rate = 0.0},
                   std::move(receiver));
  EXPECT_EQ(status.code(), absl::StatusCode::kUnimplemented);
  EXPECT_TRUE(weak.expired());
}

TEST_P(UrlPlayerConformance, CreationValidatesItsConfiguration) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig valid;
  valid.url = fixture->url;
  valid.playback_rate = 0.0;
  std::vector<UrlPlayerConfig> invalid(4, valid);
  invalid[0].api_version = kApiVersion + 1;
  invalid[1].initial_ticket = 0;
  invalid[2].url.clear();
  invalid[3].playback_rate = -1.0;
  for (const auto& config : invalid) {
    auto receiver = std::make_shared<RecordingReceiver>(Control());
    const std::weak_ptr<RecordingReceiver> weak = receiver;
    EXPECT_EQ(TryCreateUrl(config, std::move(receiver)).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_TRUE(weak.expired());
  }
  EXPECT_EQ(TryCreateUrl(valid, nullptr).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST_P(UrlPlayerConformance, CreationFailsAtTheInstanceLimit) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  absl::StatusOr<UrlPlayerCapabilities> capabilities =
      absl::UnknownError("not queried");
  Run([&] { capabilities = Harness().UnderTest().GetUrlPlayerCapabilities(); });
  ASSERT_TRUE(capabilities.ok());
  if (capabilities->max_players > 4) {
    GTEST_SKIP() << "URL player limit is too large to exhaust";
  }
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  std::vector<std::unique_ptr<UrlPlayer>> players;
  std::vector<std::shared_ptr<RecordingReceiver>> receivers;
  absl::Status last;
  Run([&] {
    for (size_t i = 0; i <= capabilities->max_players; ++i) {
      receivers.push_back(std::make_shared<RecordingReceiver>(Control()));
      auto result =
          Harness().UnderTest().CreateUrlPlayer(config, receivers.back());
      if (!result.ok()) {
        last = result.status();
        break;
      }
      players.push_back(std::move(*result));
    }
    for (auto& player : players) {
      EXPECT_TRUE(player->Stop().ok());
    }
  });
  EXPECT_EQ(players.size(), capabilities->max_players);
  EXPECT_EQ(last.code(), absl::StatusCode::kResourceExhausted);
  Run([&] { players.clear(); });
}

TEST_P(UrlPlayerConformance, TheDescriptionPrecedesReadiness) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const auto events = Receiver().Events();
  const auto ready = FirstState(events, PlayerState::kReady, 1);
  ASSERT_TRUE(ready.has_value());
  bool described = false;
  for (size_t i = 0; i < events.size(); ++i) {
    EXPECT_FALSE(std::holds_alternative<NeedsData>(events[i].detail));
    EXPECT_FALSE(std::holds_alternative<PortError>(events[i].detail));
    if (const auto* state = std::get_if<StateChanged>(&events[i].detail)) {
      EXPECT_FALSE(state->track_id.has_value());
      EXPECT_NE(state->state, PlayerState::kPresenting);
    }
    described =
        described ||
        (i < *ready && std::holds_alternative<MediaChanged>(events[i].detail));
  }
  EXPECT_TRUE(described);
  const auto description = UrlDescription();
  ASSERT_TRUE(description.has_value());
  ASSERT_TRUE(description->timeline.seekable.has_value());
  EXPECT_LE(description->timeline.seekable->start,
            description->timeline.seekable->end);
  if (fixture->duration.is_finite()) {
    EXPECT_FALSE(description->live);
    EXPECT_EQ(description->timeline.duration, fixture->duration);
  }
  for (size_t i = 0; i < description->buffered.size(); ++i) {
    EXPECT_LT(description->buffered[i].start, description->buffered[i].end);
    if (i > 0) {
      EXPECT_LT(description->buffered[i - 1].end,
                description->buffered[i].start);
    }
  }
  EXPECT_LE(Selected(description->audio_tracks), 1U);
  EXPECT_LE(Selected(description->text_tracks), 1U);
  EXPECT_FALSE(description->external_playback_active);
  const auto snapshot = UrlSnapshot();
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_TRUE(snapshot->media_time.is_finite());
}

TEST_P(UrlPlayerConformance, ReadyHoldsTheClockAndARateStartsIt) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const auto held = UrlSnapshot();
  ASSERT_TRUE(held.has_value());
  EXPECT_FALSE(
      ElapseUrl(absl::Milliseconds(500), Reached(PlayerState::kPresenting, 1)));
  const auto still = UrlSnapshot();
  ASSERT_TRUE(still.has_value());
  EXPECT_EQ(still->media_time, held->media_time);

  Run([this] { EXPECT_TRUE(CurrentUrlPlayer().SetPlaybackRate(1.0).ok()); });
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 1)));
  MediaTime previous = still->media_time;
  for (int i = 0; i < 5; ++i) {
    Run([this] {
      EXPECT_TRUE(
          Harness()
              .AdvanceUrlPlayback(CurrentUrlPlayer(), absl::Milliseconds(100))
              .ok());
    });
    const auto now = UrlSnapshot();
    ASSERT_TRUE(now.has_value());
    EXPECT_GE(now->media_time, previous);
    previous = now->media_time;
  }
  EXPECT_GT(previous, still->media_time);

  const size_t ready_before =
      CountState(Receiver().Events(), PlayerState::kReady, 1);
  Run([this] { EXPECT_TRUE(CurrentUrlPlayer().SetPlaybackRate(0.0).ok()); });
  ASSERT_TRUE(
      ElapseUrl(kLoadLimit, [&](const std::vector<PlayerEvent>& events) {
        return CountState(events, PlayerState::kReady, 1) > ready_before;
      }));
  const auto paused = UrlSnapshot();
  ASSERT_TRUE(paused.has_value());
  Run([this] {
    EXPECT_TRUE(
        Harness()
            .AdvanceUrlPlayback(CurrentUrlPlayer(), absl::Milliseconds(300))
            .ok());
  });
  const auto after = UrlSnapshot();
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(after->media_time, paused->media_time);
}

TEST_P(UrlPlayerConformance, AnInitialRatePresentsAfterReady) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 1.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 1)));
  const auto events = Receiver().Events();
  const auto ready = FirstState(events, PlayerState::kReady, 1);
  const auto presenting = FirstState(events, PlayerState::kPresenting, 1);
  ASSERT_TRUE(ready.has_value());
  ASSERT_TRUE(presenting.has_value());
  EXPECT_LT(*ready, *presenting);
}

TEST_P(UrlPlayerConformance, AStartPositionIsWhereTheClockStarts) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  if (!fixture->duration.is_finite()) {
    GTEST_SKIP() << "fixture has no finite duration";
  }
  const MediaTime start =
      MediaTime::FromMicroseconds(fixture->duration.InMicroseconds() / 2);
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.start_position = start;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const auto snapshot = UrlSnapshot();
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_GE(snapshot->media_time, start - fixture->position_tolerance);
  EXPECT_LE(snapshot->media_time, start + fixture->position_tolerance);
}

TEST_P(UrlPlayerConformance, SeekRequiresAStrictlyIncreasingTicket) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.initial_ticket = 5;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 5)));
  Run([this] {
    EXPECT_EQ(CurrentUrlPlayer().Seek(5, MediaTime::Zero()).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(CurrentUrlPlayer().Seek(4, MediaTime::Zero()).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(CurrentUrlPlayer().FastSeek(5, MediaTime::Zero()).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(CurrentUrlPlayer().Seek(6, MediaTime::Unknown()).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(CurrentUrlPlayer().Seek(6, MediaTime::Infinite()).code(),
              absl::StatusCode::kInvalidArgument);
  });
  EXPECT_TRUE(SeekUrl(6, MediaTime::Zero()).ok());
}

TEST_P(UrlPlayerConformance, SeekMovesTheClockAndPrerollsUnderTheNewTicket) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  if (!fixture->duration.is_finite()) {
    GTEST_SKIP() << "fixture has no finite duration";
  }
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 1.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 1)));
  const MediaTime target =
      MediaTime::FromMicroseconds(fixture->duration.InMicroseconds() / 2);
  const size_t before = Receiver().Events().size();
  ASSERT_TRUE(SeekUrl(2, target).ok());
  absl::StatusOr<PlaybackSnapshot> at_once = absl::UnknownError("not read");
  Run([&] { at_once = CurrentUrlPlayer().GetSnapshot(); });
  ASSERT_TRUE(at_once.ok());
  EXPECT_GE(at_once->media_time, target - fixture->position_tolerance);
  EXPECT_LE(at_once->media_time, target + fixture->position_tolerance);
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 2)));
  const auto events = Receiver().Events();
  const auto ready = FirstState(events, PlayerState::kReady, 2);
  const auto presenting = FirstState(events, PlayerState::kPresenting, 2);
  ASSERT_TRUE(ready.has_value());
  ASSERT_TRUE(presenting.has_value());
  EXPECT_LT(*ready, *presenting);
  for (size_t i = before; i < events.size(); ++i) {
    EXPECT_EQ(events[i].ticket, 2U);
  }
  const auto description = UrlDescription();
  ASSERT_TRUE(description.has_value());
  const auto snapshot = UrlSnapshot();
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_GE(snapshot->media_time, target - fixture->position_tolerance);
}

TEST_P(UrlPlayerConformance, AFastSeekReportsWhereItLanded) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  if (!fixture->duration.is_finite()) {
    GTEST_SKIP() << "fixture has no finite duration";
  }
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const MediaTime target =
      MediaTime::FromMicroseconds(fixture->duration.InMicroseconds() / 3);
  ASSERT_TRUE(SeekUrl(2, target, true).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 2)));
  const auto description = UrlDescription();
  const auto snapshot = UrlSnapshot();
  ASSERT_TRUE(description.has_value());
  ASSERT_TRUE(snapshot.has_value());
  ASSERT_TRUE(description->timeline.seekable.has_value());
  EXPECT_GE(snapshot->media_time, description->timeline.seekable->start);
  EXPECT_LE(snapshot->media_time, description->timeline.seekable->end);
}

TEST_P(UrlPlayerConformance, PlaybackEndsOnceAndASeekStartsAgain) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  if (!fixture->duration.is_finite()) {
    GTEST_SKIP() << "fixture has no finite duration";
  }
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.start_position = fixture->duration - TimeDelta::FromMilliseconds(500);
  config.playback_rate = 1.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kEndOfStream, 1)));
  const auto ended = UrlSnapshot();
  ASSERT_TRUE(ended.has_value());
  EXPECT_GE(ended->media_time, fixture->duration - fixture->position_tolerance -
                                   TimeDelta::FromMilliseconds(100));
  const size_t count = Receiver().Events().size();
  EXPECT_FALSE(ElapseUrl(
      absl::Milliseconds(500), [&](const std::vector<PlayerEvent>& events) {
        for (size_t i = count; i < events.size(); ++i) {
          if (std::holds_alternative<StateChanged>(events[i].detail)) {
            return true;
          }
        }
        return false;
      }));
  EXPECT_EQ(CountState(Receiver().Events(), PlayerState::kEndOfStream, 1), 1U);
  ASSERT_TRUE(SeekUrl(2, MediaTime::Zero()).ok());
  EXPECT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 2)));
}

TEST_P(UrlPlayerConformance, RateVolumeAndBoundsAreValidated) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  Run([this] {
    auto& player = CurrentUrlPlayer();
    const auto capabilities = Harness().UnderTest().GetUrlPlayerCapabilities();
    ASSERT_TRUE(capabilities.ok());
    EXPECT_EQ(player.SetPlaybackRate(-1.0).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(
        player.SetPlaybackRate(std::numeric_limits<double>::quiet_NaN()).code(),
        absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(player.SetPlaybackRate(capabilities->maximum_rate * 2).code(),
              absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SetPlaybackRate(capabilities->minimum_rate / 2).code(),
              absl::StatusCode::kUnimplemented);
    EXPECT_TRUE(player.SetPlaybackRate(capabilities->maximum_rate).ok());
    EXPECT_TRUE(player.SetPlaybackRate(0.0).ok());
    EXPECT_EQ(player.SetVolume(1.5).code(), absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(player.SetVolume(-0.1).code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_TRUE(player.SetVolume(0.5).ok());
    EXPECT_EQ(
        player
            .SetBounds({.x = 0, .y = 0, .width = -1, .height = 1, .z_order = 0})
            .code(),
        absl::StatusCode::kInvalidArgument);
    EXPECT_TRUE(
        player
            .SetBounds(
                {.x = 0, .y = 0, .width = 320, .height = 180, .z_order = 0})
            .ok());
    EXPECT_TRUE(player.SetPreservesPitch(true).ok());
  });
}

TEST_P(UrlPlayerConformance, OptionalCallsMatchTheDeclaredFeatures) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  UrlPlayerFeatures features;
  Run([&] {
    const auto capabilities = Harness().UnderTest().GetUrlPlayerCapabilities();
    ASSERT_TRUE(capabilities.ok());
    features = capabilities->features;
    auto& player = CurrentUrlPlayer();
    const std::string unknown = "conformance-no-such-track";
    EXPECT_EQ(player.SelectAudioTrack(unknown).code(),
              features.audio_selection ? absl::StatusCode::kNotFound
                                       : absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SelectTextTrack(unknown).code(),
              features.text_selection ? absl::StatusCode::kNotFound
                                      : absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SelectTextTrack("").code(),
              features.text_selection ? absl::StatusCode::kOk
                                      : absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SetVideoCeiling(std::nullopt).code(),
              features.video_ceiling ? absl::StatusCode::kOk
                                     : absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SetExternalPlaybackAllowed(false).code(),
              features.external_playback ? absl::StatusCode::kOk
                                         : absl::StatusCode::kUnimplemented);
    EXPECT_EQ(player.SetPreservesPitch(false).code(),
              features.pitch_control ? absl::StatusCode::kOk
                                     : absl::StatusCode::kUnimplemented);
  });
  DestroyUrlPlayer();
  UrlPlayerConfig external = config;
  external.allow_external_playback = true;
  UrlPlayerConfig ceiling = config;
  ceiling.video_ceiling = VideoCeiling{
      .width = 1280, .height = 720, .frame_rate = {}, .bitrate = 0};
  UrlPlayerConfig pitch = config;
  pitch.preserves_pitch = false;
  const auto expect = [&](const UrlPlayerConfig& wanted, bool declared) {
    const absl::Status status =
        TryCreateUrl(wanted, std::make_shared<RecordingReceiver>(Control()));
    EXPECT_EQ(status.code(), declared ? absl::StatusCode::kOk
                                      : absl::StatusCode::kUnimplemented);
  };
  UrlPlayerConfig interstitials = config;
  interstitials.present_interstitials = true;
  expect(interstitials, features.interstitials);
  expect(external, features.external_playback);
  expect(ceiling, features.video_ceiling);
  expect(pitch, features.pitch_control);
}

TEST_P(UrlPlayerConformance, ReportsRequestedInterstitialsInContentTime) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  absl::StatusOr<UrlPlayerCapabilities> caps =
      absl::UnknownError("not queried");
  Run([&] { caps = Harness().UnderTest().GetUrlPlayerCapabilities(); });
  ASSERT_TRUE(caps.ok()) << caps.status();
  if (!caps->features.interstitials) {
    GTEST_SKIP() << "port does not present interstitials";
  }
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  ASSERT_FALSE(fixture->interstitial_url.empty());
  UrlPlayerConfig config;
  config.url = fixture->interstitial_url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const auto withheld = UrlDescription();
  ASSERT_TRUE(withheld.has_value());
  EXPECT_TRUE(withheld->interstitials.empty());
  EXPECT_FALSE(withheld->active_interstitial_id.has_value());
  EXPECT_TRUE(withheld->interstitial_time.is_unknown());
  DestroyUrlPlayer();

  config.present_interstitials = true;
  config.initial_ticket = 2;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 2)));
  const auto schedule = UrlDescription();
  ASSERT_TRUE(schedule.has_value());
  ASSERT_EQ(schedule->interstitials.size(), 1U);
  const UrlInterstitial& event = schedule->interstitials.front();
  EXPECT_FALSE(event.id.empty());
  EXPECT_TRUE(event.start.is_finite());
  EXPECT_FALSE(schedule->active_interstitial_id.has_value());
  std::size_t seen = Receiver().Events().size();
  Run([&] { ASSERT_TRUE(CurrentUrlPlayer().SetPlaybackRate(1.0).ok()); });
  ASSERT_TRUE(
      ElapseUrl(kLoadLimit, [&](const std::vector<PlayerEvent>& events) {
        for (; seen < events.size(); ++seen) {
          const auto* changed = std::get_if<MediaChanged>(&events[seen].detail);
          if (changed && changed->description) {
            const auto& playing = *changed->description;
            if (playing.active_interstitial_id == event.id &&
                playing.interstitial_time.is_finite() &&
                playing.interstitial_time > MediaTime::Zero()) {
              return true;
            }
          }
        }
        return false;
      }));
  const auto snapshot = UrlSnapshot();
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_GE(snapshot->media_time, event.start - fixture->position_tolerance);
  EXPECT_LE(snapshot->media_time, event.start + fixture->position_tolerance);
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kEndOfStream, 2)));
  const auto events = Receiver().Events();
  const auto eos = FirstState(events, PlayerState::kEndOfStream, 2);
  ASSERT_TRUE(eos.has_value());
  bool listed = false;
  bool active = false;
  bool resumed = false;
  for (size_t i = 0; i < *eos; ++i) {
    const auto* changed = std::get_if<MediaChanged>(&events[i].detail);
    if (changed == nullptr || events[i].ticket != config.initial_ticket) {
      continue;
    }
    ASSERT_TRUE(changed->description);
    const auto& report = *changed->description;
    if (report.active_interstitial_id) {
      ASSERT_TRUE(listed) << "the port activated the break before listing it";
      EXPECT_EQ(report.active_interstitial_id, event.id);
      active = true;
    } else {
      EXPECT_TRUE(report.interstitial_time.is_unknown());
      resumed = resumed || active;
      listed = listed || std::ranges::any_of(report.interstitials,
                                             [&](const auto& marker) {
                                               return marker.id == event.id;
                                             });
    }
  }
  EXPECT_TRUE(resumed);
  const auto ended = UrlDescription();
  ASSERT_TRUE(ended.has_value());
  EXPECT_FALSE(ended->active_interstitial_id.has_value());
  EXPECT_TRUE(ended->interstitial_time.is_unknown());
}

TEST_P(UrlPlayerConformance, SelectingAnAudioTrackUpdatesTheDescription) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  const auto before = UrlDescription();
  ASSERT_TRUE(before.has_value());
  std::string wanted;
  for (const auto& track : before->audio_tracks) {
    if (!track.selected) {
      wanted = track.id;
    }
  }
  if (wanted.empty()) {
    GTEST_SKIP() << "fixture has no second audio track";
  }
  absl::StatusOr<UrlPlayerCapabilities> capabilities =
      absl::UnknownError("not queried");
  absl::Status status;
  const size_t count = Receiver().Events().size();
  Run([&] {
    capabilities = Harness().UnderTest().GetUrlPlayerCapabilities();
    status = CurrentUrlPlayer().SelectAudioTrack(wanted);
  });
  ASSERT_TRUE(capabilities.ok());
  if (!capabilities->features.audio_selection) {
    EXPECT_EQ(status.code(), absl::StatusCode::kUnimplemented);
    const auto unchanged = UrlDescription();
    ASSERT_TRUE(unchanged.has_value());
    EXPECT_EQ(unchanged->audio_tracks, before->audio_tracks);
    return;
  }
  ASSERT_TRUE(status.ok()) << status;
  ASSERT_TRUE(
      ElapseUrl(kLoadLimit, [&](const std::vector<PlayerEvent>& events) {
        for (size_t i = count; i < events.size(); ++i) {
          if (std::holds_alternative<MediaChanged>(events[i].detail)) {
            return true;
          }
        }
        return false;
      }));
  const auto after = UrlDescription();
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(Selected(after->audio_tracks), 1U);
  for (const auto& track : after->audio_tracks) {
    EXPECT_EQ(track.selected, track.id == wanted);
  }
}

TEST_P(UrlPlayerConformance, AnUnreachableUrlFailsWithAFatalError) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  if (fixture->unreachable_url.empty()) {
    GTEST_SKIP() << "fixture has no unreachable URL";
  }
  UrlPlayerConfig config;
  config.url = fixture->unreachable_url;
  config.playback_rate = 1.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, [](const std::vector<PlayerEvent>& events) {
    return LastError(events).has_value();
  }));
  const auto events = Receiver().Events();
  const auto error = LastError(events);
  ASSERT_TRUE(error.has_value());
  EXPECT_FALSE(error->status.ok());
  EXPECT_EQ(error->recovery, RecoveryHint::kFatal);
  EXPECT_TRUE(error->category == PortErrorCategory::kNetwork ||
              error->category == PortErrorCategory::kSource);
  EXPECT_FALSE(FirstState(events, PlayerState::kReady, 1).has_value());
}

TEST_P(UrlPlayerConformance, ErrorsKeepStatusCategoryHintAndTicket) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  LUX_PORT_REQUIRE(Capability::kErrorInjection);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 0.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kReady, 1)));
  ASSERT_TRUE(SeekUrl(2, MediaTime::Zero()).ok());
  Run([this] {
    EXPECT_TRUE(Harness()
                    .InjectUrlError(
                        CurrentUrlPlayer(),
                        {.status = absl::UnavailableError("connection lost"),
                         .category = PortErrorCategory::kNetwork,
                         .recovery = RecoveryHint::kTransient})
                    .ok());
  });
  const auto events = Receiver().Events();
  const auto error = LastError(events);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->status.code(), absl::StatusCode::kUnavailable);
  EXPECT_EQ(error->status.message(), "connection lost");
  EXPECT_EQ(error->category, PortErrorCategory::kNetwork);
  EXPECT_EQ(error->recovery, RecoveryHint::kTransient);
  EXPECT_EQ(events.back().ticket, 2U);
}

TEST_P(UrlPlayerConformance, NoEventIsDeliveredAfterStop) {
  LUX_PORT_REQUIRE(Capability::kUrlPlayerFixture);
  const auto fixture = Harness().LoadUrlPlayerFixture();
  ASSERT_TRUE(fixture.ok()) << fixture.status();
  UrlPlayerConfig config;
  config.url = fixture->url;
  config.playback_rate = 1.0;
  ASSERT_TRUE(CreateUrl(config).ok());
  ASSERT_TRUE(ElapseUrl(kLoadLimit, Reached(PlayerState::kPresenting, 1)));
  size_t count = 0;
  Run([&] {
    EXPECT_TRUE(CurrentUrlPlayer().Stop().ok());
    EXPECT_TRUE(CurrentUrlPlayer().Stop().ok());
    count = Receiver().Events().size();
  });
  Run([this] {
    static_cast<void>(Harness().AdvanceUrlPlayback(CurrentUrlPlayer(),
                                                   absl::Milliseconds(300)));
  });
  Settle();
  EXPECT_EQ(Receiver().Events().size(), count);
}

}
