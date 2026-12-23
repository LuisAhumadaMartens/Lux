#include "umbra/ads_player/timed_metadata_feed.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "fixture_source.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/ads/provider.h"
#include "umbra/ads/timed_metadata_router.h"
#include "umbra/player/timed_metadata.h"

namespace umbra::ads_player {
namespace {

using penumbra::MediaTime;
using penumbra::PlayerState;
using penumbra::TimeDelta;
using player::test::kAudioTrack;
using player::test::kVideoTrack;

constexpr double kOneFrame = 1.0 / 60.0;

player::TimedMetadata Emsg(uint32_t id, double start_time) {
  player::TimedMetadata metadata;
  metadata.kind = player::TimedMetadataKind::kEmsg;
  metadata.scheme = "urn:example:ads";
  metadata.value = "1";
  metadata.id = id;
  metadata.start_time = start_time;
  metadata.duration = 2.0;
  metadata.payload = {0x01, 0x02, 0x03};
  return metadata;
}

player::TimedMetadata Id3(double start_time) {
  player::TimedMetadata metadata;
  metadata.kind = player::TimedMetadataKind::kId3;
  metadata.start_time = start_time;
  metadata.payload = {'I', 'D', '3'};
  return metadata;
}

class TimedMetadataFeedTest : public player::test::PlayerFixture {
 protected:
  void Start() {
    Create();
    Load("https://example.test/content.m3u8");
    Do([&] { feed_ = std::make_unique<TimedMetadataFeed>(*player_, router_); });
  }

  void Load(const char* url) {
    SetSrc(url, 120000);
    Open();
    Preroll();
    StartPlayback();
    PortState(PlayerState::kPresenting);
    ASSERT_FALSE(resolved_text_options_.empty());
    ASSERT_TRUE(
        static_cast<bool>(resolved_text_options_.back().timed_metadata));
  }

  void Push(player::TimedMetadata metadata) {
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

  void TearDown() override {
    Do([&] { feed_.reset(); });
    PlayerFixture::TearDown();
  }

  std::vector<ads::TimedMetadata> received_;
  ads::TimedMetadataRouter router_{[this](const ads::TimedMetadata& metadata) {
    received_.push_back(metadata);
  }};
  std::unique_ptr<TimedMetadataFeed> feed_;
};

TEST_F(TimedMetadataFeedTest, ProvidersReceiveEachItemWithinOneFrameOfItsTime) {
  Start();
  Push(Emsg(7, 12.5));
  Push(Id3(10.0));
  PlayTo(10.0 - kOneFrame);
  EXPECT_TRUE(received_.empty());
  PlayTo(10.0);
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_EQ(received_[0].kind, ads::TimedMetadataKind::kId3);
  EXPECT_EQ(received_[0].stream_time, MediaTime::FromMicroseconds(10'000'000));
  EXPECT_FALSE(received_[0].duration.is_finite());
  EXPECT_EQ(received_[0].payload, (std::vector<uint8_t>{'I', 'D', '3'}));
  PlayTo(12.5 - kOneFrame);
  EXPECT_EQ(received_.size(), 1U);
  PlayTo(12.5);
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_EQ(received_[1].kind, ads::TimedMetadataKind::kEmsg);
  EXPECT_EQ(received_[1].scheme, "urn:example:ads");
  EXPECT_EQ(received_[1].value, "1");
  EXPECT_EQ(received_[1].id, 7U);
  EXPECT_EQ(received_[1].stream_time, MediaTime::FromMicroseconds(12'500'000));
  EXPECT_EQ(received_[1].duration, TimeDelta::FromSeconds(2));
  EXPECT_EQ(received_[1].payload, (std::vector<uint8_t>{0x01, 0x02, 0x03}));
  EXPECT_EQ(router_.Pending(), 0U);
}

TEST_F(TimedMetadataFeedTest, UntimedItemsReachProvidersOnTheNextDispatch) {
  Start();
  PlayTo(20.0);
  Push(Id3(std::numeric_limits<double>::quiet_NaN()));
  Dispatch();
  ASSERT_EQ(received_.size(), 1U);
  EXPECT_FALSE(received_[0].stream_time.is_finite());
}

TEST_F(TimedMetadataFeedTest, AnEventSentBeforeASeekBackReachesProvidersAgain) {
  Start();
  Push(Emsg(1, 5.0));
  PlayTo(6.0);
  ASSERT_EQ(received_.size(), 1U);
  SeekTo(0.0);
  Push(Emsg(1, 5.0));
  PlayTo(6.0);
  ASSERT_EQ(received_.size(), 2U);
  EXPECT_EQ(received_[1].id, 1U);
}

TEST_F(TimedMetadataFeedTest, ANewSourceForgetsTheEventsOfTheOldOne) {
  Start();
  Push(Emsg(1, 1.0));
  PlayTo(2.0);
  Load("https://example.test/next.m3u8");
  Push(Emsg(1, 1.0));
  PlayTo(2.0);
  ASSERT_EQ(received_.size(), 2U);
}

TEST_F(TimedMetadataFeedTest, ProvidersReceiveNothingOnceTheFeedIsGone) {
  Start();
  Do([&] { feed_.reset(); });
  Push(Emsg(1, 1.0));
  PlayTo(2.0);
  EXPECT_TRUE(received_.empty());
}

TEST(ToProviderMetadataTest, TimesThatAreNotRepresentableBecomeUnknown) {
  player::TimedMetadata metadata = Emsg(3, 1e300);
  metadata.duration = -1.0;
  ads::TimedMetadata converted = ToProviderMetadata(metadata);
  EXPECT_FALSE(converted.stream_time.is_finite());
  EXPECT_FALSE(converted.duration.is_finite());
  metadata.start_time = std::numeric_limits<double>::infinity();
  metadata.duration = std::numeric_limits<double>::quiet_NaN();
  converted = ToProviderMetadata(metadata);
  EXPECT_FALSE(converted.stream_time.is_finite());
  EXPECT_FALSE(converted.duration.is_finite());
  metadata.start_time = 0.0000014;
  metadata.duration = 0.0;
  converted = ToProviderMetadata(metadata);
  EXPECT_EQ(converted.stream_time, MediaTime::FromMicroseconds(1));
  EXPECT_EQ(converted.duration, TimeDelta::Zero());
}

}
}
