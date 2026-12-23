#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/player/events.h"
#include "umbra/player/player.h"
#include "umbra/player/timed_metadata.h"

namespace umbra::player::test {
namespace {

using penumbra::MediaTime;
using penumbra::PlayerState;

TimedMetadata Emsg(uint32_t id, double start_time) {
  TimedMetadata metadata;
  metadata.kind = TimedMetadataKind::kEmsg;
  metadata.scheme = "urn:example:ads";
  metadata.value = "1";
  metadata.id = id;
  metadata.start_time = start_time;
  metadata.duration = 2.0;
  metadata.payload = {0x01, 0x02, 0x03};
  return metadata;
}

TimedMetadata Id3(double start_time) {
  TimedMetadata metadata;
  metadata.kind = TimedMetadataKind::kId3;
  metadata.start_time = start_time;
  metadata.payload = {'I', 'D', '3'};
  return metadata;
}

class TimedMetadataPlayerTest : public PlayerFixture {
 protected:
  void Start() {
    Create();
    SetSrc("https://example.test/content.m3u8", 120000);
    Open();
    Preroll();
    StartPlayback();
    PortState(PlayerState::kPresenting);
    ASSERT_FALSE(resolved_text_options_.empty());
    ASSERT_TRUE(
        static_cast<bool>(resolved_text_options_.back().timed_metadata));
  }

  void Listen() {
    Do([&] {
      subscription_ = player_->AddTimedMetadataListener(
          [this](const TimedMetadata& metadata) {
            received_.push_back(metadata);
          });
    });
  }

  void Push(TimedMetadata metadata) {
    resolved_text_options_.back().timed_metadata(std::move(metadata));
  }

  void PlayTo(double seconds) {
    Do([&] {
      Fake()->SetMediaTime(MediaTime::FromMicroseconds(
          static_cast<int64_t>(std::llround(seconds * 1e6))));
    });
    Dispatch();
  }

  void SeekTo(double seconds) {
    Do([&] { EXPECT_TRUE(player_->set_current_time(seconds)); });
    Grant(kVideoTrack);
    Grant(kAudioTrack);
    PortState(PlayerState::kReady);
    PortState(PlayerState::kPresenting);
    PlayTo(seconds);
  }

  std::vector<double> ReceivedTimes() const {
    std::vector<double> times;
    times.reserve(received_.size());
    for (const TimedMetadata& metadata : received_) {
      times.push_back(metadata.start_time);
    }
    return times;
  }

  Subscription subscription_;
  std::vector<TimedMetadata> received_;
};

TEST_F(TimedMetadataPlayerTest, ItemsGoOutWhenPlaybackReachesTheirTime) {
  Start();
  Listen();
  Push(Emsg(7, 12.5));
  Push(Id3(10.0));
  PlayTo(5.0);
  EXPECT_TRUE(received_.empty());
  PlayTo(10.0);
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_[0].kind, TimedMetadataKind::kId3);
  EXPECT_DOUBLE_EQ(received_[0].start_time, 10.0);
  EXPECT_TRUE(std::isnan(received_[0].duration));
  EXPECT_EQ(received_[0].payload, (std::vector<uint8_t>{'I', 'D', '3'}));
  PlayTo(13.0);
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_EQ(received_[1].kind, TimedMetadataKind::kEmsg);
  EXPECT_EQ(received_[1].scheme, "urn:example:ads");
  EXPECT_EQ(received_[1].value, "1");
  EXPECT_EQ(received_[1].id, 7U);
  EXPECT_DOUBLE_EQ(received_[1].start_time, 12.5);
  EXPECT_DOUBLE_EQ(received_[1].duration, 2.0);
  EXPECT_EQ(received_[1].payload, (std::vector<uint8_t>{0x01, 0x02, 0x03}));
}

TEST_F(TimedMetadataPlayerTest, LateAndUntimedItemsGoOutOnTheNextDispatch) {
  Start();
  Listen();
  PlayTo(20.0);
  Push(Id3(15.0));
  Push(Id3(std::numeric_limits<double>::quiet_NaN()));
  Dispatch();
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_TRUE(std::isnan(received_[0].start_time));
  EXPECT_DOUBLE_EQ(received_[1].start_time, 15.0);
}

TEST_F(TimedMetadataPlayerTest, AnEmsgEventGoesOutOnceButId3TagsRepeat) {
  Start();
  Listen();
  Push(Emsg(1, 2.0));
  Push(Emsg(1, 2.0));
  Push(Id3(2.0));
  Push(Id3(2.0));
  PlayTo(3.0);
  Push(Emsg(1, 2.0));
  Push(Emsg(2, 2.5));
  PlayTo(4.0);
  ASSERT_EQ(received_.size(), 4U);
  EXPECT_EQ(received_[0].kind, TimedMetadataKind::kEmsg);
  EXPECT_EQ(received_[1].kind, TimedMetadataKind::kId3);
  EXPECT_EQ(received_[2].kind, TimedMetadataKind::kId3);
  EXPECT_EQ(received_[3].id, 2U);
}

TEST_F(TimedMetadataPlayerTest, ASeekDropsSkippedItemsAndForgetsSentEvents) {
  Start();
  Listen();
  Push(Emsg(1, 5.0));
  Push(Emsg(2, 20.0));
  Push(Emsg(3, 40.0));
  PlayTo(6.0);
  SeekTo(30.0);
  PlayTo(41.0);
  EXPECT_EQ(ReceivedTimes(), (std::vector<double>{5.0, 40.0}));
  SeekTo(0.0);
  Push(Emsg(1, 5.0));
  PlayTo(6.0);
  EXPECT_EQ(ReceivedTimes(), (std::vector<double>{5.0, 40.0, 5.0}));
}

TEST_F(TimedMetadataPlayerTest, EveryListenerReceivesEachItem) {
  Start();
  std::size_t first = 0;
  std::size_t second = 0;
  Subscription first_subscription;
  Subscription second_subscription;
  Do([&] {
    first_subscription = player_->AddTimedMetadataListener(
        [&](const TimedMetadata&) { ++first; });
    second_subscription = player_->AddTimedMetadataListener(
        [&](const TimedMetadata&) { ++second; });
  });
  Push(Emsg(1, 1.0));
  Push(Emsg(2, 2.0));
  PlayTo(3.0);
  EXPECT_EQ(first, 2U);
  EXPECT_EQ(second, 2U);
}

TEST_F(TimedMetadataPlayerTest, CancelledListenersReceiveNothing) {
  Start();
  Listen();
  subscription_.Cancel();
  Push(Emsg(1, 1.0));
  PlayTo(2.0);
  EXPECT_TRUE(received_.empty());
}

TEST_F(TimedMetadataPlayerTest, ListenerCancellingItselfStopsFurtherItems) {
  Start();
  std::size_t received = 0;
  Subscription subscription;
  Do([&] {
    subscription = player_->AddTimedMetadataListener([&](const TimedMetadata&) {
      ++received;
      subscription.Cancel();
    });
  });
  Push(Emsg(1, 1.0));
  Push(Emsg(2, 2.0));
  PlayTo(3.0);
  EXPECT_EQ(received, 1U);
}

TEST_F(TimedMetadataPlayerTest, LoadingANewSourceDropsMetadataOfTheOldOne) {
  Start();
  Listen();
  const auto old_sink = resolved_text_options_.back().timed_metadata;
  Push(Emsg(1, 1.0));
  SetSrc("https://example.test/next.m3u8", 120000);
  Open();
  Preroll();
  StartPlayback();
  PortState(PlayerState::kPresenting);
  old_sink(Emsg(2, 2.0));
  Push(Emsg(3, 3.0));
  PlayTo(4.0);
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_[0].id, 3U);
}

TEST_F(TimedMetadataPlayerTest, OnlyTheEarliestPendingItemsAreKept) {
  Start();
  Listen();
  const auto total = static_cast<uint32_t>(kMaxPendingTimedMetadata + 4);
  for (uint32_t id = 0; id < total; ++id) {
    Push(Emsg(id, 10.0 + (0.25 * id)));
  }
  Dispatch();
  Push(Emsg(total, 1.0));
  PlayTo(100.0);
  ASSERT_EQ(received_.size(), kMaxPendingTimedMetadata);
  EXPECT_EQ(received_.front().id, total);
  EXPECT_EQ(received_.back().id, kMaxPendingTimedMetadata - 2);
}

TEST_F(TimedMetadataPlayerTest, MetadataOutlivingThePlayerIsIgnored) {
  Start();
  const auto sink = resolved_text_options_.back().timed_metadata;
  Do([&] { player_.reset(); });
  sink(Emsg(1, 1.0));
}

}
}
