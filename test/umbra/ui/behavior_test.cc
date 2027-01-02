#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/keyboard_map.h"
#include "umbra/ui/reduce.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

template <class T>
std::size_t Count(const Harness& harness) {
  std::size_t count = 0;
  for (const SequencedEffect& sequenced : harness.Effects()) {
    if (std::holds_alternative<T>(sequenced.effect)) {
      ++count;
    }
  }
  return count;
}

template <class T>
const T* LastOf(const Harness& harness) {
  const T* found = nullptr;
  for (const SequencedEffect& sequenced : harness.Effects()) {
    if (const auto* effect = std::get_if<T>(&sequenced.effect)) {
      found = effect;
    }
  }
  return found;
}

template <class T>
std::uint64_t SequenceOf(const Harness& harness) {
  std::uint64_t sequence = 0;
  for (const SequencedEffect& sequenced : harness.Effects()) {
    if (std::holds_alternative<T>(sequenced.effect)) {
      sequence = sequenced.sequence;
    }
  }
  return sequence;
}

const ControlView* Find(const ViewModel& view_model, ControlId id) {
  return FindControl(view_model.controls.controls, id);
}

bool ChromeShown(Harness& harness) {
  return harness.Snapshot()->modes.chrome_visible;
}

std::shared_ptr<const MenuNode> SampleMenu() {
  MenuNode root;
  MenuNode quality{.id = "quality",
                   .label_key = "menu.quality",
                   .kind = MenuItemKind::kSubmenu,
                   .selected = false,
                   .children = {},
                   .label_args = {}};
  quality.children.push_back(MenuNode{.id = "quality.auto",
                                      .label_key = "menu.quality.auto",
                                      .kind = MenuItemKind::kChoice,
                                      .selected = true,
                                      .children = {},
                                      .label_args = {}});
  quality.children.push_back(MenuNode{.id = "quality.1080",
                                      .label_key = "menu.quality.1080",
                                      .kind = MenuItemKind::kChoice,
                                      .selected = false,
                                      .children = {},
                                      .label_args = {}});
  root.children.push_back(std::move(quality));
  root.children.push_back(MenuNode{.id = "captions",
                                   .label_key = "menu.captions",
                                   .kind = MenuItemKind::kToggle,
                                   .selected = false,
                                   .children = {},
                                   .label_args = {}});
  return std::make_shared<const MenuNode>(std::move(root));
}

UiConfig TvConfig() {
  UiConfig config;
  config.layout = Layout::kTv;
  return config;
}

TEST(AutoHide, HidesAfterTheConfiguredInactivity) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PointerActivity{});
  harness.AdvanceMillis(2999);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kPlayPause)->visible);
}

TEST(AutoHide, ActivityMovesTheDeadlineWithoutAnotherTimer) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(2000);
  harness.Send(PointerActivity{});
  harness.AdvanceMillis(2999);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
  std::size_t auto_hide_timers = 0;
  for (const SequencedEffect& sequenced : harness.Effects()) {
    const auto* timer = std::get_if<StartTimer>(&sequenced.effect);
    if (timer != nullptr && timer->kind == TimerKind::kAutoHide) {
      ++auto_hide_timers;
    }
  }
  EXPECT_EQ(auto_hide_timers, 2U);
}

TEST(AutoHide, PausedPlaybackKeepsTheChromeShown) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Pause{});
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(AutoHide, PointerOverTheControlsPinsTheChrome) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PointerEntered{});
  harness.AdvanceMillis(10'000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(PointerLeft{});
  harness.AdvanceMillis(2999);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, LeavingThePlayerShortensTheDeadlineAndClearsPointerPin) {
  for (const bool over_controls : {false, true}) {
    Harness harness;
    harness.Prepare(true);
    if (over_controls) {
      harness.Send(PointerEntered{});
    }
    harness.Send(PointerLeftPlayer{});
    harness.AdvanceMillis(499);
    EXPECT_TRUE(ChromeShown(harness));
    harness.AdvanceMillis(1);
    EXPECT_FALSE(ChromeShown(harness));
  }
}

TEST(AutoHide, ReenteringThePlayerRestoresTheNormalDeadline) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PointerLeftPlayer{});
  harness.AdvanceMillis(499);
  harness.Send(PointerEnteredPlayer{});
  harness.AdvanceMillis(2999);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, LeavingDuringScrubWaitsUntilReleaseOrCancel) {
  for (const bool cancel : {false, true}) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(PointerEntered{});
    harness.Send(ScrubBegin{.fraction = 0.25});
    harness.Send(PointerLeftPlayer{});
    harness.AdvanceMillis(5000);
    EXPECT_TRUE(ChromeShown(harness));
    if (cancel) {
      harness.Send(ScrubCancel{});
    } else {
      harness.Send(ScrubEnd{});
    }
    harness.AdvanceMillis(499);
    EXPECT_TRUE(ChromeShown(harness));
    harness.AdvanceMillis(1);
    EXPECT_FALSE(ChromeShown(harness));
  }
}

TEST(AutoHide, LeavingWhileMenuIsOpenWaitsUntilItCloses) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Send(OpenMenu{});
  ASSERT_TRUE(MenuIsOpen(harness.State()));
  harness.Send(PointerLeftPlayer{});
  harness.AdvanceMillis(5000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(MenuBack{});
  harness.AdvanceMillis(499);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, LeavingWhilePausedWaitsUntilPlaybackResumes) {
  Harness harness;
  harness.Prepare(false);
  harness.Send(PointerLeftPlayer{});
  harness.AdvanceMillis(5000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(PlaybackStarted{});
  harness.AdvanceMillis(499);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, PlayerLeaveDoesNotHideDuringLoadingErrorOrEnd) {
  for (const Input& transition :
       {Input{Waiting{}}, Input{LoadStarted{}},
        Input{PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout}},
        Input{PlaybackEnded{}}}) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(PointerLeftPlayer{});
    harness.AdvanceMillis(200);
    harness.Send(transition);
    harness.AdvanceMillis(5000);
    EXPECT_TRUE(ChromeShown(harness));
  }
}

TEST(AutoHide, ReenteringDuringScrubRestoresNormalDeadline) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.25});
  harness.Send(PointerLeftPlayer{});
  harness.Send(PointerEnteredPlayer{});
  harness.Send(ScrubEnd{});
  harness.AdvanceMillis(2999);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, PlayerLeaveDoesNotShortenAdOrOtherInputDelays) {
  Harness ad;
  ad.Prepare(true);
  ad.Send(PointerLeftPlayer{});
  ad.AdvanceMillis(200);
  ad.Send(AdBreakStarted{});
  ad.AdvanceMillis(500);
  EXPECT_TRUE(ChromeShown(ad));
  ad.Send(AdBreakEnded{});
  ad.AdvanceMillis(499);
  EXPECT_TRUE(ChromeShown(ad));
  ad.AdvanceMillis(1);
  EXPECT_FALSE(ChromeShown(ad));

  for (const InputKind kind : {InputKind::kTouch, InputKind::kRemote}) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(UseInput{.kind = kind});
    harness.Send(PointerLeftPlayer{});
    harness.AdvanceMillis(2999);
    EXPECT_TRUE(ChromeShown(harness));
    harness.AdvanceMillis(1);
    EXPECT_FALSE(ChromeShown(harness));
  }
}

TEST(AutoHide, PlayerLeaveRespectsAlwaysOnControls) {
  UiConfig config;
  config.auto_hide_ms = 0;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(PointerEntered{});
  harness.Send(PointerLeftPlayer{});
  harness.AdvanceMillis(5000);
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(AutoHide, ATapTogglesTheChrome) {
  Harness harness;
  harness.Prepare(false);
  harness.Send(ToggleControls{});
  EXPECT_FALSE(ChromeShown(harness));
  harness.Send(ToggleControls{});
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(AutoHide, ATouchSkipRestoresTheChromeFromBeforeTheFirstTap) {
  for (const bool initially_visible : {false, true}) {
    Harness harness;
    harness.Prepare(true);
    if (!initially_visible) harness.Send(HideControls{});
    ASSERT_EQ(ChromeShown(harness), initially_visible);
    harness.Send(ToggleControls{});
    ASSERT_NE(ChromeShown(harness), initially_visible);
    harness.ClearEffects();
    harness.Send(SeekSteps{.steps = 1, .chrome_visible = initially_visible});
    EXPECT_EQ(Count<PlayerSeek>(harness), 1U);
    EXPECT_EQ(ChromeShown(harness), initially_visible);
  }
}

TEST(AutoHide, AZeroDelayNeverHidesTheChromeByItself) {
  UiConfig config;
  config.auto_hide_ms = 0;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(PointerActivity{});
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
  for (const SequencedEffect& sequenced : harness.Effects()) {
    const auto* timer = std::get_if<StartTimer>(&sequenced.effect);
    EXPECT_TRUE(timer == nullptr || timer->kind != TimerKind::kAutoHide);
  }
}

TEST(AutoHide, AZeroDelayStillLetsTheViewerDismissTheChrome) {
  UiConfig config;
  config.auto_hide_ms = 0;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(ToggleControls{});
  EXPECT_FALSE(ChromeShown(harness));
  harness.AdvanceMillis(60'000);
  EXPECT_FALSE(ChromeShown(harness));
  harness.SetConfig(config);
  EXPECT_FALSE(ChromeShown(harness));
  harness.Send(PointerActivity{});
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(Back{});
  EXPECT_FALSE(ChromeShown(harness));
  EXPECT_EQ(Count<BackToApp>(harness), 0U);
  harness.Send(Back{});
  EXPECT_EQ(Count<BackToApp>(harness), 1U);
}

TEST(AutoHide, ChoosingAZeroDelayBringsHiddenChromeBack) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(3000);
  ASSERT_FALSE(ChromeShown(harness));
  UiConfig config;
  config.auto_hide_ms = 0;
  harness.SetConfig(config);
  EXPECT_TRUE(ChromeShown(harness));
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.SetConfig(UiConfig{});
  harness.Send(PointerActivity{});
  harness.AdvanceMillis(3000);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AutoHide, AZeroDelayForOneInputLeavesTheOthersHiding) {
  UiConfig config;
  config.hide_delays =
      HideDelays{.pointer_ms = 0, .touch_ms = 1000, .remote_ms = 0};
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(UseInput{.kind = InputKind::kTouch});
  harness.Send(ShowControls{});
  harness.AdvanceMillis(3000);
  EXPECT_FALSE(ChromeShown(harness));
  harness.Send(UseInput{.kind = InputKind::kPointer});
  harness.Send(ShowControls{});
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(AutoHide, StaleTimersAreIgnored) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(TimerFired{.kind = TimerKind::kAutoHide, .generation = 9999});
  harness.Send(TimerFired{.kind = TimerKind::kSpinner, .generation = 1});
  harness.Send(TimerFired{.kind = TimerKind::kValueText, .generation = 77});
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(Spinner, AppearsOnlyAfterTheDelay) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Waiting{});
  harness.AdvanceMillis(499);
  EXPECT_FALSE(harness.Snapshot()->modes.spinner);
  harness.AdvanceMillis(1);
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->modes.spinner);
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kBuffering);
}

TEST(Spinner, ShortStallsNeverFlicker) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Waiting{});
  harness.AdvanceMillis(100);
  harness.Send(PlaybackStarted{});
  harness.AdvanceMillis(1000);
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.spinner);
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kPlaying);
}

TEST(Spinner, InitialLoadAlsoWaitsForTheDelay) {
  Harness harness;
  harness.Send(LoadStarted{});
  harness.AdvanceMillis(499);
  EXPECT_FALSE(harness.Snapshot()->modes.spinner);
  harness.AdvanceMillis(1);
  EXPECT_TRUE(harness.Snapshot()->modes.spinner);
}

TEST(ErrorPanel, ShowsTheCatalogueCodeAndAnnouncesAssertively) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout});
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.error.has_value());
  EXPECT_EQ(snapshot->modes.error->code, base::ErrorCode::kNetworkTimeout);
  EXPECT_TRUE(snapshot->modes.error->retryable);
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kError);
  EXPECT_FALSE(Find(*snapshot, ControlId::kPlayPause)->enabled);
  ASSERT_FALSE(snapshot->announcements.queue.empty());
  EXPECT_EQ(snapshot->announcements.queue.back().key, "announce.error");
  EXPECT_EQ(snapshot->announcements.queue.back().politeness,
            Politeness::kAssertive);
  harness.AdvanceMillis(60'000);
  EXPECT_TRUE(ChromeShown(harness));
}

TEST(WarningNotice, CarriesTheDetailsAndTheSequenceThePlayerReported) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_FALSE(harness.Snapshot()->modes.warning.has_value());
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 4});
  const auto first = harness.Snapshot();
  ASSERT_TRUE(first->modes.warning.has_value());
  EXPECT_EQ(first->modes.warning->code, base::ErrorCode::kDecoderFallback);
  EXPECT_EQ(first->modes.warning->severity, base::ErrorSeverity::kDegraded);
  EXPECT_FALSE(first->modes.warning->retryable);
  EXPECT_EQ(first->modes.warning->sequence, 4U);
  EXPECT_EQ(first->modes.phase, PlaybackPhase::kPlaying);
  EXPECT_FALSE(first->modes.error.has_value());
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 5});
  const auto repeated = harness.Snapshot();
  ASSERT_TRUE(repeated->modes.warning.has_value());
  EXPECT_EQ(repeated->modes.warning->sequence, 5U);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kCapabilityChanged,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = true,
                              .sequence = 6});
  const auto changed = harness.Snapshot();
  ASSERT_TRUE(changed->modes.warning.has_value());
  EXPECT_EQ(changed->modes.warning->code, base::ErrorCode::kCapabilityChanged);
  EXPECT_TRUE(changed->modes.warning->retryable);
  EXPECT_EQ(changed->modes.warning->sequence, 6U);
}

TEST(WarningNotice, TheSameWarningTakenTwiceChangesNothing) {
  Harness harness;
  harness.Prepare(true);
  const PlaybackWarned warning{.code = base::ErrorCode::kDecoderFallback,
                               .severity = base::ErrorSeverity::kDegraded,
                               .retryable = false,
                               .sequence = 2};
  harness.Send(warning);
  const auto first = harness.Snapshot();
  harness.Send(warning);
  const auto second = harness.Snapshot();
  ASSERT_TRUE(second->modes.warning.has_value());
  EXPECT_EQ(second->modes, first->modes);
}

PlaybackWarned Warning(base::ErrorCode code, std::uint64_t sequence) {
  return PlaybackWarned{.code = code,
                        .severity = base::ErrorSeverity::kDegraded,
                        .retryable = false,
                        .sequence = sequence};
}

TEST(TimedNotice, ShowsOnlyTheWarningsTheViewerCanActOnOrNotice) {
  const std::vector<std::pair<base::ErrorCode, bool>> cases = {
      {base::ErrorCode::kLiveBehindWindow, true},
      {base::ErrorCode::kCapabilityChanged, true},
      {base::ErrorCode::kMediaCorrupt, true},
      {base::ErrorCode::kTextInvalid, true},
      {base::ErrorCode::kDecoderFallback, false},
      {base::ErrorCode::kTextFeatureUnsupported, false},
      {base::ErrorCode::kAdsUnavailable, false},
      {base::ErrorCode::kUrlPlayerApiGap, false}};
  for (const auto& [code, shown] : cases) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(Warning(code, 1));
    EXPECT_EQ(harness.Snapshot()->modes.notice.has_value(), shown)
        << static_cast<int>(code);
  }
}

TEST(TimedNotice, ACorruptFileThatCannotPlayOnIsNotAnIncompleteVideo) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kMediaCorrupt,
                              .severity = base::ErrorSeverity::kRecoverable,
                              .retryable = false,
                              .sequence = 1});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(TimedNotice, LeavesAfterSixSecondsWhileTheWarningStands) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.AdvanceMillis(5999);
  ASSERT_TRUE(harness.Snapshot()->modes.notice.has_value());
  harness.AdvanceMillis(1);
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.notice.has_value());
  EXPECT_TRUE(snapshot->modes.warning.has_value());
}

TEST(TimedNotice, ALaterWarningStartsItsOwnSixSeconds) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.AdvanceMillis(4000);
  harness.Send(Warning(base::ErrorCode::kCapabilityChanged, 2));
  harness.AdvanceMillis(4000);
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.notice.has_value());
  EXPECT_EQ(snapshot->modes.notice->code, base::ErrorCode::kCapabilityChanged);
  EXPECT_EQ(snapshot->modes.notice->sequence, 2U);
}

TEST(TimedNotice, ALoggedWarningLeavesTheNoticeAlone) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.Send(Warning(base::ErrorCode::kDecoderFallback, 2));
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.notice.has_value());
  EXPECT_EQ(snapshot->modes.notice->sequence, 1U);
}

TEST(TimedNotice, TheViewerCanDismissItAndTheSameWarningStaysGone) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.Send(Intent{DismissNotice{}});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(TimedNotice, NeverCoversAnAdOrAnError) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.Send(AdBreakStarted{});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(AdBreakEnded{});
  EXPECT_TRUE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kMediaCorrupt});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

ConnectionChanged Lost(int attempt, int limit = 3) {
  return ConnectionChanged{
      .loss = ConnectionLoss{.attempt = attempt, .attempt_limit = limit}};
}

ConnectionChanged Restored() { return ConnectionChanged{.loss = std::nullopt}; }

void Stall(Harness& harness) {
  harness.Send(Waiting{});
  harness.AdvanceMillis(1000);
}

TEST(Connection, OneRetryThatWorksIsNotWorthTellingTheViewer) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(1));
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
  Stall(harness);
  EXPECT_FALSE(harness.Snapshot()->modes.reconnecting.has_value());
  harness.Send(Restored());
  harness.Send(CanPlay{});
  harness.Send(PlaybackStarted{});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(Connection, ASecondFailureSaysTheLoadedPartStillPlays) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(2));
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.notice.has_value());
  EXPECT_EQ(snapshot->modes.notice->kind, NoticeKind::kConnectionLost);
  EXPECT_FALSE(snapshot->modes.reconnecting.has_value());
  harness.AdvanceMillis(6000);
  harness.Send(Lost(3));
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(Connection, AnAppThatAllowsOneRetryHearsOfItAtThatRetry) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(1, 1));
  EXPECT_TRUE(harness.Snapshot()->modes.notice.has_value());
}

TEST(Connection, AnEmptyBufferShowsTheAttemptThatIsRunning) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(2));
  Stall(harness);
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.notice.has_value());
  ASSERT_TRUE(snapshot->modes.reconnecting.has_value());
  EXPECT_EQ(snapshot->modes.reconnecting->attempt, 2);
  EXPECT_EQ(snapshot->modes.reconnecting->attempt_limit, 3);
  harness.Send(Lost(3));
  snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.reconnecting.has_value());
  EXPECT_EQ(snapshot->modes.reconnecting->attempt, 3);
}

TEST(Connection, ComingBackSaysSoOnceTheSpinnerIsGone) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(2));
  Stall(harness);
  harness.Send(Restored());
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.reconnecting.has_value());
  EXPECT_FALSE(snapshot->modes.notice.has_value());
  harness.Send(CanPlay{});
  harness.Send(PlaybackStarted{});
  snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.notice.has_value());
  EXPECT_EQ(snapshot->modes.notice->kind, NoticeKind::kConnectionRestored);
  harness.AdvanceMillis(6000);
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(Connection, TheErrorOrANewSourceEndsTheWholeStory) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(2));
  Stall(harness);
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout});
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.reconnecting.has_value());
  EXPECT_FALSE(snapshot->modes.notice.has_value());
  harness.Send(LoadStarted{.paused = false});
  harness.Send(Restored());
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(Connection, AnAdIsNeverCovered) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Lost(2));
  harness.Send(AdBreakStarted{});
  Stall(harness);
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.notice.has_value());
  EXPECT_FALSE(snapshot->modes.reconnecting.has_value());
}

TEST(TimedNotice, WaitsBehindSettingsLoadingAndTheEnd) {
  Harness harness;
  MenuNode root;
  root.children.push_back(MenuNode{.id = "speed",
                                   .label_key = "menu.speed",
                                   .kind = MenuItemKind::kChoice,
                                   .selected = true,
                                   .children = {},
                                   .label_args = {}});
  harness.Send(SetMenu{.root = std::make_shared<const MenuNode>(root)});
  harness.Prepare(true);
  harness.Send(Warning(base::ErrorCode::kTextInvalid, 1));
  harness.Send(Intent{OpenMenu{}});
  ASSERT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(Intent{MenuBack{}});
  EXPECT_TRUE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(Waiting{});
  harness.AdvanceMillis(600);
  ASSERT_TRUE(harness.Snapshot()->modes.spinner);
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
  harness.Send(PlaybackStarted{});
  harness.Send(PlaybackEnded{});
  EXPECT_FALSE(harness.Snapshot()->modes.notice.has_value());
}

TEST(WarningNotice, ANewLoadOrAClearedSourceEndsTheNotice) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 1});
  harness.Send(LoadStarted{});
  EXPECT_FALSE(harness.Snapshot()->modes.warning.has_value());
  harness.Prepare(true);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 1});
  harness.Send(SourceCleared{});
  EXPECT_FALSE(harness.Snapshot()->modes.warning.has_value());
}

TEST(WarningNotice, AFatalErrorReplacesTheNoticeAndLaterWarningsWaitForALoad) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 1});
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout});
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kCapabilityChanged,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = true,
                              .sequence = 1});
  const auto failed = harness.Snapshot();
  EXPECT_EQ(failed->modes.phase, PlaybackPhase::kError);
  EXPECT_TRUE(failed->modes.error.has_value());
  EXPECT_FALSE(failed->modes.warning.has_value());
}

TEST(WarningNotice, AWarningWithoutASourceIsIgnored) {
  Harness harness;
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kDecoderFallback,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 1});
  EXPECT_FALSE(harness.Snapshot()->modes.warning.has_value());
}

TEST(Scrubbing, PreviewFollowsTheThumbWithOneSeekOutstanding) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.25});
  EXPECT_EQ(Count<PlayerSeek>(harness), 0U);
  auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->seek_bar.scrub.has_value());
  EXPECT_EQ(snapshot->seek_bar.scrub->position_us, 150'000'000);
  EXPECT_EQ(snapshot->seek_bar.playhead.rate, 0.0);
  harness.Send(ScrubMove{.fraction = 0.375});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 225'000'000);
  EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
  harness.Send(ScrubMove{.fraction = 0.5});
  EXPECT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(harness.Snapshot()->seek_bar.scrub->position_us, 300'000'000);
  harness.Send(Seeked{.position_us = 225'000'000});
  EXPECT_EQ(Count<PlayerSeek>(harness), 1U);
  harness.AdvanceMillis(34);
  ASSERT_EQ(Count<PlayerSeek>(harness), 2U);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 300'000'000);
  harness.Send(ScrubEnd{});
  ASSERT_EQ(Count<PlayerSeek>(harness), 3U);
  EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
  snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->seek_bar.scrub.has_value());
  EXPECT_EQ(snapshot->seek_bar.playhead.position_us, 300'000'000);
  EXPECT_EQ(snapshot->seek_bar.playhead.rate, 0.0);
  harness.Send(Seeked{.position_us = 300'000'000});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
}

TEST(Scrubbing, TheDragModeSettingKeepsKeyframeSeeksWhileDragging) {
  UiConfig config;
  config.drag_seek_mode = DragSeekMode::kFast;
  Harness harness(config);
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.25});
  harness.Send(ScrubMove{.fraction = 0.375});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);
  harness.Send(ScrubMove{.fraction = 0.5});
  harness.Send(Seeked{.position_us = 225'000'000});
  harness.AdvanceMillis(34);
  ASSERT_EQ(Count<PlayerSeek>(harness), 2U);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);
  harness.Send(ScrubEnd{});
  EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 0U);
}

TEST(Scrubbing, AnExactDragHoldsPlaybackUntilAfterTheReleaseSeek) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.25});
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 0U);
  harness.Send(ScrubMove{.fraction = 0.375});
  ASSERT_EQ(Count<PlayerScrubHold>(harness), 1U);
  EXPECT_TRUE(LastOf<PlayerScrubHold>(harness)->held);
  harness.Send(ScrubMove{.fraction = 0.5});
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 1U);
  harness.ClearEffects();
  harness.Send(ScrubEnd{});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  ASSERT_EQ(Count<PlayerScrubHold>(harness), 1U);
  EXPECT_FALSE(LastOf<PlayerScrubHold>(harness)->held);
  EXPECT_LT(SequenceOf<PlayerSeek>(harness),
            SequenceOf<PlayerScrubHold>(harness));
  EXPECT_EQ(Count<PlayerPause>(harness), 0U);
  EXPECT_EQ(Count<PlayerPlay>(harness), 0U);
}

TEST(Scrubbing, EveryWayOutOfADragReleasesPlayback) {
  const std::array<Input, 5> exits{
      Input{ScrubCancel{}}, Input{LoadStarted{.paused = false}},
      Input{SourceCleared{.paused = true}},
      Input{PlaybackFailed{.code = base::ErrorCode::kPlayerInternal}},
      Input{AdBreakStarted{}}};
  for (const Input& exit : exits) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(ScrubBegin{.fraction = 0.25});
    harness.Send(ScrubMove{.fraction = 0.375});
    harness.ClearEffects();
    harness.Send(exit);
    EXPECT_FALSE(harness.Snapshot()->seek_bar.scrub.has_value());
    ASSERT_EQ(Count<PlayerScrubHold>(harness), 1U);
    EXPECT_FALSE(LastOf<PlayerScrubHold>(harness)->held);
  }
}

TEST(Scrubbing, AModeChangeDuringADragAppliesToTheNextDrag) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.125});
  harness.Send(ScrubMove{.fraction = 0.25});
  UiConfig config;
  config.drag_seek_mode = DragSeekMode::kFast;
  harness.SetConfig(config);
  harness.ClearEffects();
  harness.Send(ScrubMove{.fraction = 0.5});
  harness.Send(Seeked{.position_us = 150'000'000});
  harness.AdvanceMillis(34);
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
  harness.Send(ScrubEnd{});
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 1U);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.1});
  harness.Send(ScrubMove{.fraction = 0.25});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 0U);
}

TEST(Scrubbing, AReleaseWhileADragSeekIsPendingStaysSeekingUntilItLands) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.25});
  harness.Send(ScrubMove{.fraction = 0.375});
  harness.Send(Seeking{});
  harness.Send(ScrubMove{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  EXPECT_TRUE(harness.State().media.seeking);
  harness.Send(TimeUpdate{.position_us = 150'000'000,
                          .anchor_us = harness.Machine().NowMicros()});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.position_us, 300'000'000);
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 0.0);
  harness.Send(Seeked{.position_us = 300'000'000});
  EXPECT_FALSE(harness.State().media.seeking);
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.position_us, 300'000'000);
}

TEST(Scrubbing, ALandedPictureGetsAFrameBeforeTheNewestPositionIsSent) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.125});
  harness.Send(ScrubMove{.fraction = 0.25});
  harness.Send(Seeked{.position_us = 150'000'000});
  harness.Send(ScrubMove{.fraction = 0.3});
  harness.Send(ScrubMove{.fraction = 0.4});
  harness.AdvanceMillis(33);
  EXPECT_EQ(Count<PlayerSeek>(harness), 1U);
  harness.AdvanceMillis(1);
  ASSERT_EQ(Count<PlayerSeek>(harness), 2U);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 240'000'000);
  harness.Send(Seeked{.position_us = 240'000'000});
  harness.AdvanceMillis(34);
  EXPECT_EQ(Count<PlayerSeek>(harness), 2U);
  harness.Send(ScrubMove{.fraction = 0.6});
  EXPECT_EQ(Count<PlayerSeek>(harness), 3U);
}

TEST(Scrubbing, AFrameTimerFromAnEarlierDragSendsNothing) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.125});
  harness.Send(ScrubMove{.fraction = 0.25});
  harness.Send(Seeked{.position_us = 150'000'000});
  harness.Send(ScrubEnd{});
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubMove{.fraction = 0.75});
  harness.ClearEffects();
  harness.AdvanceMillis(34);
  EXPECT_EQ(Count<PlayerSeek>(harness), 0U);
}

TEST(Scrubbing, PinsTheChromeUntilItEnds) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.1});
  harness.AdvanceMillis(10'000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(ScrubCancel{});
  harness.AdvanceMillis(3000);
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(Playback, TogglePlayFlipsAtOnceAndTheEngineCorrectsIt) {
  Harness harness;
  harness.Prepare(false);
  harness.ClearEffects();
  harness.Send(TogglePlay{});
  EXPECT_EQ(Count<PlayerPlay>(harness), 1U);
  auto snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kPlayPause)->label_key, "control.pause");
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kPlaying);
  harness.Send(PlayRejected{});
  snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kPlayPause)->label_key, "control.play");
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kPaused);
}

TEST(Playback, EndedPlaybackRestartsFromTheBeginning) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(5000);
  harness.Send(PlaybackEnded{});
  EXPECT_EQ(harness.Snapshot()->modes.phase, PlaybackPhase::kEnded);
  harness.Send(TogglePlay{});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->modes.phase, PlaybackPhase::kPlaying);
  EXPECT_EQ(snapshot->seek_bar.playhead.position_us, 0);
}

TEST(Playback, BothReplayControlsRestartTheVideo) {
  for (const ControlId id : {ControlId::kPlayPause, ControlId::kReplayCentre}) {
    Harness harness;
    harness.Prepare(true);
    harness.AdvanceMillis(5000);
    harness.Send(PlaybackEnded{});
    const auto ended = harness.Snapshot();
    const auto* control = Find(*ended, id);
    ASSERT_NE(control, nullptr);
    EXPECT_TRUE(control->focusable);
    EXPECT_EQ(control->label_key, "control.replay");
    EXPECT_EQ(control->icon_token, "icon.replay");
    harness.Send(FocusControl{.id = id});
    harness.ClearEffects();
    harness.Send(ActivateFocused{});
    EXPECT_EQ(Count<PlayerPlay>(harness), 1U);
    const auto replaying = harness.Snapshot();
    EXPECT_EQ(replaying->modes.phase, PlaybackPhase::kPlaying);
    EXPECT_EQ(replaying->seek_bar.playhead.position_us, 0);
    EXPECT_EQ(replaying->focus.target, ControlId::kPlayPause);
    EXPECT_EQ(Find(*replaying, ControlId::kReplayCentre), nullptr);
  }
}

TEST(Playback, UnplacedCentreReplayLeavesOnlyTheBarActionAvailable) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackEnded{});
  harness.Send(FocusControl{.id = ControlId::kReplayCentre});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kReplayCentre);

  harness.Send(ReplayCentrePlacementChanged{.placed = false});
  const auto ended = harness.Snapshot();
  const auto* centre = Find(*ended, ControlId::kReplayCentre);
  ASSERT_NE(centre, nullptr);
  EXPECT_FALSE(centre->visible);
  EXPECT_FALSE(centre->focusable);
  EXPECT_EQ(ended->focus.target, ControlId::kPlayPause);

  harness.ClearEffects();
  harness.Send(FocusControl{.id = ControlId::kReplayCentre});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
  harness.Send(Activate{.id = ControlId::kReplayCentre});
  EXPECT_EQ(Count<PlayerPlay>(harness), 0U);
  harness.Send(ActivateFocused{});
  EXPECT_EQ(Count<PlayerPlay>(harness), 1U);
}

TEST(Playback, APostRollTakesReplayOutOfTheControls) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackEnded{});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  const auto ad = harness.Snapshot();
  EXPECT_EQ(Find(*ad, ControlId::kReplayCentre), nullptr);
  EXPECT_NE(Find(*ad, ControlId::kPlayPause)->label_key, "control.replay");
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kReplayCentre});
  EXPECT_EQ(Count<PlayerPlay>(harness), 0U);
  harness.Send(AdBreakEnded{});
  const auto ended = harness.Snapshot();
  ASSERT_NE(Find(*ended, ControlId::kReplayCentre), nullptr);
  EXPECT_TRUE(Find(*ended, ControlId::kReplayCentre)->visible);
}

TEST(Playback, ControlsAreUnavailableWithoutASource) {
  Harness harness;
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(Find(*snapshot, ControlId::kPlayPause)->enabled);
  harness.Send(TogglePlay{});
  EXPECT_TRUE(harness.Effects().empty());
}

TEST(Playhead, SteadyPlaybackPublishesNothingPerTimeUpdate) {
  Harness harness;
  harness.Prepare(true);
  const auto before = harness.Snapshot();
  harness.AdvanceMillis(10'000);
  harness.Send(TimeUpdate{.position_us = 10'050'000, .anchor_us = 0});
  const auto steady = harness.Snapshot();
  EXPECT_EQ(steady->seek_bar.version, before->seek_bar.version);
  harness.Send(TimeUpdate{.position_us = 11'000'000, .anchor_us = 0});
  const auto corrected = harness.Snapshot();
  EXPECT_EQ(corrected->seek_bar.version, before->seek_bar.version + 1);
  EXPECT_EQ(corrected->seek_bar.playhead.position_us, 11'000'000);
}

Micros Drawn(Harness& harness) {
  const Playhead& head = harness.Snapshot()->seek_bar.playhead;
  return head.position_us +
         static_cast<Micros>(
             std::llround(head.rate * static_cast<double>(harness.NowMicros() -
                                                          head.anchor_us)));
}

void EnterCatchUp(Harness& harness) {
  harness.Prepare(true);
  harness.AdvanceMillis(10'000);
  harness.Send(TimeUpdate{.position_us = 9'700'000, .anchor_us = 0});
  ASSERT_LT(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  ASSERT_EQ(Drawn(harness), 10'000'000);
  ASSERT_TRUE(CheckInvariants(harness.State(), UiConfig{}).empty());
}

TEST(Playhead, ASlowMediaClockNeverStepsTheBarBackwards) {
  Harness harness;
  harness.Prepare(true);
  const Micros start = harness.NowMicros();
  Micros previous = Drawn(harness);
  bool slowed = false;
  for (int report = 0; report < 480; ++report) {
    for (int step = 0; step < 25; ++step) {
      harness.AdvanceMillis(10);
      const Micros drawn = Drawn(harness);
      ASSERT_GE(drawn, previous) << "report " << report << " step " << step;
      previous = drawn;
    }
    const auto media = static_cast<Micros>(
        std::llround(0.995 * static_cast<double>(harness.NowMicros() - start)));
    harness.Send(TimeUpdate{.position_us = media, .anchor_us = 0});
    const Micros drawn = Drawn(harness);
    ASSERT_GE(drawn, previous) << "report " << report;
    previous = drawn;
    EXPECT_LE(std::abs(drawn - media), kPlayheadToleranceUs + 5'000)
        << "report " << report;
    EXPECT_LE(harness.State().media.value_position_us, drawn);
    slowed = slowed || harness.Snapshot()->seek_bar.playhead.rate < 1.0;
    ASSERT_TRUE(CheckInvariants(harness.State(), UiConfig{}).empty());
  }
  EXPECT_TRUE(slowed);
}

TEST(Playhead, ASmallBackwardCorrectionMeetsMediaTimeAndThenFollowsIt) {
  Harness harness;
  EnterCatchUp(harness);
  harness.AdvanceMillis(1000);
  harness.Send(TimeUpdate{.position_us = 10'700'000, .anchor_us = 0});
  EXPECT_LT(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  EXPECT_GT(Drawn(harness), 10'700'000);
  harness.AdvanceMillis(1250);
  const Micros before = Drawn(harness);
  harness.Send(TimeUpdate{.position_us = 11'950'000, .anchor_us = 0});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.rate, 1.0);
  EXPECT_EQ(head.position_us, 11'950'000);
  EXPECT_GE(Drawn(harness), before);
  EXPECT_EQ(harness.State().media.value_position_us, 11'950'000);
}

TEST(Playhead, ALateReportSlowsTheBarFromWhereItIsDrawnNow) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(10'000);
  const Micros now = harness.NowMicros();
  harness.Send(
      TimeUpdate{.position_us = 9'600'000, .anchor_us = now - 100'000});
  EXPECT_LT(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  EXPECT_EQ(Drawn(harness), 10'000'000);
}

TEST(Playhead, ALargeBackwardCorrectionMovesAtOnce) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(10'000);
  harness.Send(TimeUpdate{.position_us = 8'900'000, .anchor_us = 0});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.position_us, 8'900'000);
  EXPECT_EQ(head.rate, 1.0);
}

TEST(Playhead, ABackwardCorrectionWhilePausedMovesAtOnce) {
  Harness harness;
  harness.Prepare(false);
  harness.Send(Seeked{.position_us = 10'000'000});
  harness.Send(TimeUpdate{.position_us = 9'700'000, .anchor_us = 0});
  EXPECT_EQ(Drawn(harness), 9'700'000);
}

TEST(Playhead, AForwardCorrectionWhileCatchingUpMovesAtOnce) {
  Harness harness;
  EnterCatchUp(harness);
  harness.AdvanceMillis(250);
  const Micros now = harness.NowMicros();
  harness.Send(
      TimeUpdate{.position_us = 10'600'000, .anchor_us = now - 100'000});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.rate, 1.0);
  EXPECT_EQ(Drawn(harness), 10'700'000);
}

TEST(Playhead, ADelayedCatchUpReportSamplesTheDrawnPositionForAccessibility) {
  Harness harness;
  EnterCatchUp(harness);
  harness.AdvanceMillis(2250);
  const Micros before = Drawn(harness);
  harness.Send(TimeUpdate{.position_us = 11'000'000,
                          .anchor_us = harness.NowMicros() - 1'000'000});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  EXPECT_GT(Drawn(harness), before);
  EXPECT_EQ(harness.State().media.value_position_us, Drawn(harness));
}

TEST(Playhead, ASeekJumpsToTheTargetInOneStep) {
  Harness harness;
  EnterCatchUp(harness);
  harness.Send(SeekToFraction{.fraction = 0.5});
  EXPECT_EQ(Drawn(harness), 300'000'000);
  harness.AdvanceMillis(100);
  EXPECT_EQ(Drawn(harness), 300'000'000);
  harness.Send(Seeked{.position_us = 300'000'000});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.position_us, 300'000'000);
  EXPECT_EQ(head.rate, 1.0);
  harness.AdvanceMillis(10);
  EXPECT_EQ(Drawn(harness), 300'010'000);
}

TEST(Playhead, ASeekedReportWhileCatchingUpMovesAtOnce) {
  Harness harness;
  EnterCatchUp(harness);
  harness.Send(Seeked{.position_us = 30'000'000});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.position_us, 30'000'000);
  EXPECT_EQ(head.rate, 1.0);
  EXPECT_EQ(harness.State().media.value_position_us, 30'000'000);
}

TEST(Playhead, AStallWhileCatchingUpStopsAtOnce) {
  Harness harness;
  EnterCatchUp(harness);
  harness.AdvanceMillis(500);
  const Micros drawn = Drawn(harness);
  harness.Send(Waiting{});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.rate, 0.0);
  EXPECT_EQ(head.position_us, drawn);
  harness.Send(TimeUpdate{.position_us = 10'100'000, .anchor_us = 0});
  EXPECT_EQ(Drawn(harness), 10'100'000);
}

TEST(Playhead, ARateChangeWhileCatchingUpAppliesAtOnce) {
  Harness harness;
  EnterCatchUp(harness);
  harness.AdvanceMillis(500);
  const Micros drawn = Drawn(harness);
  harness.Send(RateChanged{.rate = 2.0, .resample_ratio = 1.0});
  const Playhead head = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(head.rate, 2.0);
  EXPECT_EQ(head.position_us, drawn);
  EXPECT_TRUE(CheckInvariants(harness.State(), UiConfig{}).empty());
  harness.AdvanceMillis(250);
  harness.Send(TimeUpdate{.position_us = 11'000'000, .anchor_us = 0});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 2.0);
}

TEST(Playhead, AWindowChangeWhileCatchingUpRestoresTheRate) {
  Harness harness;
  EnterCatchUp(harness);
  harness.Send(DurationChanged{.duration_us = 500'000'000, .live = false});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  EXPECT_EQ(Drawn(harness), 10'000'000);
}

TEST(Playhead, RateIsThePlaybackRateTimesTheResampleRatio) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(RateChanged{.rate = 2.0, .resample_ratio = 0.5});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.0);
  harness.Send(RateChanged{.rate = 1.5, .resample_ratio = 1.0});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.5);
  harness.Send(Waiting{});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 0.0);
  harness.Send(PlaybackStarted{});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 1.5);
  harness.Send(Pause{});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.rate, 0.0);
}

TEST(Playhead, ARateChangeKeepsTheElapsedPosition) {
  Harness harness;
  harness.Prepare(true);
  harness.AdvanceMillis(4000);
  harness.Send(Pause{});
  const Playhead playhead = harness.Snapshot()->seek_bar.playhead;
  EXPECT_EQ(playhead.position_us, 4'000'000);
  EXPECT_EQ(playhead.anchor_us, 4'000'000);
}

TEST(Playhead, ValueTextFollowsPlaybackAtACoarseInterval) {
  Harness harness;
  harness.Prepare(true);
  const auto text = [&harness] {
    return std::get<std::int64_t>(harness.Snapshot()
                                      ->controls.controls.front()
                                      .value_text->args.front()
                                      .value);
  };
  EXPECT_EQ(text(), 0);
  harness.AdvanceMillis(4999);
  EXPECT_EQ(text(), 0);
  harness.AdvanceMillis(1);
  EXPECT_EQ(text(), 5);
  harness.AdvanceMillis(5000);
  EXPECT_EQ(text(), 10);
}

TEST(Playhead, LiveStreamsDescribeTheDistanceBehindTheEdge) {
  Harness harness;
  harness.Send(LoadStarted{});
  harness.Send(DurationChanged{.duration_us = 0, .live = true});
  harness.Send(SeekableChanged{.start_us = 100'000'000, .end_us = 160'000'000});
  harness.Send(CanPlay{});
  const auto snapshot = harness.Snapshot();
  const ControlView* seek = Find(*snapshot, ControlId::kSeekBar);
  ASSERT_TRUE(seek->value_text.has_value());
  EXPECT_EQ(seek->value_text->key, "value.live");
  EXPECT_TRUE(snapshot->seek_bar.live);
  EXPECT_TRUE(seek->enabled);
}

void PrepareLive(Harness& harness, bool at_edge) {
  harness.Send(LoadStarted{});
  harness.Send(DurationChanged{.duration_us = 0, .live = true});
  harness.Send(SeekableChanged{.start_us = 100'000'000, .end_us = 160'000'000});
  harness.Send(LiveEdgeChanged{.at_live_edge = at_edge});
  harness.Send(CanPlay{});
  harness.Send(PlaybackStarted{});
}

TEST(LiveBadge, IsHiddenForOnDemandMedia) {
  Harness harness;
  harness.Prepare(true);
  const auto snapshot = harness.Snapshot();
  const ControlView* live = Find(*snapshot, ControlId::kLive);
  ASSERT_NE(live, nullptr);
  EXPECT_FALSE(live->visible);
  EXPECT_FALSE(live->enabled);
  EXPECT_FALSE(live->focusable);
  EXPECT_FALSE(snapshot->seek_bar.at_live_edge);
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kLive});
  harness.Send(SeekToLive{});
  harness.Send(KeyboardInput{SeekToLive{}});
  EXPECT_TRUE(harness.Effects().empty());
}

TEST(LiveBadge, FollowsTheLiveEdgeState) {
  Harness harness;
  PrepareLive(harness, true);
  auto snapshot = harness.Snapshot();
  const ControlView* live = Find(*snapshot, ControlId::kLive);
  ASSERT_NE(live, nullptr);
  EXPECT_TRUE(live->visible);
  EXPECT_TRUE(live->enabled);
  EXPECT_EQ(live->kind, ControlKind::kButton);
  EXPECT_EQ(live->role, Role::kButton);
  EXPECT_EQ(live->label_key, "control.live");
  EXPECT_TRUE(snapshot->seek_bar.at_live_edge);
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kLive)->label_key, "control.go_live");
  EXPECT_FALSE(snapshot->seek_bar.at_live_edge);
  harness.Send(LiveEdgeChanged{.at_live_edge = true});
  snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kLive)->label_key, "control.live");
}

TEST(LiveBadge, ActivationSeeksToLive) {
  Harness harness;
  PrepareLive(harness, false);
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kLive});
  EXPECT_EQ(Count<PlayerSeekToLive>(harness), 1U);
  harness.ClearEffects();
  harness.Send(SeekToLive{});
  EXPECT_EQ(Count<PlayerSeekToLive>(harness), 1U);
}

TEST(LiveBadge, IsReachableByTheKeyboardAndFocusActivation) {
  Harness harness;
  PrepareLive(harness, false);
  harness.Send(ShowControls{});
  bool reached = false;
  for (int step = 0; step < 8 && !reached; ++step) {
    harness.Send(KeyboardInput{FocusTraverse{.backward = false}});
    reached = harness.Snapshot()->focus.target == ControlId::kLive;
  }
  ASSERT_TRUE(reached);
  harness.ClearEffects();
  harness.Send(KeyboardInput{ActivateFocused{}});
  EXPECT_EQ(Count<PlayerSeekToLive>(harness), 1U);
}

TEST(LiveBadge, AnnouncesEdgeChangesOnceEach) {
  Harness harness;
  PrepareLive(harness, true);
  static_cast<void>(harness.Snapshot());
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  auto snapshot = harness.Snapshot();
  ASSERT_FALSE(snapshot->announcements.queue.empty());
  EXPECT_EQ(snapshot->announcements.queue.back().key,
            "announce.behind_live_edge");
  EXPECT_EQ(snapshot->announcements.queue.back().politeness,
            Politeness::kPolite);
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  harness.Send(LiveEdgeChanged{.at_live_edge = true});
  snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->announcements.queue.back().key, "announce.live_edge");
}

TEST(LiveBadge, HidesInAdBreaksAndWhenTheSourceIsCleared) {
  Harness harness;
  PrepareLive(harness, true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kLive)->visible);
  harness.Send(AdBreakEnded{});
  EXPECT_TRUE(Find(*harness.Snapshot(), ControlId::kLive)->visible);
  harness.Send(SourceCleared{});
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(Find(*snapshot, ControlId::kLive)->visible);
  EXPECT_FALSE(snapshot->seek_bar.at_live_edge);
}

TEST(LiveBadge, ALiveStreamBecomingOnDemandClearsTheEdgeState) {
  Harness harness;
  PrepareLive(harness, true);
  harness.Send(DurationChanged{.duration_us = 60'000'000, .live = false});
  const auto snapshot = harness.Snapshot();
  EXPECT_FALSE(Find(*snapshot, ControlId::kLive)->visible);
  EXPECT_FALSE(snapshot->seek_bar.at_live_edge);
}

TEST(LiveSeekBar, OffersNoPositionBehindAnEmptyDvrWindow) {
  Harness harness;
  harness.Send(LoadStarted{});
  harness.Send(DurationChanged{.duration_us = 0, .live = true});
  harness.Send(SeekableChanged{.start_us = 160'000'000, .end_us = 160'000'000});
  harness.Send(CanPlay{});
  harness.Send(PlaybackStarted{});
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(Find(*snapshot, ControlId::kSeekBar)->enabled);
  harness.ClearEffects();
  harness.Send(SeekToFraction{.fraction = 0});
  harness.Send(SeekSteps{.steps = -3});
  for (const SequencedEffect& sequenced : harness.Effects()) {
    if (const auto* seek = std::get_if<PlayerSeek>(&sequenced.effect)) {
      EXPECT_GE(seek->position_us, 160'000'000);
    }
  }
}

TEST(LiveSeekBar, ShortWindowsHideTheBarAndClockAtAndBehindTheEdge) {
  Harness harness;
  PrepareLive(harness, true);
  harness.Send(SeekableChanged{
      .start_us = 0, .end_us = 29'999'999, .growing_live_window = true});
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->progress.visible);
  EXPECT_FALSE(Find(*snapshot, ControlId::kSeekBar)->visible);
  EXPECT_FALSE(snapshot->seek_bar.live_offset_us);
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->seek_bar.live_offset_us);
  EXPECT_TRUE(Find(*snapshot, ControlId::kLive)->enabled);
  harness.ClearEffects();
  harness.Send(SeekToFraction{.fraction = 0});
  EXPECT_EQ(Count<PlayerSeek>(harness), 0U);
  harness.Send(SeekableChanged{
      .start_us = 0, .end_us = 30'000'000, .growing_live_window = true});
  EXPECT_TRUE(harness.Snapshot()->progress.visible);
}

TEST(LiveSeekBar, ASlidingWindowShowsTheOffsetOnlyBehindTheEdge) {
  Harness harness;
  PrepareLive(harness, true);
  EXPECT_FALSE(harness.Snapshot()->seek_bar.live_offset_us);
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  harness.Send(Seeked{.position_us = 151'000'000});
  EXPECT_EQ(harness.Snapshot()->seek_bar.live_offset_us, -9'000'000);
}

TEST(LiveSeekBar, AGrowingWindowShowsElapsedAtTheEdgeAndDelayBehindIt) {
  Harness harness;
  PrepareLive(harness, true);
  harness.Send(SeekableChanged{
      .start_us = 0, .end_us = 60'000'000, .growing_live_window = true});
  EXPECT_EQ(harness.Snapshot()->seek_bar.live_offset_us, 60'000'000);
  harness.Send(LiveEdgeChanged{.at_live_edge = false});
  harness.Send(Seeked{.position_us = 50'000'000});
  EXPECT_EQ(harness.Snapshot()->seek_bar.live_offset_us, -10'000'000);
  harness.Send(SeekableChanged{
      .start_us = 0, .end_us = 64'000'000, .growing_live_window = true});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->seek_bar.live_offset_us, -14'000'000);
  const ControlView* seek = Find(*snapshot, ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  EXPECT_DOUBLE_EQ(seek->value_now, 50.0 / 64.0);
}

TEST(LiveSeekBar, ScrubbingStaysInsideTheSeekableWindow) {
  Harness harness;
  PrepareLive(harness, true);
  harness.Send(SeekableChanged{.start_us = 130'000'000, .end_us = 160'000'000});
  harness.ClearEffects();
  harness.Send(SeekToFraction{.fraction = 0});
  const auto* seek = LastOf<PlayerSeek>(harness);
  ASSERT_NE(seek, nullptr);
  EXPECT_EQ(seek->position_us, 130'000'000);
  harness.Send(SeekSteps{.steps = -100});
  seek = LastOf<PlayerSeek>(harness);
  ASSERT_NE(seek, nullptr);
  EXPECT_GE(seek->position_us, 130'000'000);
}

TEST(Publication, OneFrameRequestPerFrameAndNothingWhenNothingChanges) {
  Harness harness;
  harness.Prepare(true);
  static_cast<void>(harness.Snapshot());
  int requests = 0;
  harness.Machine().SetFrameRequestHook([&requests] { ++requests; });
  harness.Send(PointerActivity{});
  EXPECT_EQ(requests, 0);
  harness.Send(ToggleMute{});
  harness.Send(ToggleMute{});
  harness.Send(ToggleMute{});
  EXPECT_EQ(requests, 1);
  static_cast<void>(harness.Snapshot());
  harness.Send(ToggleMute{});
  EXPECT_EQ(requests, 2);
}

TEST(Publication, OnlyChangedSectionsGetANewVersion) {
  Harness harness;
  harness.Prepare(true);
  const auto before = harness.Snapshot();
  harness.Send(ToggleMute{});
  const auto after = harness.Snapshot();
  EXPECT_EQ(after->controls.version, before->controls.version + 1);
  EXPECT_EQ(after->seek_bar.version, before->seek_bar.version);
  EXPECT_EQ(after->focus.version, before->focus.version);
  EXPECT_EQ(after->menu.version, before->menu.version);
  EXPECT_EQ(after->modes.version, before->modes.version);
}

TEST(Announcements, AreDeliveredOnceThroughASnapshot) {
  Harness harness;
  harness.Prepare(false);
  harness.Send(TogglePlay{});
  auto snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->announcements.queue.size(), 1U);
  EXPECT_EQ(snapshot->announcements.queue[0].key, "announce.play");
  EXPECT_EQ(harness.Snapshot()->announcements.queue.size(), 1U);
  harness.Send(TogglePlay{});
  snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->announcements.queue.size(), 1U);
  EXPECT_EQ(snapshot->announcements.queue[0].key, "announce.pause");
  EXPECT_EQ(snapshot->announcements.queue[0].sequence, 2U);
}

TEST(Announcements, CoalescedFramesDoNotDropThem) {
  Harness harness;
  harness.Prepare(false);
  harness.Send(TogglePlay{});
  harness.Send(TogglePlay{});
  harness.Send(TogglePlay{});
  EXPECT_EQ(harness.Snapshot()->announcements.queue.size(), 3U);
}

TEST(Seeking, DefaultModeControlsKeyboardAndSliderSeeks) {
  UiConfig config;
  config.default_seek_mode = DefaultSeekMode::kFast;
  Harness harness(config);
  harness.Prepare(true);

  harness.Send(SeekSteps{.steps = 1});
  ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);

  harness.ClearEffects();
  harness.Send(SeekToFraction{.fraction = 0.5});
  ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);

  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 0U);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 300'000'000);
}

TEST(Seeking, ADragAlwaysEndsWithAnAccurateSeek) {
  for (const DefaultSeekMode mode :
       {DefaultSeekMode::kAccurate, DefaultSeekMode::kFast}) {
    UiConfig config;
    config.default_seek_mode = mode;
    Harness harness(config);
    harness.Prepare(true);
    harness.ClearEffects();
    harness.Send(ScrubBegin{.fraction = 0.25});
    harness.Send(ScrubMove{.fraction = 0.5});
    harness.Send(ScrubEnd{});
    ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
    EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
    EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 300'000'000);
  }
}

TEST(Seeking, AMoveThatDoesNotChangeTheFractionIsStillAClick) {
  UiConfig config;
  config.default_seek_mode = DefaultSeekMode::kFast;
  Harness harness(config);
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubMove{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(Count<PlayerScrubHold>(harness), 0U);
  EXPECT_FALSE(LastOf<PlayerSeek>(harness)->precise);
}

TEST(Seeking, AnAccurateDefaultMakesAClickPrecise) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
  EXPECT_TRUE(LastOf<PlayerSeek>(harness)->precise);
}

TEST(Seeking, ThePlayheadFollowsThePositionTheSeekResolvedTo) {
  UiConfig config;
  config.default_seek_mode = DefaultSeekMode::kFast;
  config.drag_seek_mode = DragSeekMode::kFast;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ScrubEnd{});
  harness.Send(Seeking{});
  harness.Send(Seeked{.position_us = 290'000'000});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.position_us, 290'000'000);
  harness.Send(TimeUpdate{.position_us = 295'000'000,
                          .anchor_us = harness.Machine().NowMicros()});
  EXPECT_EQ(harness.Snapshot()->seek_bar.playhead.position_us, 295'000'000);
}

TEST(Announcements, ASeekThatLandsIsAnnounced) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(SeekSteps{.steps = 1});
  harness.Send(Seeked{.position_us = 5'000'000});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->announcements.queue.back().key, "announce.seeked");
}

TEST(Menu, OpeningPinsTheChromeAndBackUnwindsInOrder) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  EXPECT_TRUE(Find(*harness.Snapshot(), ControlId::kSettings)->visible);
  harness.Send(Activate{.id = ControlId::kSettings});
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_EQ(Find(*harness.Snapshot(), ControlId::kSettings)->expanded,
            std::optional<bool>(true));
  harness.AdvanceMillis(10'000);
  EXPECT_TRUE(ChromeShown(harness));
  harness.Send(Navigate{.direction = Direction::kDown});
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
  harness.Send(Navigate{.direction = Direction::kUp});
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{0});
  harness.Send(Back{});
  EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  harness.Send(Back{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  EXPECT_TRUE(ChromeShown(harness));
  harness.ClearEffects();
  harness.Send(Back{});
  EXPECT_FALSE(ChromeShown(harness));
  harness.Send(Back{});
  EXPECT_EQ(Count<BackToApp>(harness), 1U);
}

TEST(Menu, ChoicesNotifyTheAppAndCloseTheMenu) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(Navigate{.direction = Direction::kDown});
  harness.Send(ActivateFocused{});
  ASSERT_EQ(Count<MenuChoice>(harness), 1U);
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "quality.1080");
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

std::shared_ptr<const MenuNode> ColumnMenu(std::string_view first) {
  const auto page = [](const std::string& id, const std::string& chosen) {
    MenuNode node{.id = id,
                  .label_key = "menu.literal",
                  .kind = MenuItemKind::kSubmenu,
                  .selected = false,
                  .children = {},
                  .label_args = {}};
    for (const std::string_view name :
         {std::string_view{"a"}, std::string_view{"b"}}) {
      node.children.push_back(MenuNode{.id = id + "." + std::string(name),
                                       .label_key = "menu.literal",
                                       .kind = MenuItemKind::kChoice,
                                       .selected = chosen == name,
                                       .children = {},
                                       .label_args = {}});
    }
    return node;
  };
  MenuNode root;
  if (!first.empty()) {
    root.children.push_back(page(std::string(first), "a"));
  }
  root.children.push_back(page("quality", "a"));
  root.children.push_back(page("audio", "b"));
  return std::make_shared<const MenuNode>(std::move(root));
}

UiConfig ColumnConfig(bool rtl) {
  UiConfig config;
  config.themed_menu = true;
  config.list_menu = true;
  config.rtl = rtl;
  return config;
}

void OpenColumns(Harness& harness) {
  harness.Prepare(true);
  harness.Send(SetMenu{.root = ColumnMenu("")});
  harness.Send(OpenMenu{});
}

TEST(Menu, AListMovesBetweenItsCategoriesAndTheChoicesBesideThem) {
  for (const bool rtl : {false, true}) {
    const Direction inward = rtl ? Direction::kLeft : Direction::kRight;
    const Direction outward = rtl ? Direction::kRight : Direction::kLeft;
    Harness harness(ColumnConfig(rtl));
    OpenColumns(harness);
    harness.Send(MenuNavigate{.direction = Direction::kDown});
    EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
    EXPECT_EQ(harness.Snapshot()->menu.category, 0U);
    harness.Send(MenuNavigate{.direction = outward});
    EXPECT_TRUE(harness.Snapshot()->menu.open);
    EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
    harness.Send(MenuActivate{});
    EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
    EXPECT_EQ(harness.Snapshot()->menu.category, 1U);
    EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
    harness.Send(MenuNavigate{.direction = inward});
    EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{1});
    EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
    harness.Send(MenuNavigate{.direction = inward});
    EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{1});
    harness.Send(MenuNavigate{.direction = outward});
    EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
    EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
    EXPECT_EQ(harness.Snapshot()->menu.category, 1U);
  }
}

TEST(Menu, AListKeepsItsChoicesOpenAndBackClosesAllOfIt) {
  Harness harness(ColumnConfig(false));
  OpenColumns(harness);
  harness.Send(MenuPick{.index = 1});
  EXPECT_EQ(harness.Snapshot()->menu.category, 1U);
  harness.Send(MenuNavigate{.direction = Direction::kRight});
  harness.Send(MenuPick{.index = 0});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "audio.a");
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  harness.Send(MenuBack{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(OpenMenu{});
  EXPECT_EQ(harness.Snapshot()->menu.category, 0U);
}

TEST(Menu, APickInEitherColumnOfAListIsTakenFromThatColumn) {
  Harness harness(ColumnConfig(false));
  OpenColumns(harness);
  const auto root = harness.Snapshot()->menu.root;
  const auto presented = [&root](const MenuNode& node) {
    return std::shared_ptr<const MenuNode>(root, &node);
  };
  harness.Send(MenuPick{
      .index = 0, .presented_item = presented(root->children[0].children[0])});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "quality.a");
  EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{0});
  harness.Send(
      MenuPick{.index = 1, .presented_item = presented(root->children[1])});
  EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
  EXPECT_EQ(harness.Snapshot()->menu.category, 1U);
  EXPECT_EQ(Count<MenuChoice>(harness), 1U);
}

TEST(Menu, AListFollowsItsCategoryWhenTheItemsChange) {
  Harness harness(ColumnConfig(false));
  OpenColumns(harness);
  harness.Send(MenuPick{.index = 1});
  harness.Send(SetMenu{.root = ColumnMenu("picture")});
  EXPECT_EQ(harness.Snapshot()->menu.category, 2U);
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 2U);
  harness.Send(MenuNavigate{.direction = Direction::kRight});
  harness.Send(SetMenu{.root = ColumnMenu("")});
  EXPECT_EQ(harness.Snapshot()->menu.category, 1U);
  EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{1});
}

std::shared_ptr<const MenuNode> SegmentedMenu() {
  MenuNode page{.id = "picture",
                .label_key = "menu.picture",
                .kind = MenuItemKind::kSubmenu,
                .selected = false,
                .children = {},
                .label_args = {}};
  for (const auto& [id, group, selected] :
       {std::tuple{"row", "", false}, std::tuple{"a", "menu.codec", false},
        std::tuple{"b", "menu.codec", true},
        std::tuple{"c", "menu.codec", false}}) {
    page.children.push_back(MenuNode{.id = id,
                                     .label_key = "menu.literal",
                                     .kind = MenuItemKind::kChoice,
                                     .selected = selected,
                                     .children = {},
                                     .label_args = {},
                                     .video = std::nullopt,
                                     .group = group});
  }
  MenuNode root;
  root.children.push_back(std::move(page));
  return std::make_shared<const MenuNode>(std::move(root));
}

TEST(Menu, ASegmentIsOneLineThatLeftAndRightWalk) {
  UiConfig config;
  config.themed_menu = true;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(SetMenu{.root = SegmentedMenu()});
  harness.Send(OpenMenu{});
  harness.Send(MenuActivate{});
  const auto at = [&harness] { return harness.Snapshot()->menu.highlighted; };
  const auto go = [&harness](Direction direction) {
    harness.Send(MenuNavigate{.direction = direction});
  };
  go(Direction::kDown);
  EXPECT_EQ(at(), 2U);
  go(Direction::kRight);
  EXPECT_EQ(at(), 3U);
  go(Direction::kRight);
  EXPECT_EQ(at(), 3U);
  go(Direction::kLeft);
  go(Direction::kLeft);
  EXPECT_EQ(at(), 1U);
  go(Direction::kDown);
  EXPECT_EQ(at(), 0U);
  go(Direction::kUp);
  EXPECT_EQ(at(), 2U);
  go(Direction::kLeft);
  EXPECT_EQ(at(), 1U);
  go(Direction::kLeft);
  EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
}

MenuNode FlatSection(const std::string& id, std::vector<std::string> choices,
                     std::size_t chosen) {
  MenuNode node{.id = id,
                .label_key = "menu.literal",
                .kind = MenuItemKind::kSubmenu,
                .selected = false,
                .children = {},
                .label_args = {}};
  for (std::size_t index = 0; index < choices.size(); ++index) {
    node.children.push_back(MenuNode{.id = id + "." + choices[index],
                                     .label_key = "menu.literal",
                                     .kind = MenuItemKind::kChoice,
                                     .selected = index == chosen,
                                     .children = {},
                                     .label_args = {}});
  }
  return node;
}

std::shared_ptr<const MenuNode> FlatRoot(std::size_t audio_choices) {
  std::vector<std::string> audio = {"a", "b", "c"};
  audio.resize(audio_choices);
  MenuNode root;
  root.children.push_back(FlatSection("quality", {"auto", "high", "low"}, 1));
  root.children.push_back(FlatSection("audio", audio, 0));
  root.children.push_back(FlatSection("captions", {"off", "en", "es"}, 2));
  root.children.push_back(MenuNode{.id = "control:pip",
                                   .label_key = "control.pip",
                                   .kind = MenuItemKind::kChoice,
                                   .selected = false,
                                   .children = {},
                                   .label_args = {}});
  return std::make_shared<const MenuNode>(std::move(root));
}

UiConfig FlatConfig(FlatMenu kind, bool rtl) {
  UiConfig config;
  config.themed_menu = true;
  config.flat_menu = kind;
  config.rtl = rtl;
  return config;
}

void OpenFlat(Harness& harness, std::size_t audio_choices) {
  harness.Prepare(true);
  harness.Send(SetMenu{.root = FlatRoot(audio_choices)});
  harness.Send(OpenMenu{});
}

void ExpectAt(Harness& harness, const std::vector<std::uint32_t>& path,
              std::uint32_t highlighted) {
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_EQ(harness.Snapshot()->menu.path, path);
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, highlighted);
}

TEST(Menu, ASheetMovesAlongItsSectionsAndAcrossTheirChoices) {
  for (const bool rtl : {false, true}) {
    const Direction on = rtl ? Direction::kLeft : Direction::kRight;
    const Direction back = rtl ? Direction::kRight : Direction::kLeft;
    Harness harness(FlatConfig(FlatMenu::kSheet, rtl));
    OpenFlat(harness, 2);
    ExpectAt(harness, {0}, 1);
    harness.Send(MenuNavigate{.direction = on});
    ExpectAt(harness, {0}, 2);
    harness.Send(MenuNavigate{.direction = on});
    ExpectAt(harness, {1}, 0);
    harness.Send(MenuNavigate{.direction = back});
    ExpectAt(harness, {0}, 2);
    harness.Send(MenuNavigate{.direction = Direction::kDown});
    ExpectAt(harness, {1}, 0);
    harness.Send(MenuNavigate{.direction = Direction::kDown});
    ExpectAt(harness, {}, 2);
    harness.Send(MenuNavigate{.direction = Direction::kDown});
    ExpectAt(harness, {}, 3);
    harness.Send(MenuNavigate{.direction = on});
    ExpectAt(harness, {}, 3);
    harness.Send(MenuNavigate{.direction = Direction::kDown});
    ExpectAt(harness, {0}, 1);
    harness.Send(MenuNavigate{.direction = Direction::kUp});
    ExpectAt(harness, {}, 3);
  }
}

TEST(Menu, ADrawerStacksItsQualities) {
  Harness harness(FlatConfig(FlatMenu::kDrawer, false));
  OpenFlat(harness, 2);
  ExpectAt(harness, {0}, 1);
  harness.Send(MenuNavigate{.direction = Direction::kRight});
  ExpectAt(harness, {0}, 1);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {0}, 2);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {1}, 0);
  harness.Send(MenuNavigate{.direction = Direction::kUp});
  ExpectAt(harness, {0}, 2);
  harness.Send(MenuNavigate{.direction = Direction::kUp});
  harness.Send(MenuNavigate{.direction = Direction::kUp});
  harness.Send(MenuNavigate{.direction = Direction::kUp});
  ExpectAt(harness, {}, 3);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {0}, 0);
}

TEST(Menu, ASheetOpensAPageForALongTrackListAndBackReturnsToIt) {
  Harness harness(FlatConfig(FlatMenu::kSheet, false));
  OpenFlat(harness, 3);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {}, 1);
  harness.Send(MenuActivate{});
  ExpectAt(harness, {1}, 0);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {1}, 1);
  harness.Send(MenuActivate{});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "audio.b");
  ExpectAt(harness, {1}, 1);
  harness.Send(MenuBack{});
  ExpectAt(harness, {}, 1);
  harness.Send(MenuBack{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(Menu, ASheetTakesAPickFromAnySectionAndStaysOpen) {
  Harness harness(FlatConfig(FlatMenu::kSheet, false));
  OpenFlat(harness, 2);
  const auto root = harness.Snapshot()->menu.root;
  const auto presented = [&root](const MenuNode& node) {
    return std::shared_ptr<const MenuNode>(root, &node);
  };
  harness.Send(MenuPick{.index = 1, .presented_item = nullptr, .section = 1U});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "audio.b");
  ExpectAt(harness, {1}, 1);
  harness.Send(MenuPick{
      .index = 2, .presented_item = presented(root->children[0].children[2])});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "quality.low");
  ExpectAt(harness, {0}, 2);
  harness.Send(MenuBack{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(OpenMenu{});
  harness.Send(MenuPick{.index = 0, .presented_item = nullptr, .section = 7U});
  harness.Send(MenuPick{.index = 9, .presented_item = nullptr, .section = 0U});
  harness.Send(MenuPick{.index = 0, .presented_item = nullptr, .section = 2U});
  EXPECT_EQ(Count<MenuChoice>(harness), 2U);
  harness.Send(
      MenuPick{.index = 2, .presented_item = presented(root->children[2])});
  ExpectAt(harness, {2}, 2);
  harness.Send(MenuPick{.index = 0, .presented_item = nullptr, .section = 0U});
  ExpectAt(harness, {2}, 2);
  harness.Send(MenuPick{.index = 0});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "captions.off");
}

TEST(Menu, ASheetCloseButtonClosesItWhileASectionHasTheHighlight) {
  Harness harness(FlatConfig(FlatMenu::kSheet, false));
  OpenFlat(harness, 2);
  ExpectAt(harness, {0}, 1);
  const auto root = harness.Snapshot()->menu.root;
  harness.Send(OpenMenu{.presented_page = root});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(Menu, ASheetFollowsATrackListThatGrowsIntoAPage) {
  Harness harness(FlatConfig(FlatMenu::kSheet, false));
  OpenFlat(harness, 2);
  harness.Send(MenuNavigate{.direction = Direction::kDown});
  ExpectAt(harness, {1}, 0);
  harness.Send(SetMenu{.root = FlatRoot(3)});
  ExpectAt(harness, {}, 1);
  harness.Send(SetMenu{.root = FlatRoot(2)});
  ExpectAt(harness, {1}, 0);
}

TEST(Menu, AThemedMenuStaysOpenAfterAChoiceOnAPage) {
  UiConfig config;
  config.themed_menu = true;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Send(OpenMenu{});
  harness.Send(MenuPick{.index = 0});
  harness.Send(MenuPick{.index = 1});
  EXPECT_EQ(Count<MenuChoice>(harness), 1U);
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->menu.open);
  EXPECT_EQ(snapshot->menu.path, std::vector<std::uint32_t>{0});
  EXPECT_EQ(snapshot->menu.highlighted, 1U);
  harness.Send(OpenMenu{});
  ASSERT_FALSE(harness.Snapshot()->menu.open);
  MenuNode panel = *SampleMenu();
  panel.id = "chapters";
  panel.label_key = "menu.literal";
  harness.Send(OpenPluginPanel{
      .root = std::make_shared<const MenuNode>(std::move(panel))});
  harness.Send(MenuPick{.index = 0});
  harness.Send(MenuPick{.index = 1});
  EXPECT_EQ(Count<PluginChoice>(harness), 1U);
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(PluginPanel, SettingsRefreshKeepsThePageAndChoicesGoToItsOwner) {
  Harness harness;
  harness.Prepare(true);
  MenuNode page = *SampleMenu();
  page.id = "chapters";
  page.label_key = "menu.literal";
  page.children[0].children[1].id = "speed:2";
  const auto root = std::make_shared<const MenuNode>(std::move(page));
  harness.Send(OpenPluginPanel{.root = root});
  harness.Send(MenuPick{.index = 0});
  const auto settings = SampleMenu();
  harness.Send(SetMenu{.root = settings});
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->menu.plugin);
  EXPECT_EQ(snapshot->menu.root, root);
  EXPECT_EQ(snapshot->menu.path, std::vector<std::uint32_t>{0});
  EXPECT_EQ(Find(*snapshot, ControlId::kSettings)->expanded, false);
  harness.Send(MenuPick{.index = 1});
  ASSERT_EQ(Count<PluginChoice>(harness), 1U);
  EXPECT_EQ(LastOf<PluginChoice>(harness)->panel_id, "chapters");
  EXPECT_EQ(LastOf<PluginChoice>(harness)->item_id, "speed:2");
  EXPECT_EQ(Count<MenuChoice>(harness), 0U);
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(OpenMenu{});
  EXPECT_EQ(harness.Snapshot()->menu.root, settings);
  EXPECT_FALSE(harness.Snapshot()->menu.plugin);
}

TEST(PluginPanel, AnAdClosesThePanelAndBlocksOpeningAndPicking) {
  Harness harness;
  harness.Prepare(true);
  MenuNode page = *SampleMenu();
  page.id = "chapters";
  page.label_key = "menu.literal";
  const OpenPluginPanel show{
      .root = std::make_shared<const MenuNode>(std::move(page))};
  harness.Send(show);
  ASSERT_TRUE(harness.Snapshot()->menu.open);
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kProvider, .skippable = false});
  harness.Send(show);
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(MenuPick{.index = 1});
  EXPECT_EQ(Count<PluginChoice>(harness), 0U);
  harness.Send(AdBreakEnded{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(show);
  harness.Send(MenuPick{.index = 1});
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  ASSERT_EQ(Count<PluginChoice>(harness), 1U);
  harness.Send(Back{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(PluginPanel, UpdatingAToggleKeepsItsPageAndHighlightedItem) {
  Harness harness;
  harness.Prepare(true);
  MenuNode page = *SampleMenu();
  page.id = "chapters";
  page.label_key = "menu.literal";
  page.children[0].children[1].kind = MenuItemKind::kToggle;
  harness.Send(OpenPluginPanel{.root = std::make_shared<const MenuNode>(page)});
  harness.Send(MenuPick{.index = 0});
  harness.Send(MenuPick{.index = 1});
  ASSERT_EQ(Count<PluginChoice>(harness), 1U);
  page.children[0].children[1].selected = true;
  std::swap(page.children[0].children[0], page.children[0].children[1]);
  std::swap(page.children[0], page.children[1]);
  const auto updated = std::make_shared<const MenuNode>(std::move(page));
  harness.Send(OpenPluginPanel{.root = updated});
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->menu.open);
  EXPECT_EQ(snapshot->menu.root, updated);
  EXPECT_EQ(snapshot->menu.path, std::vector<std::uint32_t>{1});
  EXPECT_EQ(snapshot->menu.highlighted, 0U);
  EXPECT_TRUE(snapshot->menu.root->children[1].children[0].selected);
}

TEST(PluginPanel, LeavingPictureInPictureDoesNotRestoreAPanel) {
  Harness harness;
  harness.Prepare(true);
  MenuNode page = *SampleMenu();
  page.id = "chapters";
  page.label_key = "menu.literal";
  const OpenPluginPanel show{
      .root = std::make_shared<const MenuNode>(std::move(page))};
  harness.Send(show);
  harness.Send(OpenMenu{});
  ASSERT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(show);
  ASSERT_TRUE(harness.Snapshot()->menu.plugin);
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  harness.Send(show);
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(Menu, TogglesStayOpen) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(Navigate{.direction = Direction::kDown});
  harness.Send(ActivateFocused{});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "captions");
  EXPECT_TRUE(harness.Snapshot()->menu.open);
}

TEST(Menu, PickingASubmenuRowEntersItAndPickingAChoiceNotifiesTheApp) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(MenuPick{.index = 0});
  EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{0});
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 0U);
  harness.Send(MenuPick{.index = 1});
  ASSERT_EQ(Count<MenuChoice>(harness), 1U);
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "quality.1080");
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(Menu, PickingAToggleKeepsTheMenuOpenAndHighlightsTheRow) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(MenuPick{.index = 1});
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "captions");
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
}

TEST(Menu, PickingOutsideTheRowsOrWithTheMenuClosedDoesNothing) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(MenuPick{.index = 0});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  EXPECT_EQ(Count<MenuChoice>(harness), 0U);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(MenuPick{.index = 9});
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
  EXPECT_EQ(Count<MenuChoice>(harness), 0U);
}

std::shared_ptr<const MenuNode> MenuWithAudioFirst() {
  MenuNode root = *SampleMenu();
  MenuNode audio{.id = "audio",
                 .label_key = "menu.audio",
                 .kind = MenuItemKind::kSubmenu,
                 .selected = false,
                 .children = {},
                 .label_args = {}};
  audio.children.push_back(MenuNode{.id = "audio.en",
                                    .label_key = "menu.literal",
                                    .kind = MenuItemKind::kChoice,
                                    .selected = true,
                                    .children = {},
                                    .label_args = {}});
  root.children.insert(root.children.begin(), std::move(audio));
  return std::make_shared<const MenuNode>(std::move(root));
}

TEST(Menu, TheHighlightStaysOnItsItemWhenItemsArriveBeforeIt) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(Navigate{.direction = Direction::kUp});
  ASSERT_EQ(harness.Snapshot()->menu.highlighted, 1U);
  harness.Send(SetMenu{.root = MenuWithAudioFirst()});
  EXPECT_TRUE(harness.Snapshot()->menu.open);
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 2U);
  harness.Send(ActivateFocused{});
  ASSERT_EQ(Count<MenuChoice>(harness), 1U);
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "captions");
}

TEST(Menu, AnOpenSubmenuStaysOpenWhenItemsArriveBeforeIt) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(Navigate{.direction = Direction::kDown});
  harness.Send(SetMenu{.root = MenuWithAudioFirst()});
  EXPECT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{1});
  EXPECT_EQ(harness.Snapshot()->menu.highlighted, 1U);
  harness.Send(ActivateFocused{});
  ASSERT_EQ(Count<MenuChoice>(harness), 1U);
  EXPECT_EQ(LastOf<MenuChoice>(harness)->item_id, "quality.1080");
}

TEST(Menu, AnOpenSubmenuClosesWhenItsItemGoes) {
  Harness harness;
  harness.Send(SetMenu{.root = MenuWithAudioFirst()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(Navigate{.direction = Direction::kRight});
  ASSERT_EQ(harness.Snapshot()->menu.path, std::vector<std::uint32_t>{0});
  harness.Send(SetMenu{.root = SampleMenu()});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(Menu, RightToLeftMirrorsSubmenuNavigation) {
  UiConfig config;
  config.rtl = true;
  for (const bool mirror : {false, true}) {
    config.mirror_control_bar = mirror;
    Harness harness(config);
    harness.Send(SetMenu{.root = SampleMenu()});
    harness.Prepare(true);
    harness.Send(Activate{.id = ControlId::kSettings});
    harness.Send(Navigate{.direction = Direction::kLeft});
    EXPECT_EQ(harness.Snapshot()->menu.path.size(), 1U);
    harness.Send(Navigate{.direction = Direction::kRight});
    EXPECT_TRUE(harness.Snapshot()->menu.path.empty());
    EXPECT_TRUE(harness.Snapshot()->menu.open);
    harness.Send(Navigate{.direction = Direction::kRight});
    EXPECT_FALSE(harness.Snapshot()->menu.open);
  }
}

TEST(Menu, ThereIsNoSettingsButtonWithoutAMenu) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kSettings)->visible);
  harness.Send(OpenMenu{});
  EXPECT_FALSE(harness.Snapshot()->menu.open);
}

TEST(AdMode, ClosesTheMenuAndHidesWhatItReduces) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(Activate{.id = ControlId::kSettings});
  ASSERT_TRUE(harness.Snapshot()->menu.open);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = true});
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->menu.open);
  EXPECT_TRUE(snapshot->modes.ad_active);
  EXPECT_FALSE(Find(*snapshot, ControlId::kSeekBar)->visible);
  EXPECT_FALSE(Find(*snapshot, ControlId::kSettings)->visible);
  EXPECT_TRUE(Find(*snapshot, ControlId::kSkipAd)->visible);
  EXPECT_FALSE(Find(*snapshot, ControlId::kSkipAd)->enabled);
  EXPECT_EQ(snapshot->announcements.queue.back().key, "announce.ad_started");
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kSeekBar});
  harness.Send(Activate{.id = ControlId::kSettings});
  harness.Send(SeekSteps{.steps = 1});
  harness.Send(SeekToFraction{.fraction = 0.5});
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(OpenMenu{});
  harness.Send(Activate{.id = ControlId::kSkipAd});
  EXPECT_TRUE(harness.Effects().empty());
  harness.Send(AdSkipAvailable{});
  EXPECT_TRUE(Find(*harness.Snapshot(), ControlId::kSkipAd)->enabled);
  harness.Send(Activate{.id = ControlId::kSkipAd});
  EXPECT_EQ(Count<SkipAdRequested>(harness), 1U);
  harness.Send(AdBreakEnded{});
  snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.ad_active);
  EXPECT_TRUE(Find(*snapshot, ControlId::kSeekBar)->visible);
}

TEST(AdMode, FocusMovesToTheSkipControlWhenItBecomesAvailable) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = true});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
  harness.Send(AdSkipAvailable{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kSkipAd);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
}

void BeginSkippableAd(Harness& harness) {
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = true});
}

TEST(AdMode, FocusStaysWhereTheViewerMovedItDuringABreak) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  BeginSkippableAd(harness);
  harness.Send(AdSkipAvailable{});
  harness.Send(FocusControl{.id = ControlId::kMute});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kMute);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kMute);
}

TEST(AdMode, FocusReturnsPastEveryAdOfAPod) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  BeginSkippableAd(harness);
  harness.Send(AdSkipAvailable{});
  BeginSkippableAd(harness);
  ASSERT_NE(harness.Snapshot()->focus.target, ControlId::kSkipAd);
  harness.Send(AdSkipAvailable{});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kSkipAd);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
}

TEST(AdMode, FocusReturnsToAControlTheBreakHid) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(FocusControl{.id = ControlId::kSeekBar});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kSeekBar);
  BeginSkippableAd(harness);
  ASSERT_NE(harness.Snapshot()->focus.target, ControlId::kSeekBar);
  harness.Send(AdSkipAvailable{});
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kSeekBar);
}

TEST(AdMode, FocusReturnsAfterTheViewerTabsToTheSkipControl) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(FocusControl{.id = ControlId::kPlayPause});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
  BeginSkippableAd(harness);
  harness.Send(FocusControl{.id = ControlId::kMute});
  harness.Send(AdSkipAvailable{});
  harness.Send(FocusControl{.id = ControlId::kFullscreen});
  harness.Send(FocusControl{.id = ControlId::kSkipAd});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kSkipAd);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
}

TEST(AdMode, HiddenControlsRememberWhereFocusWasBeforeTheBreak) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  BeginSkippableAd(harness);
  harness.Send(AdSkipAvailable{});
  harness.AdvanceMillis(3000);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(harness.Snapshot()->focus.restore, ControlId::kPlayPause);
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
}

TEST(AdMode, LearnMoreIsOfferedOnlyWhenTheUiOwnsAnAdWithAClickThrough) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kAdLearnMore)->visible);
  harness.Send(OpenAdClickThrough{});
  harness.Send(Activate{.id = ControlId::kAdLearnMore});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 0U);

  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kUi, .click_through = true});
  const ControlView* learn_more =
      Find(*harness.Snapshot(), ControlId::kAdLearnMore);
  EXPECT_TRUE(learn_more->visible);
  EXPECT_TRUE(learn_more->enabled);
  EXPECT_TRUE(learn_more->focusable);
  EXPECT_EQ(learn_more->slot, Slot::kLeading);
  EXPECT_EQ(learn_more->label_key, "control.ad_learn_more");
  EXPECT_EQ(learn_more->icon_token, "icon.open_external");
  harness.Send(Activate{.id = ControlId::kAdLearnMore});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 1U);
  harness.Send(OpenAdClickThrough{});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 2U);
  EXPECT_TRUE(harness.Snapshot()->modes.ad_active);

  harness.ClearEffects();
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kUi, .click_through = false});
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kAdLearnMore)->visible);
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kProvider, .click_through = true});
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kAdLearnMore)->visible);
  harness.Send(OpenAdClickThrough{});
  harness.Send(Activate{.id = ControlId::kAdLearnMore});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 0U);

  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kUi, .click_through = true});
  harness.Send(AdBreakEnded{});
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kAdLearnMore)->visible);
  harness.Send(OpenAdClickThrough{});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 0U);
}

TEST(AdMode, LearnMoreSurvivesEveryUpdateWithinTheAd) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdBreakStarted{
      .owner = AdInputOwner::kUi, .skippable = true, .click_through = true});
  harness.Send(AdPlaybackStarted{});
  harness.Send(AdCountdownChanged{.remaining_seconds = 3});
  harness.Send(AdBufferingStarted{});
  harness.Send(AdBufferingEnded{});
  harness.Send(AdPlaybackPaused{});
  harness.Send(AdPlaybackResumed{});
  harness.Send(AdSkipAvailable{});
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(Find(*snapshot, ControlId::kAdLearnMore)->enabled);
  EXPECT_TRUE(Find(*snapshot, ControlId::kSkipAd)->enabled);
  EXPECT_EQ(snapshot->modes.ad_phase, AdPhase::kPlaying);
  EXPECT_EQ(snapshot->modes.ad_countdown_seconds, 3);
}

TEST(AdMode, KeyboardReachesLearnMoreUnderEveryShortcutSetting) {
  for (const AdKeyboardShortcuts shortcuts :
       {AdKeyboardShortcuts::kNone, AdKeyboardShortcuts::kMediaKeysOnly,
        AdKeyboardShortcuts::kAll}) {
    UiConfig config;
    config.ads_keyboard_shortcuts = shortcuts;
    Harness harness(config);
    harness.Prepare(true);
    harness.Send(
        AdBreakStarted{.owner = AdInputOwner::kUi, .click_through = true});
    harness.ClearEffects();
    for (int presses = 0; presses < 8 && harness.Snapshot()->focus.target !=
                                             ControlId::kAdLearnMore;
         ++presses) {
      harness.Send(KeyboardInput{FocusTraverse{.backward = false}});
    }
    ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kAdLearnMore);
    harness.Send(KeyboardInput{.intent = *KeyToIntent("Escape")});
    EXPECT_EQ(Count<AdClickThroughRequested>(harness), 0U);
    harness.Send(KeyboardInput{ActivateFocused{}});
    EXPECT_EQ(Count<AdClickThroughRequested>(harness), 1U);
    EXPECT_TRUE(harness.Snapshot()->modes.ad_active);
  }
}

TEST(AdMode, FocusLeavesLearnMoreWhenTheNextAdHasNoClickThrough) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi,
                              .pod_index = 1,
                              .pod_size = 2,
                              .click_through = true});
  harness.Send(FocusControl{.id = ControlId::kAdLearnMore});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kAdLearnMore);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi,
                              .pod_index = 2,
                              .pod_size = 2,
                              .click_through = false});
  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->focus.target.has_value());
  EXPECT_NE(snapshot->focus.target, ControlId::kAdLearnMore);
  EXPECT_TRUE(Find(*snapshot, *snapshot->focus.target)->focusable);
  EXPECT_TRUE(CheckInvariants(harness.State(), TvConfig()).empty());
}

TEST(AdMode, HidingLearnMoreByNameRemovesItAndItsIntent) {
  UiConfig config;
  config.hidden_controls = {"ad_learn_more"};
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kUi, .click_through = true});
  EXPECT_EQ(Find(*harness.Snapshot(), ControlId::kAdLearnMore), nullptr);
  harness.Send(OpenAdClickThrough{});
  harness.Send(Activate{.id = ControlId::kAdLearnMore});
  EXPECT_EQ(Count<AdClickThroughRequested>(harness), 0U);
}

TEST(AdMode, ProviderOwnsAdAreaWhileTheBandRemainsInteractive) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kProvider, .skippable = false});
  harness.ClearEffects();
  harness.Send(TogglePlay{});
  harness.Send(ToggleMute{});
  harness.Send(Activate{.id = ControlId::kPlayPause});
  EXPECT_FALSE(harness.Effects().empty());
  const auto snapshot = harness.Snapshot();
  EXPECT_TRUE(Find(*snapshot, ControlId::kPlayPause)->enabled);
  harness.Send(Back{});
  EXPECT_FALSE(ChromeShown(harness));
}

TEST(AdMode, KeyboardShortcutSettingAppliesToEveryValue) {
  const std::array<std::tuple<AdKeyboardShortcuts, bool, bool>, 3> cases{{
      {AdKeyboardShortcuts::kNone, false, false},
      {AdKeyboardShortcuts::kMediaKeysOnly, true, false},
      {AdKeyboardShortcuts::kAll, true, true},
  }};
  for (const auto& [shortcuts, allows_media_keys, allows_all_shortcuts] :
       cases) {
    UiConfig config;
    config.ads_keyboard_shortcuts = shortcuts;
    Harness harness(config);
    harness.Prepare(true);
    harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("Space")});
    EXPECT_EQ(Count<AdPauseRequested>(harness), allows_media_keys);
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("m")});
    EXPECT_EQ(Count<PlayerSetMuted>(harness), allows_media_keys);
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("f")});
    EXPECT_EQ(Count<RequestPresentation>(harness), allows_all_shortcuts);
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("c")});
    EXPECT_EQ(Count<PlayerToggleCaptions>(harness), allows_all_shortcuts);
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("ArrowRight")});
    EXPECT_TRUE(harness.Effects().empty());
    harness.ClearEffects();
    harness.Send(KeyboardInput{.intent = *KeyToIntent("Escape")});
    EXPECT_TRUE(harness.Effects().empty());
    EXPECT_TRUE(harness.Snapshot()->modes.ad_active);
  }
}

TEST(AdMode, EscapeOnlyLeavesFullscreenAndNeverLeavesTheAd) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  harness.ClearEffects();
  harness.Send(KeyboardInput{.intent = *KeyToIntent("Escape")});
  ASSERT_EQ(Count<RequestPresentation>(harness), 1U);
  EXPECT_EQ(LastOf<RequestPresentation>(harness)->mode,
            PresentationMode::kInline);
  EXPECT_TRUE(harness.Snapshot()->modes.ad_active);
}

TEST(AdMode, FocusedSkipControlRemainsKeyboardActivatable) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = true});
  harness.Send(AdSkipAvailable{});
  harness.Send(FocusControl{.id = ControlId::kSkipAd});
  harness.ClearEffects();
  harness.Send(KeyboardInput{.intent = *KeyToIntent("Enter")});
  EXPECT_EQ(Count<SkipAdRequested>(harness), 1U);
}

TEST(AdMode, ProviderOwnedSkipIsNeverVisibleOrActivatable) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi,
                              .skippable = true,
                              .provider_owns_skip = true});
  harness.Send(AdSkipAvailable{});
  EXPECT_FALSE(Find(*harness.Snapshot(), ControlId::kSkipAd)->visible);
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kSkipAd});
  harness.Send(SkipAd{});
  EXPECT_EQ(Count<SkipAdRequested>(harness), 0U);
}

TEST(AdMode, PlaybackEventsMoveThroughTheAdLifecycleStates) {
  Harness harness;
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi});
  EXPECT_EQ(harness.Snapshot()->modes.ad_phase, AdPhase::kLoading);
  harness.Send(AdPlaybackStarted{});
  EXPECT_EQ(harness.Snapshot()->modes.ad_phase, AdPhase::kPlaying);
  harness.Send(AdPlaybackPaused{});
  EXPECT_EQ(harness.Snapshot()->modes.ad_phase, AdPhase::kPaused);
  harness.Send(AdBufferingStarted{});
  EXPECT_EQ(harness.Snapshot()->modes.ad_phase, AdPhase::kBuffering);
  harness.Send(AdBufferingEnded{});
  EXPECT_EQ(harness.Snapshot()->modes.ad_phase, AdPhase::kPlaying);
}

TEST(Focus, DirectionsWakeTheChromeAndMoveFocusOnTv) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.AdvanceMillis(3000);
  ASSERT_FALSE(ChromeShown(harness));
  harness.Send(Navigate{.direction = Direction::kRight});
  auto snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->modes.chrome_visible);
  EXPECT_EQ(snapshot->focus.target, ControlId::kPlayPause);
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kMute);
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kVolume);
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
  harness.Send(Navigate{.direction = Direction::kRight});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
  harness.Send(Navigate{.direction = Direction::kUp});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kSeekBar);
  harness.Send(Navigate{.direction = Direction::kDown});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
}

TEST(Focus, LiveBarDirectionKeepsTheTargetAndChangesItsPhysicalNeighbour) {
  UiConfig config = TvConfig();
  config.rtl = true;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(FocusControl{.id = ControlId::kPlayPause});
  harness.Send(Navigate{.direction = Direction::kLeft});
  const auto mirrored = harness.Snapshot();
  ASSERT_EQ(mirrored->focus.target, ControlId::kMute);
  EXPECT_TRUE(mirrored->modes.control_bar_rtl);

  config.mirror_control_bar = false;
  harness.Machine().SetConfig(config);
  const auto menus_only = harness.Snapshot();
  EXPECT_TRUE(menus_only->modes.rtl);
  EXPECT_FALSE(menus_only->modes.control_bar_rtl);
  EXPECT_GT(menus_only->focus.version, mirrored->focus.version);
  EXPECT_EQ(menus_only->focus.target, ControlId::kMute);
  harness.Send(Navigate{.direction = Direction::kLeft});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kPlayPause);
}

TEST(Seeking, PhysicalArrowsFollowTheBarAndLogicalShortcutsKeepTheirMeaning) {
  for (const bool rtl : {false, true}) {
    for (const bool mirror : {false, true}) {
      UiConfig config;
      config.rtl = rtl;
      config.mirror_control_bar = mirror;
      Harness harness(config);
      harness.Prepare(true);
      const Direction forward =
          rtl && mirror ? Direction::kLeft : Direction::kRight;
      harness.Send(Navigate{.direction = forward});
      ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
      EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 5'000'000);
      harness.Send(FocusControl{.id = ControlId::kSeekBar});
      harness.ClearEffects();
      harness.Send(Navigate{.direction = forward});
      ASSERT_NE(LastOf<PlayerSeek>(harness), nullptr);
      EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 10'000'000);
      harness.Send(*KeyToIntent("l"));
      EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 20'000'000);
    }
  }
}

TEST(Focus, SlidersConsumeTheirOwnAxis) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kUp});
  harness.Send(Navigate{.direction = Direction::kUp});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kSeekBar);
  harness.ClearEffects();
  harness.Send(Navigate{.direction = Direction::kRight});
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 5'000'000);
  harness.Send(Navigate{.direction = Direction::kDown});
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(Navigate{.direction = Direction::kRight});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kVolume);
  harness.ClearEffects();
  harness.Send(Navigate{.direction = Direction::kDown});
  ASSERT_EQ(Count<PlayerSetVolume>(harness), 1U);
  EXPECT_EQ(LastOf<PlayerSetVolume>(harness)->volume, 0.95);
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kVolume);
}

TEST(Focus, ReturnsToTheRestoreTargetWhenTheChromeReappears) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(Navigate{.direction = Direction::kRight});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kMute);
  harness.AdvanceMillis(3000);
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->focus.target.has_value());
  EXPECT_EQ(snapshot->focus.restore, ControlId::kMute);
  harness.Send(Navigate{.direction = Direction::kLeft});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kMute);
}

TEST(Focus, APlatformFocusChangeIsAcceptedOnlyForFocusableControls) {
  Harness harness(TvConfig());
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(FocusControl{.id = ControlId::kFullscreen});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
  harness.Send(FocusControl{.id = ControlId::kSkipAd});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
}

TEST(Focus, ABecomingHiddenControlPassesFocusToItsNeighbour) {
  Harness harness(TvConfig());
  harness.Send(RegisterControl{.name = "cast",
                               .label_key = "app.cast",
                               .icon_token = "app.icon_cast",
                               .slot = Slot::kTrailing});
  harness.Prepare(true);
  harness.Send(Navigate{.direction = Direction::kRight});
  harness.Send(FocusControl{.id = ControlId::kFirstCustom});
  ASSERT_EQ(harness.Snapshot()->focus.target, ControlId::kFirstCustom);
  harness.Send(UpdateControl{.name = "cast",
                             .visible = false,
                             .enabled = std::nullopt,
                             .pressed = std::nullopt});
  EXPECT_EQ(harness.Snapshot()->focus.target, ControlId::kFullscreen);
}

TEST(CustomControls, ABuiltInNameIsNotRegistered) {
  Harness harness;
  for (const std::string_view name :
       {"seek_bar", "play_pause", "mute", "volume", "settings", "fullscreen",
        "skip_ad", "live", "ad_learn_more"}) {
    EXPECT_TRUE(IsBuiltInControlName(name)) << name;
    harness.Send(RegisterControl{.name = std::string(name),
                                 .label_key = "app.label",
                                 .icon_token = "app.icon",
                                 .slot = Slot::kTrailing});
  }
  EXPECT_FALSE(IsBuiltInControlName("cast"));
  EXPECT_FALSE(IsBuiltInControlName(""));
  harness.Prepare(true);
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kFirstCustom), nullptr);
  EXPECT_EQ(snapshot->controls.controls.size(), 10U);
}

TEST(CustomControls, RegistrationStopsAtTheLimit) {
  Harness harness;
  for (std::size_t index = 0; index <= kMaxCustomControls; ++index) {
    harness.Send(RegisterControl{.name = "app_" + std::to_string(index),
                                 .label_key = "app.label",
                                 .icon_token = "app.icon",
                                 .slot = Slot::kTrailing});
  }
  harness.Prepare(true);
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(snapshot->controls.controls.size(), 10U + kMaxCustomControls);
  const auto last = static_cast<ControlId>(
      static_cast<std::uint16_t>(ControlId::kFirstCustom) + kMaxCustomControls -
      1U);
  const ControlView* final_control = Find(*snapshot, last);
  ASSERT_NE(final_control, nullptr);
  EXPECT_EQ(final_control->name,
            "app_" + std::to_string(kMaxCustomControls - 1U));
  const auto beyond = static_cast<ControlId>(
      static_cast<std::uint16_t>(ControlId::kFirstCustom) + kMaxCustomControls);
  EXPECT_EQ(Find(*snapshot, beyond), nullptr);
}

TEST(CustomControls, JoinTheModelAndEmitCustomActions) {
  Harness harness;
  harness.Send(RegisterControl{.name = "cast",
                               .label_key = "app.cast",
                               .icon_token = "app.icon_cast",
                               .slot = Slot::kLeading});
  harness.Send(RegisterControl{.name = "cast",
                               .label_key = "app.other",
                               .icon_token = "x",
                               .slot = Slot::kLeading});
  harness.Prepare(true);
  const auto snapshot = harness.Snapshot();
  const ControlView* cast = Find(*snapshot, ControlId::kFirstCustom);
  ASSERT_NE(cast, nullptr);
  EXPECT_EQ(cast->kind, ControlKind::kCustom);
  EXPECT_EQ(cast->label_key, "app.cast");
  EXPECT_TRUE(cast->focusable);
  EXPECT_EQ(snapshot->controls.controls.size(), 11U);
  harness.Send(Activate{.id = ControlId::kFirstCustom});
  ASSERT_EQ(Count<CustomAction>(harness), 1U);
  EXPECT_EQ(LastOf<CustomAction>(harness)->name, "cast");
  harness.Send(UpdateControl{.name = "cast",
                             .visible = std::nullopt,
                             .enabled = false,
                             .pressed = true});
  const ControlView* updated =
      Find(*harness.Snapshot(), ControlId::kFirstCustom);
  EXPECT_FALSE(updated->enabled);
  EXPECT_EQ(updated->pressed, std::optional<bool>(true));
  harness.Send(Activate{.id = ControlId::kFirstCustom});
  EXPECT_EQ(Count<CustomAction>(harness), 1U);
}

TEST(Settings, HiddenControlsLeaveTheModelAndOrderIsApplied) {
  UiConfig config;
  config.hidden_controls = {"mute"};
  config.control_order = {"volume", "play_pause"};
  Harness harness(config);
  harness.Prepare(true);
  std::vector<std::string> leading;
  for (const ControlView& control : harness.Snapshot()->controls.controls) {
    if (control.slot == Slot::kLeading) {
      leading.push_back(control.name);
    }
  }
  EXPECT_EQ(leading, (std::vector<std::string>{"volume", "play_pause", "live",
                                               "ad_learn_more"}));
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kMute});
  EXPECT_TRUE(harness.Effects().empty());
}

TEST(Keyboard, TheMapIsDataSharedByRenderers) {
  const auto toggle = KeyToIntent("Space");
  ASSERT_TRUE(toggle.has_value());
  EXPECT_TRUE(std::holds_alternative<TogglePlay>(*toggle));
  EXPECT_TRUE(std::holds_alternative<TogglePlay>(*KeyToIntent("k")));
  EXPECT_TRUE(std::holds_alternative<ToggleMute>(*KeyToIntent("m")));
  EXPECT_TRUE(std::holds_alternative<ToggleFullscreen>(*KeyToIntent("f")));
  EXPECT_TRUE(std::holds_alternative<ToggleCaptions>(*KeyToIntent("c")));
  EXPECT_FALSE(KeyToIntent("x").has_value());
  std::set<std::string_view> keys;
  for (const KeyBinding& binding : kKeyboardMap) {
    keys.insert(binding.key);
  }
  EXPECT_EQ(keys.size(), kKeyboardMap.size());
}

TEST(Keyboard, DesktopArrowsSeekAndChangeTheVolume) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(*KeyToIntent("ArrowRight"));
  ASSERT_EQ(Count<PlayerSeek>(harness), 1U);
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 5'000'000);
  harness.Send(*KeyToIntent("j"));
  EXPECT_EQ(LastOf<PlayerSeek>(harness)->position_us, 0);
  harness.Send(*KeyToIntent("ArrowDown"));
  ASSERT_EQ(Count<PlayerSetVolume>(harness), 1U);
  EXPECT_EQ(LastOf<PlayerSetVolume>(harness)->volume, 0.95);
  harness.Send(*KeyToIntent("ArrowUp"));
  EXPECT_EQ(LastOf<PlayerSetVolume>(harness)->volume, 1.0);
  harness.Send(*KeyToIntent("Space"));
  EXPECT_EQ(Count<PlayerPause>(harness), 1U);
}

TEST(Keyboard, ToggleCaptionsAsksThePlayerWithoutChangingTheMedia) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  const bool paused = harness.State().media.paused;
  harness.Send(ToggleCaptions{});
  EXPECT_EQ(Count<PlayerToggleCaptions>(harness), 1U);
  EXPECT_EQ(harness.State().media.paused, paused);
  harness.Send(*KeyToIntent("c"));
  EXPECT_EQ(Count<PlayerToggleCaptions>(harness), 2U);
}

TEST(Keyboard, ToggleCaptionsIsIgnoredWhileInPictureInPicture) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
  harness.ClearEffects();
  harness.Send(ToggleCaptions{});
  EXPECT_EQ(Count<PlayerToggleCaptions>(harness), 0U);
}

TEST(Keyboard, UnmutingByVolumeUnmutes) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ToggleMute{});
  EXPECT_TRUE(harness.State().media.muted);
  harness.Send(SetVolume{.volume = 0.5});
  EXPECT_FALSE(harness.State().media.muted);
  EXPECT_EQ(LastOf<PlayerSetMuted>(harness)->muted, false);
}

TEST(Volume, TheMuteIconFollowsTheAudibleLevel) {
  Harness harness;
  harness.Prepare(true);
  const auto expect_mute = [&harness](std::string_view icon, bool pressed) {
    const auto snapshot = harness.Snapshot();
    const ControlView* mute = Find(*snapshot, ControlId::kMute);
    ASSERT_NE(mute, nullptr);
    EXPECT_EQ(mute->icon_token, icon);
    EXPECT_EQ(mute->pressed, pressed);
  };
  expect_mute("icon.volume_on", false);
  harness.Send(SetVolume{.volume = 0.5});
  expect_mute("icon.volume_on", false);
  harness.Send(SetVolume{.volume = 0.499});
  expect_mute("icon.volume_low", false);
  harness.Send(SetVolume{.volume = 0});
  expect_mute("icon.volume_off", true);
  harness.Send(SetVolume{.volume = 0.8});
  harness.Send(ToggleMute{});
  expect_mute("icon.volume_off", true);
}

TEST(Volume, UnmutingASilentPlayerRestoresHalfVolume) {
  for (const double silent : {0.0, 0.049}) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(SetVolume{.volume = silent});
    harness.Send(ToggleMute{});
    if (silent > 0) {
      EXPECT_TRUE(harness.State().media.muted);
      harness.Send(ToggleMute{});
    }
    EXPECT_FALSE(harness.State().media.muted);
    EXPECT_EQ(harness.State().media.volume, 0.5);
    EXPECT_EQ(LastOf<PlayerSetVolume>(harness)->volume, 0.5);
  }
}

TEST(Volume, UnmutingAnAudiblePlayerKeepsItsLevel) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(SetVolume{.volume = 0.05});
  harness.Send(ToggleMute{});
  harness.ClearEffects();
  harness.Send(ToggleMute{});
  EXPECT_FALSE(harness.State().media.muted);
  EXPECT_EQ(harness.State().media.volume, 0.05);
  EXPECT_EQ(Count<PlayerSetVolume>(harness), 0U);
  EXPECT_EQ(Count<PlayerSetMuted>(harness), 1U);
}

TEST(Presentation, FullscreenIsRequestedAndConfirmedByTheEngine) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ToggleFullscreen{});
  ASSERT_EQ(Count<RequestPresentation>(harness), 1U);
  EXPECT_EQ(LastOf<RequestPresentation>(harness)->mode,
            PresentationMode::kFullscreen);
  EXPECT_EQ(harness.Snapshot()->modes.presentation, PresentationMode::kInline);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  const auto snapshot = harness.Snapshot();
  EXPECT_EQ(Find(*snapshot, ControlId::kFullscreen)->pressed,
            std::optional<bool>(true));
  harness.Send(ToggleFullscreen{});
  EXPECT_EQ(LastOf<RequestPresentation>(harness)->mode,
            PresentationMode::kInline);
}

void EnterPictureInPicture(Harness& harness) {
  harness.Send(
      PresentationChanged{.mode = PresentationMode::kPictureInPicture});
}

std::size_t PipRequests(const Harness& harness) {
  std::size_t count = 0;
  for (const SequencedEffect& sequenced : harness.Effects()) {
    const auto* request = std::get_if<RequestPresentation>(&sequenced.effect);
    if (request != nullptr &&
        request->mode == PresentationMode::kPictureInPicture) {
      ++count;
    }
  }
  return count;
}

class PipFromMode : public testing::TestWithParam<PresentationMode> {};

TEST_P(PipFromMode, ExitRestoresTheExactPreviousMode) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PresentationChanged{.mode = GetParam()});
  EnterPictureInPicture(harness);
  EXPECT_EQ(harness.Snapshot()->modes.pip_restore, GetParam());
  harness.ClearEffects();
  harness.Send(TogglePip{});
  ASSERT_EQ(Count<RequestPresentation>(harness), 1U);
  EXPECT_EQ(LastOf<RequestPresentation>(harness)->mode, GetParam());
  harness.Send(PresentationChanged{.mode = GetParam()});
  EXPECT_EQ(harness.Snapshot()->modes.presentation, GetParam());
  EXPECT_EQ(Count<RequestPresentation>(harness), 1U);
}

TEST_P(PipFromMode, ANativeExitToInlineStillRestoresThePreviousMode) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PresentationChanged{.mode = GetParam()});
  EnterPictureInPicture(harness);
  harness.ClearEffects();
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_EQ(harness.Snapshot()->modes.presentation, GetParam());
  EXPECT_EQ(Count<RequestPresentation>(harness),
            GetParam() == PresentationMode::kFullscreen ? 1U : 0U);
  EXPECT_TRUE(CheckInvariants(harness.State(), UiConfig{}).empty());
}

INSTANTIATE_TEST_SUITE_P(Modes, PipFromMode,
                         testing::Values(PresentationMode::kInline,
                                         PresentationMode::kFullscreen));

TEST(Pip, EntryIsRequestedAndConfirmedByTheEngine) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(EnterPip{});
  ASSERT_EQ(PipRequests(harness), 1U);
  EXPECT_EQ(harness.Snapshot()->modes.presentation, PresentationMode::kInline);
  EnterPictureInPicture(harness);
  EXPECT_EQ(harness.Snapshot()->modes.presentation,
            PresentationMode::kPictureInPicture);
}

bool PipShown(Harness& harness) {
  const std::shared_ptr<const ViewModel> snapshot = harness.Snapshot();
  const ControlView* pip = Find(*snapshot, ControlId::kPictureInPicture);
  return pip != nullptr && pip->visible;
}

void OfferPictureInPicture(Harness& harness, bool available = true) {
  harness.Send(PresentationAvailabilityChanged{
      .mode = PresentationMode::kPictureInPicture, .available = available});
}

TEST(PipControl, ShowsOnlyWhileTheHostSaysItIsAvailable) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_FALSE(PipShown(harness));
  OfferPictureInPicture(harness);
  EXPECT_TRUE(PipShown(harness));
  const std::shared_ptr<const ViewModel> snapshot = harness.Snapshot();
  const ControlView* pip = Find(*snapshot, ControlId::kPictureInPicture);
  ASSERT_NE(pip, nullptr);
  EXPECT_EQ(pip->name, "pip");
  EXPECT_EQ(pip->label_key, "control.pip");
  EXPECT_EQ(pip->icon_token, "icon.pip");
  EXPECT_EQ(pip->slot, Slot::kTrailing);
  EXPECT_TRUE(pip->enabled);
  EXPECT_TRUE(pip->focusable);
  EXPECT_EQ(pip->pressed, false);
  OfferPictureInPicture(harness, false);
  EXPECT_FALSE(PipShown(harness));
}

TEST(PipControl, StaysHiddenWhenTheSettingIsOff) {
  UiConfig config;
  config.pip_enabled = false;
  Harness harness(config);
  harness.Prepare(true);
  OfferPictureInPicture(harness);
  EXPECT_FALSE(PipShown(harness));
  harness.SetConfig(UiConfig{});
  OfferPictureInPicture(harness);
  EXPECT_TRUE(PipShown(harness));
}

TEST(PipControl, ActivatingRequestsPictureInPicture) {
  Harness harness;
  harness.Prepare(true);
  OfferPictureInPicture(harness);
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kPictureInPicture});
  ASSERT_EQ(PipRequests(harness), 1U);
  EnterPictureInPicture(harness);
  EXPECT_EQ(harness.Snapshot()->modes.presentation,
            PresentationMode::kPictureInPicture);
}

TEST(PipControl, ActivatingDoesNothingWhileTheControlIsHidden) {
  Harness harness;
  harness.Prepare(true);
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kPictureInPicture});
  EXPECT_EQ(PipRequests(harness), 0U);
}

TEST(PipControl, IsDisabledBeforePlaybackIsAvailable) {
  Harness harness;
  OfferPictureInPicture(harness);
  const std::shared_ptr<const ViewModel> snapshot = harness.Snapshot();
  const ControlView* pip = Find(*snapshot, ControlId::kPictureInPicture);
  ASSERT_NE(pip, nullptr);
  EXPECT_FALSE(pip->enabled);
  harness.Send(Activate{.id = ControlId::kPictureInPicture});
  EXPECT_EQ(PipRequests(harness), 0U);
}

TEST(PipControl, HidesDuringAnAdBreak) {
  Harness harness;
  harness.Prepare(true);
  OfferPictureInPicture(harness);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
  EXPECT_FALSE(PipShown(harness));
  harness.Send(AdBreakEnded{});
  EXPECT_TRUE(PipShown(harness));
}

TEST(PipControl, AvailabilityOutlivesTheSource) {
  Harness harness;
  OfferPictureInPicture(harness);
  harness.Send(SourceCleared{});
  harness.Send(LoadStarted{});
  harness.Prepare(true);
  EXPECT_TRUE(PipShown(harness));
}

bool FullscreenShown(Harness& harness) {
  const std::shared_ptr<const ViewModel> snapshot = harness.Snapshot();
  const ControlView* fullscreen = Find(*snapshot, ControlId::kFullscreen);
  return fullscreen != nullptr && fullscreen->visible && fullscreen->enabled;
}

void OfferFullscreen(Harness& harness, bool available) {
  harness.Send(PresentationAvailabilityChanged{
      .mode = PresentationMode::kFullscreen, .available = available});
}

TEST(FullscreenControl, ShowsUntilTheHostSaysFullscreenIsUnavailable) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_TRUE(FullscreenShown(harness));
  OfferFullscreen(harness, false);
  EXPECT_FALSE(FullscreenShown(harness));
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kFullscreen});
  EXPECT_EQ(Count<RequestPresentation>(harness), 0U);
  OfferFullscreen(harness, true);
  EXPECT_TRUE(FullscreenShown(harness));
}

TEST(FullscreenControl, StaysWhileInFullscreenSoItCanBeLeft) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  OfferFullscreen(harness, false);
  EXPECT_TRUE(FullscreenShown(harness));
  harness.ClearEffects();
  harness.Send(Activate{.id = ControlId::kFullscreen});
  ASSERT_EQ(Count<RequestPresentation>(harness), 1U);
  EXPECT_EQ(LastOf<RequestPresentation>(harness)->mode,
            PresentationMode::kInline);
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_FALSE(FullscreenShown(harness));
}

TEST(PresentationAvailability, OneModeDoesNotChangeTheOther) {
  Harness harness;
  harness.Prepare(true);
  OfferFullscreen(harness, false);
  EXPECT_FALSE(PipShown(harness));
  OfferPictureInPicture(harness);
  EXPECT_FALSE(FullscreenShown(harness));
  EXPECT_TRUE(PipShown(harness));
  harness.Send(PresentationAvailabilityChanged{
      .mode = PresentationMode::kInline, .available = false});
  EXPECT_FALSE(FullscreenShown(harness));
  EXPECT_TRUE(PipShown(harness));
}

TEST(Pip, NothingIsRequestedWithoutPlayback) {
  Harness harness;
  harness.Send(EnterPip{});
  harness.Send(TogglePip{});
  EXPECT_EQ(PipRequests(harness), 0U);
  EXPECT_FALSE(Is<pip_request::Held>(harness.State().pip_request));
}

TEST(Pip, SuspendsAndRestoresChromeMenuAndFocus) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  harness.Send(FocusControl{.id = ControlId::kMute});
  harness.Send(Activate{.id = ControlId::kSettings});
  ASSERT_TRUE(MenuIsOpen(harness.State()));
  EnterPictureInPicture(harness);
  auto snapshot = harness.Snapshot();
  EXPECT_FALSE(snapshot->modes.chrome_visible);
  EXPECT_TRUE(snapshot->modes.suspended);
  EXPECT_FALSE(snapshot->menu.open);
  EXPECT_FALSE(snapshot->focus.target.has_value());
  for (const ControlView& control : snapshot->controls.controls) {
    EXPECT_FALSE(control.visible);
    EXPECT_FALSE(control.focusable);
  }
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  snapshot = harness.Snapshot();
  EXPECT_TRUE(snapshot->modes.chrome_visible);
  EXPECT_FALSE(snapshot->modes.suspended);
  EXPECT_TRUE(snapshot->menu.open);
  EXPECT_EQ(snapshot->focus.target, std::optional<ControlId>(ControlId::kMute));
}

TEST(Pip, UiInputIsDroppedWhileSuspended) {
  Harness harness;
  harness.Send(SetMenu{.root = SampleMenu()});
  harness.Prepare(true);
  EnterPictureInPicture(harness);
  harness.ClearEffects();
  harness.Send(OpenMenu{});
  harness.Send(ShowControls{});
  harness.Send(ToggleControls{});
  harness.Send(FocusChrome{});
  harness.Send(ScrubBegin{.fraction = 0.5});
  harness.Send(ToggleFullscreen{});
  harness.Send(Activate{.id = ControlId::kMute});
  EXPECT_TRUE(harness.Effects().empty());
  EXPECT_FALSE(harness.Snapshot()->modes.chrome_visible);
  EXPECT_FALSE(harness.Snapshot()->menu.open);
  harness.Send(TogglePlay{});
  EXPECT_EQ(Count<PlayerPause>(harness), 1U);
}

TEST(Pip, CaptionMirroringFollowsTheSetting) {
  UiConfig config;
  config.pip_mirror_captions = false;
  Harness harness(config);
  harness.Prepare(true);
  EnterPictureInPicture(harness);
  harness.Send(PresentationChanged{.mode = PresentationMode::kInline});
  EXPECT_EQ(Count<SetCaptionMirroring>(harness), 0U);

  Harness mirrored;
  mirrored.Prepare(true);
  EnterPictureInPicture(mirrored);
  ASSERT_EQ(Count<SetCaptionMirroring>(mirrored), 1U);
  EXPECT_TRUE(LastOf<SetCaptionMirroring>(mirrored)->enabled);
  mirrored.Send(PresentationChanged{.mode = PresentationMode::kInline});
  ASSERT_EQ(Count<SetCaptionMirroring>(mirrored), 2U);
  EXPECT_FALSE(LastOf<SetCaptionMirroring>(mirrored)->enabled);
}

TEST(Pip, ARequestInAnAdBreakIsHeldAndEnteredWhenTheBreakEnds) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
  harness.Send(EnterPip{});
  EXPECT_EQ(PipRequests(harness), 0U);
  EXPECT_TRUE(harness.Snapshot()->modes.pip_held);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(PipRequests(harness), 1U);
  EXPECT_FALSE(harness.Snapshot()->modes.pip_held);
}

TEST(Pip, AHeldRequestSurvivesAProviderOwnedBreak) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(
      AdBreakStarted{.owner = AdInputOwner::kProvider, .skippable = false});
  harness.Send(EnterPip{});
  EXPECT_TRUE(harness.Snapshot()->modes.pip_held);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(PipRequests(harness), 1U);
}

TEST(Pip, ACancelledHeldRequestIsDropped) {
  for (const Intent& cancel :
       {Intent{CancelPip{}}, Intent{ExitPip{}}, Intent{TogglePip{}}}) {
    Harness harness;
    harness.Prepare(true);
    harness.Send(
        AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
    harness.Send(EnterPip{});
    harness.Send(cancel);
    EXPECT_FALSE(harness.Snapshot()->modes.pip_held);
    harness.Send(AdBreakEnded{});
    EXPECT_EQ(PipRequests(harness), 0U);
  }
}

TEST(Pip, AHeldRequestIsDroppedWhenPlaybackFails) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
  harness.Send(EnterPip{});
  harness.Send(PlaybackFailed{.code = base::ErrorCode::kNetworkTimeout});
  EXPECT_FALSE(harness.Snapshot()->modes.pip_held);
  harness.Send(AdBreakEnded{});
  EXPECT_EQ(PipRequests(harness), 0U);
}

TEST(Pip, BackgroundingEntersOnlyWhenAutoEnterIsOnAndMediaPlays) {
  Harness off;
  off.Prepare(true);
  off.Send(AppBackgrounded{});
  EXPECT_EQ(PipRequests(off), 0U);

  UiConfig config;
  config.pip_auto_enter = true;
  Harness paused(config);
  paused.Prepare(false);
  paused.Send(AppBackgrounded{});
  EXPECT_EQ(PipRequests(paused), 0U);

  Harness on(config);
  on.Prepare(true);
  on.Send(AppBackgrounded{});
  EXPECT_EQ(PipRequests(on), 1U);
}

TEST(Pip, AnAutomaticHeldRequestIsDroppedOnForegroundButAManualOneIsNot) {
  UiConfig config;
  config.pip_auto_enter = true;
  Harness automatic(config);
  automatic.Prepare(true);
  automatic.Send(
      AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
  automatic.Send(AppBackgrounded{});
  EXPECT_TRUE(automatic.Snapshot()->modes.pip_held);
  automatic.Send(AppForegrounded{});
  EXPECT_FALSE(automatic.Snapshot()->modes.pip_held);

  Harness manual(config);
  manual.Prepare(true);
  manual.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = false});
  manual.Send(AppBackgrounded{});
  manual.Send(EnterPip{});
  manual.Send(AppForegrounded{});
  EXPECT_TRUE(manual.Snapshot()->modes.pip_held);
  manual.Send(AdBreakEnded{});
  EXPECT_EQ(PipRequests(manual), 1U);
}

TEST(Pip, ARequestIsNeverMadeWhileInAnAdBreak) {
  UiConfig config;
  config.pip_auto_enter = true;
  Harness harness(config);
  harness.Prepare(true);
  harness.Send(AdBreakStarted{.owner = AdInputOwner::kUi, .skippable = true});
  harness.Send(EnterPip{});
  harness.Send(TogglePip{});
  harness.Send(TogglePip{});
  harness.Send(AppBackgrounded{});
  EXPECT_EQ(PipRequests(harness), 0U);
}

TEST(Invariants, HoldForTheInitialState) {
  EXPECT_TRUE(CheckInvariants(InitialState(), UiConfig{}).empty());
}

}
}
