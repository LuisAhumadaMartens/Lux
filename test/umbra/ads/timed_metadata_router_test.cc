#include "umbra/ads/timed_metadata_router.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/provider.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

TimedMetadata Id3(int64_t milliseconds) {
  TimedMetadata metadata;
  metadata.kind = TimedMetadataKind::kId3;
  metadata.stream_time = MediaTime::FromMilliseconds(milliseconds);
  metadata.payload = {'I', 'D', '3'};
  return metadata;
}

TimedMetadata Emsg(int64_t milliseconds, std::uint32_t id) {
  TimedMetadata metadata;
  metadata.kind = TimedMetadataKind::kEmsg;
  metadata.scheme = "urn:scte:scte35:2013:bin";
  metadata.value = "1";
  metadata.id = id;
  metadata.stream_time = MediaTime::FromMilliseconds(milliseconds);
  return metadata;
}

struct Delivery {
  TimedMetadata metadata;
  MediaTime at;
};

class Recorder {
 public:
  TimedMetadataRouter::Sink Sink() {
    return [this](const TimedMetadata& metadata) {
      deliveries.push_back({.metadata = metadata, .at = now});
    };
  }

  std::vector<Delivery> deliveries;
  MediaTime now = MediaTime::Zero();
};

class Lcg {
 public:
  explicit Lcg(uint64_t seed) : state_(seed) {}
  int64_t Next(int64_t bound) {
    state_ = (state_ * 6364136223846793005ULL) + 1442695040888963407ULL;
    return static_cast<int64_t>((state_ >> 33) % static_cast<uint64_t>(bound));
  }

 private:
  uint64_t state_;
};

TEST(TimedMetadataRouterTest, ReachesTheSinkWithinOneFrameOfItsPts) {
  Lcg random(0x1d3);
  for (const int64_t frame_us : {16'683, 33'367, 40'000}) {
    Recorder recorder;
    TimedMetadataRouter router(recorder.Sink());
    std::vector<int64_t> pts_us;
    for (int i = 0; i < 200; ++i) {
      const int64_t pts = random.Next(20'000'000);
      pts_us.push_back(pts);
      TimedMetadata metadata = Id3(0);
      metadata.stream_time = MediaTime::FromMicroseconds(pts);
      router.Push(std::move(metadata));
    }
    for (int64_t t = 0; t <= 20'100'000; t += frame_us) {
      recorder.now = MediaTime::FromMicroseconds(t);
      router.Advance(recorder.now);
    }
    ASSERT_EQ(recorder.deliveries.size(), pts_us.size()) << frame_us;
    MediaTime previous = MediaTime::NegativeInfinite();
    for (const Delivery& delivery : recorder.deliveries) {
      const TimeDelta late = delivery.at - delivery.metadata.stream_time;
      EXPECT_GE(late, TimeDelta::Zero());
      EXPECT_LT(late, TimeDelta::FromMicroseconds(frame_us));
      EXPECT_GE(delivery.metadata.stream_time, previous);
      previous = delivery.metadata.stream_time;
    }
  }
}

TEST(TimedMetadataRouterTest, KeepsTheStreamPtsAndPayload) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  router.Push(Emsg(5'000, 7));
  router.Advance(MediaTime::FromMilliseconds(4'999));
  EXPECT_TRUE(recorder.deliveries.empty());
  router.Advance(MediaTime::FromMilliseconds(5'000));
  ASSERT_EQ(recorder.deliveries.size(), 1U);
  EXPECT_EQ(recorder.deliveries[0].metadata, Emsg(5'000, 7));
  EXPECT_EQ(router.Pending(), 0U);
}

TEST(TimedMetadataRouterTest, LateAndUntimedItemsGoOutOnTheNextAdvance) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  router.Advance(MediaTime::FromMilliseconds(10'000));
  TimedMetadata untimed = Id3(0);
  untimed.stream_time = MediaTime::Unknown();
  router.Push(Id3(9'000));
  router.Push(std::move(untimed));
  router.Push(Id3(12'000));
  router.Advance(MediaTime::FromMilliseconds(10'016));
  ASSERT_EQ(recorder.deliveries.size(), 2U);
  EXPECT_EQ(recorder.deliveries[0].metadata.stream_time, MediaTime::Unknown());
  EXPECT_EQ(recorder.deliveries[1].metadata.stream_time,
            MediaTime::FromMilliseconds(9'000));
  EXPECT_EQ(router.Pending(), 1U);
}

TEST(TimedMetadataRouterTest, DispatchesEachEmsgOnce) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  router.Push(Emsg(1'000, 1));
  router.Push(Emsg(1'000, 1));
  router.Push(Emsg(2'000, 2));
  router.Advance(MediaTime::FromMilliseconds(3'000));
  router.Push(Emsg(1'000, 1));
  router.Push(Emsg(4'000, 2));
  router.Advance(MediaTime::FromMilliseconds(5'000));
  ASSERT_EQ(recorder.deliveries.size(), 2U);
  EXPECT_EQ(recorder.deliveries[0].metadata.id, 1U);
  EXPECT_EQ(recorder.deliveries[1].metadata.id, 2U);
}

TEST(TimedMetadataRouterTest, RepeatedId3FramesAreAllDelivered) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  router.Push(Id3(1'000));
  router.Push(Id3(1'000));
  router.Advance(MediaTime::FromMilliseconds(1'000));
  EXPECT_EQ(recorder.deliveries.size(), 2U);
}

TEST(TimedMetadataRouterTest, SeekDropsSkippedItemsAndForgetsDispatchedEmsg) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  router.Push(Emsg(1'000, 1));
  router.Advance(MediaTime::FromMilliseconds(1'500));
  router.Push(Id3(2'000));
  router.Push(Id3(30'000));
  router.Seek(MediaTime::FromMilliseconds(20'000));
  EXPECT_EQ(router.Pending(), 1U);
  router.Advance(MediaTime::FromMilliseconds(30'000));
  ASSERT_EQ(recorder.deliveries.size(), 2U);
  EXPECT_EQ(recorder.deliveries[1].metadata.stream_time,
            MediaTime::FromMilliseconds(30'000));

  router.Seek(MediaTime::Zero());
  router.Push(Emsg(1'000, 1));
  router.Advance(MediaTime::FromMilliseconds(1'000));
  EXPECT_EQ(recorder.deliveries.size(), 3U);
}

TEST(TimedMetadataRouterTest, DropsTheLatestItemsPastTheLimit) {
  Recorder recorder;
  TimedMetadataRouter router(recorder.Sink());
  for (std::size_t i = 0; i < kMaxPendingTimedMetadata + 3; ++i) {
    router.Push(Id3(static_cast<int64_t>(kMaxPendingTimedMetadata + 3 - i)));
  }
  EXPECT_EQ(router.Pending(), kMaxPendingTimedMetadata);
  EXPECT_EQ(router.Dropped(), 3U);
  router.Advance(MediaTime::FromMilliseconds(1'000'000));
  ASSERT_EQ(recorder.deliveries.size(), kMaxPendingTimedMetadata);
  EXPECT_EQ(recorder.deliveries.front().metadata.stream_time,
            MediaTime::FromMilliseconds(1));
  EXPECT_EQ(recorder.deliveries.back().metadata.stream_time,
            MediaTime::FromMilliseconds(
                static_cast<int64_t>(kMaxPendingTimedMetadata)));
}

TEST(TimedMetadataRouterTest, RoutesToAProvider) {
  BuiltInAdProvider provider(nullptr);
  TimedMetadataRouter router([&provider](const TimedMetadata& metadata) {
    provider.OnTimedMetadata(metadata);
  });
  router.Push(Id3(0));
  router.Advance(MediaTime::Zero());
  EXPECT_EQ(router.Pending(), 0U);
}

}
}
