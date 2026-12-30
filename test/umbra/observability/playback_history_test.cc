#include "umbra/observability/playback_history.h"

#include <cstdint>
#include <optional>

#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "umbra/base/time_ticks.h"

namespace umbra::observability {
namespace {

TEST(PlaybackHistoryTest, RetainsTheLatestSixtySecondsInOrder) {
  PlaybackHistory history;
  const base::TimeTicks start;
  for (std::int64_t second = 0; second <= 60; ++second) {
    history.Add(start + absl::Seconds(second), {.buffer_ahead_ms = second,
                                                .bandwidth_bps = std::nullopt,
                                                .quality_bps = std::nullopt,
                                                .dropped_frames = std::nullopt,
                                                .live_latency_ms = std::nullopt,
                                                .stalled = false});
  }

  const auto points = history.Read(start + absl::Seconds(60));
  ASSERT_EQ(points.size(), 60U);
  EXPECT_EQ(points.front().age, absl::Seconds(59));
  EXPECT_EQ(points.front().sample.buffer_ahead_ms, 1);
  EXPECT_EQ(points.back().age, absl::ZeroDuration());
  EXPECT_EQ(points.back().sample.buffer_ahead_ms, 60);
  EXPECT_TRUE(history.Read(start + absl::Seconds(120)).empty());
}

TEST(PlaybackHistoryTest, KeepsGapsAndDistinguishesZeroFromAnUnavailableValue) {
  PlaybackHistory history;
  const base::TimeTicks start;
  history.Add(start, {.buffer_ahead_ms = 0,
                      .bandwidth_bps = std::nullopt,
                      .quality_bps = std::nullopt,
                      .dropped_frames = std::nullopt,
                      .live_latency_ms = std::nullopt,
                      .stalled = false});
  history.Add(start + absl::Milliseconds(500), {.buffer_ahead_ms = 500,
                                                .bandwidth_bps = 1'000'000,
                                                .quality_bps = std::nullopt,
                                                .dropped_frames = std::nullopt,
                                                .live_latency_ms = std::nullopt,
                                                .stalled = false});
  history.Add(start + absl::Seconds(3), {.buffer_ahead_ms = std::nullopt,
                                         .bandwidth_bps = 2'000'000,
                                         .quality_bps = std::nullopt,
                                         .dropped_frames = std::nullopt,
                                         .live_latency_ms = std::nullopt,
                                         .stalled = false});

  const auto points = history.Read(start + absl::Seconds(4));
  ASSERT_EQ(points.size(), 2U);
  EXPECT_EQ(points[0].age - points[1].age, absl::Seconds(3));
  EXPECT_EQ(points[0].sample.buffer_ahead_ms, 0);
  EXPECT_FALSE(points[0].sample.bandwidth_bps.has_value());
  EXPECT_FALSE(points[1].sample.buffer_ahead_ms.has_value());
  EXPECT_EQ(points[1].sample.bandwidth_bps, 2'000'000U);
  history.Clear();
  EXPECT_TRUE(history.Read(start + absl::Seconds(4)).empty());
}

}
}
