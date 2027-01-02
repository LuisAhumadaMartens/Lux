#include "umbra/player/standing_warning.h"

#include <optional>
#include <string>

#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/media_events.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"

namespace umbra::player::internal {
namespace {

using pipeline::MediaEventType;

pipeline::MediaEvent Event(MediaEventType type) {
  pipeline::MediaEvent event;
  event.type = type;
  return event;
}

pipeline::MediaEvent Warning(base::ErrorCode code, bool retryable = false) {
  pipeline::MediaEvent event = Event(MediaEventType::kWarning);
  base::ErrorDetail detail = test::DetailFor(code);
  detail.severity = base::ErrorSeverity::kDegraded;
  detail.retryable = retryable;
  event.detail = detail;
  return event;
}

TEST(StandingWarningTracker, NothingStandsBeforeAWarning) {
  StandingWarningTracker tracker;
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Event(MediaEventType::kLoadStart));
  EXPECT_FALSE(tracker.Standing().has_value());
}

TEST(StandingWarningTracker, AWarningOfTheLoadStandsWithItsDetails) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kSourceReadFailed, true));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->detail.code,
            base::ErrorCode::kSourceReadFailed);
  EXPECT_EQ(tracker.Standing()->detail.severity,
            base::ErrorSeverity::kDegraded);
  EXPECT_TRUE(tracker.Standing()->detail.retryable);
  EXPECT_EQ(tracker.Standing()->sequence, 1U);
}

TEST(StandingWarningTracker, TheLatestWarningReplacesTheOneBefore) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 2U);
  tracker.Observe(Warning(base::ErrorCode::kCapabilityChanged, true));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->detail.code,
            base::ErrorCode::kCapabilityChanged);
  EXPECT_EQ(tracker.Standing()->sequence, 3U);
}

TEST(StandingWarningTracker, AWarningWithoutDetailStandsAsTheDefaultDetail) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Event(MediaEventType::kWarning));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->detail.code, base::ErrorDetail().code);
  EXPECT_EQ(tracker.Standing()->sequence, 1U);
}

TEST(StandingWarningTracker, AWarningBeforeAnyLoadIsDroppedAndNotCounted) {
  StandingWarningTracker tracker;
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Event(MediaEventType::kLoadStart));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 1U);
}

TEST(StandingWarningTracker, ANewLoadClearsTheNoticeAndKeepsCounting) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  tracker.Observe(Event(MediaEventType::kLoadStart));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 2U);
}

TEST(StandingWarningTracker, AClearedSourceClearsAndDropsUntilTheNextLoad) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  tracker.Observe(Event(MediaEventType::kEmptied));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Warning(base::ErrorCode::kCapabilityChanged));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kCapabilityChanged));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 2U);
}

TEST(StandingWarningTracker, AFatalErrorClearsAndDropsUntilTheNextLoad) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  tracker.Observe(Event(MediaEventType::kError));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Warning(base::ErrorCode::kCapabilityChanged));
  EXPECT_FALSE(tracker.Standing().has_value());
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kCapabilityChanged));
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 2U);
}

TEST(StandingWarningTracker, OtherEventsLeaveTheNoticeStanding) {
  StandingWarningTracker tracker;
  tracker.Observe(Event(MediaEventType::kLoadStart));
  tracker.Observe(Warning(base::ErrorCode::kDecoderFallback));
  for (const MediaEventType type :
       {MediaEventType::kProgress, MediaEventType::kSuspend,
        MediaEventType::kAbort, MediaEventType::kCanPlay,
        MediaEventType::kPlaying, MediaEventType::kWaiting,
        MediaEventType::kSeeking, MediaEventType::kSeeked,
        MediaEventType::kEnded, MediaEventType::kPause,
        MediaEventType::kStalled}) {
    tracker.Observe(Event(type));
  }
  ASSERT_TRUE(tracker.Standing().has_value());
  EXPECT_EQ(tracker.Standing()->sequence, 1U);
}

class PlayerStandingWarningTest : public test::PlayerFixture {
 protected:
  void ToPlaying(const std::string& url) {
    SetSrc(url);
    Open();
    Preroll();
    StartPlayback();
    PortState(penumbra::PlayerState::kPresenting);
    Dispatch();
  }

  void Raise(base::ErrorCode code, bool retryable = false) {
    Do([this, code, retryable] {
      base::ErrorDetail detail = test::DetailFor(code);
      detail.severity = base::ErrorSeverity::kDegraded;
      detail.retryable = retryable;
      source_->sink->OnSourceError(detail);
    });
  }

  [[nodiscard]] std::optional<StandingWarning> Standing() {
    std::optional<StandingWarning> standing;
    Do([&] { standing = PlayerAccess::Warning(*player_); });
    return standing;
  }
};

TEST_F(PlayerStandingWarningTest, AWarningStandsOnceItsEventIsDelivered) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  EXPECT_FALSE(Standing().has_value());
  Raise(base::ErrorCode::kSourceReadFailed, true);
  EXPECT_FALSE(Standing().has_value());
  Dispatch();
  const std::optional<StandingWarning> standing = Standing();
  ASSERT_TRUE(standing.has_value());
  EXPECT_EQ(standing->detail.code, base::ErrorCode::kSourceReadFailed);
  EXPECT_EQ(standing->detail.severity, base::ErrorSeverity::kDegraded);
  EXPECT_TRUE(standing->detail.retryable);
  EXPECT_EQ(standing->sequence, 1U);
  EXPECT_FALSE(player_->error().has_value());
}

TEST_F(PlayerStandingWarningTest, EachWarningOfTheLoadTakesTheNextSequence) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  Raise(base::ErrorCode::kDecoderFallback);
  Raise(base::ErrorCode::kCapabilityChanged, true);
  Dispatch();
  const std::optional<StandingWarning> standing = Standing();
  ASSERT_TRUE(standing.has_value());
  EXPECT_EQ(standing->detail.code, base::ErrorCode::kCapabilityChanged);
  EXPECT_EQ(standing->sequence, 2U);
}

TEST_F(PlayerStandingWarningTest, ANewLoadDoesNotInheritTheWarning) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  Raise(base::ErrorCode::kDecoderFallback);
  Dispatch();
  ASSERT_TRUE(Standing().has_value());
  ToPlaying("https://example.test/b.mp4");
  EXPECT_FALSE(Standing().has_value());
  Raise(base::ErrorCode::kDecoderFallback);
  Dispatch();
  const std::optional<StandingWarning> standing = Standing();
  ASSERT_TRUE(standing.has_value());
  EXPECT_EQ(standing->sequence, 2U);
}

TEST_F(PlayerStandingWarningTest, AWarningStillQueuedAtANewLoadNeverStands) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  Raise(base::ErrorCode::kDecoderFallback);
  ToPlaying("https://example.test/b.mp4");
  EXPECT_FALSE(Standing().has_value());
  Raise(base::ErrorCode::kDecoderFallback);
  Dispatch();
  const std::optional<StandingWarning> standing = Standing();
  ASSERT_TRUE(standing.has_value());
  EXPECT_EQ(standing->sequence, 1U);
}

TEST_F(PlayerStandingWarningTest, AClearedSourceEndsTheWarning) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  Raise(base::ErrorCode::kDecoderFallback);
  Dispatch();
  ASSERT_TRUE(Standing().has_value());
  Do([this] { player_->set_src(""); });
  Dispatch();
  EXPECT_FALSE(Standing().has_value());
}

TEST_F(PlayerStandingWarningTest, AFatalErrorEndsTheWarning) {
  Create();
  ASSERT_NE(player_, nullptr);
  ToPlaying("https://example.test/a.mp4");
  Raise(base::ErrorCode::kDecoderFallback);
  Dispatch();
  ASSERT_TRUE(Standing().has_value());
  Do([this] {
    base::ErrorDetail detail =
        test::DetailFor(base::ErrorCode::kNetworkAccessDenied);
    detail.severity = base::ErrorSeverity::kFatal;
    source_->sink->OnSourceError(detail);
  });
  Dispatch();
  EXPECT_TRUE(player_->error().has_value());
  EXPECT_FALSE(Standing().has_value());
}

}
}
