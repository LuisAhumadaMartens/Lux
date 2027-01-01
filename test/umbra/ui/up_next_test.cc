#include <algorithm>
#include <cstdint>
#include <optional>
#include <variant>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

const ControlView* Control(const ViewModel& model, ControlId id) {
  for (const ControlView& control : model.controls.controls) {
    if (control.id == id) {
      return &control;
    }
  }
  return nullptr;
}

bool Shows(Harness& harness, ControlId id) {
  const auto model = harness.Snapshot();
  const ControlView* control = Control(*model, id);
  return control != nullptr && control->visible;
}

std::optional<std::int64_t> Countdown(Harness& harness) {
  return harness.Snapshot()->modes.up_next_seconds;
}

int PlayNextEffects(const Harness& harness) {
  return static_cast<int>(std::ranges::count_if(
      harness.Effects(), [](const SequencedEffect& sequenced) {
        return std::holds_alternative<PlayNextRequested>(sequenced.effect);
      }));
}

std::optional<ControlId> Focused(Harness& harness) {
  return harness.Snapshot()->focus.target;
}

void Finish(Harness& harness, bool next) {
  harness.Prepare(true);
  harness.Send(ReportUpNext{.available = next});
  harness.Send(PlaybackEnded{});
  harness.ClearEffects();
}

void Live(Harness& harness, std::int64_t window_us) {
  harness.Send(LoadStarted{});
  harness.Send(DurationChanged{.duration_us = 0, .live = true});
  harness.Send(SeekableChanged{.start_us = 0, .end_us = window_us});
  harness.Send(CanPlay{});
  harness.Send(TogglePlay{});
  harness.Send(PlaybackStarted{});
}

TEST(UpNext, ShowsNothingWithoutANextVideo) {
  Harness harness;
  Finish(harness, false);
  EXPECT_EQ(Countdown(harness), std::nullopt);
  EXPECT_FALSE(Shows(harness, ControlId::kUpNextPlay));
  EXPECT_FALSE(Shows(harness, ControlId::kUpNextCancel));
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 0);
}

TEST(UpNext, PlaysTheNextVideoWhenTheCountdownEnds) {
  Harness harness;
  Finish(harness, true);
  EXPECT_EQ(Countdown(harness), kUpNextCountdownSeconds);
  harness.AdvanceMillis(7'000);
  EXPECT_EQ(Countdown(harness), 1);
  EXPECT_EQ(PlayNextEffects(harness), 0);
  harness.AdvanceMillis(1'000);
  EXPECT_EQ(PlayNextEffects(harness), 1);
  EXPECT_EQ(Countdown(harness), 0);
  EXPECT_TRUE(Shows(harness, ControlId::kUpNextPlay));
  EXPECT_FALSE(Shows(harness, ControlId::kUpNextCancel));
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 1);
}

TEST(UpNext, PlayNowPlaysAtOnceAndOnlyOnce) {
  Harness harness;
  Finish(harness, true);
  harness.Send(Activate{.id = ControlId::kUpNextPlay});
  EXPECT_EQ(PlayNextEffects(harness), 1);
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 1);
}

TEST(UpNext, CancelStopsTheCountdownAndKeepsPlayNow) {
  Harness harness;
  Finish(harness, true);
  harness.Send(Activate{.id = ControlId::kUpNextCancel});
  EXPECT_EQ(Countdown(harness), 0);
  EXPECT_TRUE(Shows(harness, ControlId::kUpNextPlay));
  EXPECT_FALSE(Shows(harness, ControlId::kUpNextCancel));
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 0);
  harness.Send(PlayNext{});
  EXPECT_EQ(PlayNextEffects(harness), 1);
}

TEST(UpNext, BackCancelsTheCountdown) {
  Harness harness;
  Finish(harness, true);
  harness.Send(Back{});
  EXPECT_EQ(Countdown(harness), 0);
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 0);
}

TEST(UpNext, ReplayRestartsTheCountdownAtTheNextEnd) {
  Harness harness;
  Finish(harness, true);
  harness.Send(CancelUpNext{});
  harness.Send(TogglePlay{});
  harness.Send(PlaybackStarted{});
  EXPECT_EQ(Countdown(harness), std::nullopt);
  harness.Send(PlaybackEnded{});
  EXPECT_EQ(Countdown(harness), kUpNextCountdownSeconds);
}

TEST(UpNext, ASeekBackResumesPlaybackAndRemovesTheCard) {
  Harness harness;
  Finish(harness, true);
  harness.Send(SeekToFraction{.fraction = 0.5});
  EXPECT_EQ(Countdown(harness), std::nullopt);
  EXPECT_FALSE(Shows(harness, ControlId::kReplayCentre));
  EXPECT_EQ(std::ranges::count_if(harness.Effects(),
                                  [](const SequencedEffect& sequenced) {
                                    return std::holds_alternative<PlayerPlay>(
                                        sequenced.effect);
                                  }),
            1);
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 0);
}

TEST(UpNext, ASeekToTheEndDoesNotRestartTheVideo) {
  Harness harness;
  Finish(harness, true);
  harness.Send(SeekToFraction{.fraction = 1.0});
  EXPECT_EQ(Countdown(harness), kUpNextCountdownSeconds);
  EXPECT_TRUE(std::ranges::none_of(
      harness.Effects(), [](const SequencedEffect& sequenced) {
        return std::holds_alternative<PlayerPlay>(sequenced.effect);
      }));
}

TEST(UpNext, IsNeverOverAnAd) {
  Harness harness;
  Finish(harness, true);
  harness.Send(AdBreakStarted{});
  EXPECT_EQ(Countdown(harness), std::nullopt);
  EXPECT_FALSE(Shows(harness, ControlId::kUpNextPlay));
  harness.AdvanceMillis(10'000);
  EXPECT_EQ(PlayNextEffects(harness), 0);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(Countdown(harness), kUpNextCountdownSeconds);
}

TEST(UpNext, FocusLandsOnPlayNowAndReturnsToTheBarOnCancel) {
  for (const bool rtl : {false, true}) {
    for (const bool main_at_start : {false, true}) {
      UiConfig config;
      config.layout = Layout::kTv;
      config.rtl = rtl;
      config.main_action_at_start = main_at_start;
      Harness harness(config);
      harness.Prepare(true);
      harness.Send(ReportUpNext{.available = true});
      harness.Send(FocusControl{.id = ControlId::kPlayPause});
      harness.Send(PlaybackEnded{});
      EXPECT_EQ(Focused(harness), ControlId::kUpNextPlay);
      const auto toward_quiet =
          main_at_start != rtl ? Direction::kRight : Direction::kLeft;
      harness.Send(MoveFocus{.direction = toward_quiet});
      EXPECT_EQ(Focused(harness), ControlId::kUpNextCancel);
      harness.Send(ActivateFocused{});
      EXPECT_EQ(Focused(harness), ControlId::kPlayPause);
    }
  }
}

TEST(UpNext, CancelByPointerAlsoReturnsFocusToTheBar) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ReportUpNext{.available = true});
  harness.Send(FocusControl{.id = ControlId::kPlayPause});
  harness.Send(PlaybackEnded{});
  ASSERT_EQ(Focused(harness), ControlId::kUpNextPlay);
  harness.Send(Activate{.id = ControlId::kUpNextCancel});
  EXPECT_EQ(Focused(harness), ControlId::kPlayPause);
}

TEST(UpNext, DoesNotTakeFocusThatIsElsewhere) {
  Harness harness;
  Finish(harness, true);
  EXPECT_EQ(Focused(harness), std::nullopt);
}

TEST(LiveEnd, ARewindableStreamSaysSoAndReplays) {
  Harness harness;
  Live(harness, 60'000'000);
  harness.Send(ReportUpNext{.available = true});
  harness.Send(DurationChanged{.duration_us = 60'000'000, .live = false});
  harness.Send(PlaybackEnded{});
  const auto model = harness.Snapshot();
  EXPECT_TRUE(model->modes.live_ended);
  EXPECT_EQ(model->modes.up_next_seconds, std::nullopt);
  EXPECT_TRUE(Shows(harness, ControlId::kReplayCentre));
  EXPECT_TRUE(Shows(harness, ControlId::kPlayPause));
}

TEST(LiveEnd, AStreamThatCouldNotRewindOffersNoReplay) {
  Harness harness;
  Live(harness, 10'000'000);
  harness.Send(DurationChanged{.duration_us = 10'000'000, .live = false});
  harness.Send(PlaybackEnded{});
  EXPECT_TRUE(harness.Snapshot()->modes.live_ended);
  EXPECT_FALSE(Shows(harness, ControlId::kReplayCentre));
  EXPECT_FALSE(Shows(harness, ControlId::kPlayPause));
  EXPECT_FALSE(Shows(harness, ControlId::kSeekBar));
  EXPECT_FALSE(Shows(harness, ControlId::kMute));
  EXPECT_FALSE(Shows(harness, ControlId::kVolume));
  EXPECT_FALSE(Shows(harness, ControlId::kSettings));
  EXPECT_FALSE(Shows(harness, ControlId::kFullscreen));
  EXPECT_FALSE(harness.Snapshot()->progress.visible);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  EXPECT_TRUE(Shows(harness, ControlId::kFullscreen));
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_FALSE(Shows(harness, ControlId::kFullscreen));
  harness.ClearEffects();
  harness.Send(TogglePlay{});
  EXPECT_TRUE(std::ranges::none_of(
      harness.Effects(), [](const SequencedEffect& sequenced) {
        return std::holds_alternative<PlayerPlay>(sequenced.effect);
      }));
}

TEST(LiveEnd, ANewLoadForgetsThatItWasLive) {
  Harness harness;
  Live(harness, 10'000'000);
  harness.Prepare(true);
  harness.Send(PlaybackEnded{});
  EXPECT_FALSE(harness.Snapshot()->modes.live_ended);
  EXPECT_TRUE(Shows(harness, ControlId::kReplayCentre));
}

}
}
