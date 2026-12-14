#include "umbra/ads/ad_clock.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

MediaTime S(int64_t seconds) { return MediaTime::FromSeconds(seconds); }
TimeDelta D(int64_t seconds) { return TimeDelta::FromSeconds(seconds); }

AdTimeline Stitched() {
  auto timeline = AdTimeline::FromStreamBreaks(
      {StreamBreak{.id = "pre", .stream_start = S(0), .ad_duration = D(10)},
       StreamBreak{.id = "mid", .stream_start = S(70), .ad_duration = D(30)},
       StreamBreak{
           .id = "post", .stream_start = S(160), .ad_duration = D(15)}});
  EXPECT_TRUE(timeline.ok());
  return *std::move(timeline);
}

AdTimeline Guided() {
  auto timeline =
      AdTimeline::FromContentBreaks({ContentBreak{.id = "insert",
                                                  .content_start = S(30),
                                                  .ad_duration = D(20),
                                                  .content_advance = D(0)},
                                     ContentBreak{.id = "replace",
                                                  .content_start = S(90),
                                                  .ad_duration = D(30),
                                                  .content_advance = D(30)}});
  EXPECT_TRUE(timeline.ok());
  return *std::move(timeline);
}

struct Row {
  int64_t stream;
  int64_t current;
  int64_t content;
  std::optional<std::string> ad_break;
  int64_t offset;
};

void ExpectRows(const AdClock& clock, const std::vector<Row>& rows) {
  for (const Row& row : rows) {
    AdTimes times = clock.TimesAt(S(row.stream));
    EXPECT_EQ(times.current_time, S(row.current)) << row.stream;
    EXPECT_EQ(times.content_time, S(row.content)) << row.stream;
    EXPECT_EQ(clock.CurrentTimeForStreamTime(S(row.stream)), S(row.current))
        << row.stream;
    if (row.ad_break.has_value()) {
      ASSERT_TRUE(times.current_break.has_value()) << row.stream;
      EXPECT_EQ(times.current_break->ad_break.id, *row.ad_break) << row.stream;
      EXPECT_EQ(times.current_break->offset, D(row.offset)) << row.stream;
    } else {
      EXPECT_FALSE(times.current_break.has_value()) << row.stream;
    }
  }
}

TEST(AdClockTest, StitchedCurrentTimeIsPresentationTime) {
  const AdClock clock(AdModel::kStitched, Stitched());
  ExpectRows(clock, {{0, 0, 0, "pre", 0},
                     {5, 5, 0, "pre", 5},
                     {10, 10, 0, std::nullopt, 0},
                     {69, 69, 59, std::nullopt, 0},
                     {85, 85, 60, "mid", 15},
                     {100, 100, 60, std::nullopt, 0},
                     {159, 159, 119, std::nullopt, 0},
                     {170, 170, 120, "post", 10}});
  EXPECT_EQ(clock.CurrentTimeForStreamTime(S(175)), S(175));
}

TEST(AdClockTest, ServerGuidedCurrentTimeIsContentTime) {
  const AdClock clock(AdModel::kServerGuided, Guided());
  ExpectRows(clock, {{0, 0, 0, std::nullopt, 0},
                     {29, 29, 29, std::nullopt, 0},
                     {30, 30, 30, "insert", 0},
                     {45, 30, 30, "insert", 15},
                     {50, 30, 30, std::nullopt, 0},
                     {110, 90, 90, "replace", 0},
                     {125, 90, 90, "replace", 15},
                     {140, 120, 120, std::nullopt, 0},
                     {200, 180, 180, std::nullopt, 0}});
}

TEST(AdClockTest, ClientSideCurrentTimeIsContentTime) {
  const AdClock clock(AdModel::kClientSide, AdTimeline());
  ExpectRows(clock, {{0, 0, 0, std::nullopt, 0},
                     {42, 42, 42, std::nullopt, 0},
                     {600, 600, 600, std::nullopt, 0}});
}

TEST(AdClockTest, StitchedLiveReportsStreamTimeEverywhere) {
  auto timeline = AdTimeline::FromLiveStreamBreaks({StreamBreak{
      .id = "live", .stream_start = S(1000), .ad_duration = D(30)}});
  ASSERT_TRUE(timeline.ok());
  const AdClock clock(AdModel::kStitched, *std::move(timeline));
  ExpectRows(clock, {{990, 990, 990, std::nullopt, 0},
                     {1010, 1010, 1010, "live", 10},
                     {1040, 1040, 1040, std::nullopt, 0}});
}

TEST(AdClockTest, DurationFollowsTheCurrentTimeRule) {
  const AdClock stitched(AdModel::kStitched, Stitched());
  EXPECT_EQ(stitched.CurrentTimeForStreamTime(S(175)), S(175));
  EXPECT_EQ(stitched.ContentTimeForStreamTime(S(175)), S(120));

  const AdClock guided(AdModel::kServerGuided, Guided());
  EXPECT_EQ(guided.CurrentTimeForStreamTime(S(220)), S(200));
}

TEST(AdClockTest, SettingCurrentTimeMapsToStreamTimePerModel) {
  const AdClock stitched(AdModel::kStitched, Stitched());
  EXPECT_EQ(stitched.StreamTimeForCurrentTime(S(85)), S(85));

  const AdClock guided(AdModel::kServerGuided, Guided());
  EXPECT_EQ(guided.StreamTimeForCurrentTime(S(10)), S(10));
  EXPECT_EQ(guided.StreamTimeForCurrentTime(S(30)), S(50));
  EXPECT_EQ(guided.StreamTimeForCurrentTime(S(60)), S(80));
  EXPECT_EQ(guided.StreamTimeForCurrentTime(S(100)), S(140));
  EXPECT_EQ(guided.StreamTimeForCurrentTime(S(150)), S(170));
}

TEST(AdClockTest, NonFiniteTimesPassThrough) {
  const AdClock clock(AdModel::kServerGuided, Guided());
  const AdTimes times = clock.TimesAt(MediaTime::Unknown());
  EXPECT_EQ(times.current_time, MediaTime::Unknown());
  EXPECT_EQ(times.content_time, MediaTime::Unknown());
  EXPECT_FALSE(times.current_break.has_value());
  EXPECT_EQ(clock.StreamTimeForCurrentTime(MediaTime::Infinite()),
            MediaTime::Infinite());
}

class FakeProviderMapping final : public ProviderTimeMapping {
 public:
  bool has_mapping = true;

  [[nodiscard]] bool HasMapping() const override { return has_mapping; }
  [[nodiscard]] MediaTime ContentTimeForStreamTime(
      MediaTime stream_time) const override {
    return stream_time - D(100);
  }
  [[nodiscard]] MediaTime StreamTimeForContentTime(
      MediaTime content_time) const override {
    return content_time + D(100);
  }
  [[nodiscard]] std::optional<TimelineBreak> PreviousBreakForStreamTime(
      MediaTime stream_time) const override {
    if (stream_time < S(200)) {
      return std::nullopt;
    }
    return TimelineBreak{.id = "provider",
                         .stream_start = S(200),
                         .stream_end = S(220),
                         .content_start = S(100),
                         .content_resume = S(100)};
  }
};

TEST(AdClockTest, ProviderMappingWinsWhileTheProviderHasOne) {
  FakeProviderMapping provider;
  AdClock clock(AdModel::kStitched, Stitched());
  clock.SetProviderMapping(&provider);
  EXPECT_TRUE(clock.ProviderOwnsMapping());

  AdTimes times = clock.TimesAt(S(210));
  EXPECT_EQ(times.current_time, S(210));
  EXPECT_EQ(times.content_time, S(110));
  ASSERT_TRUE(times.current_break.has_value());
  EXPECT_EQ(times.current_break->ad_break.id, "provider");
  EXPECT_EQ(times.current_break->offset, D(10));
  EXPECT_EQ(clock.StreamTimeForContentTime(S(50)), S(150));
  EXPECT_FALSE(clock.BreakAtStreamTime(S(230)).has_value());

  provider.has_mapping = false;
  EXPECT_FALSE(clock.ProviderOwnsMapping());
  EXPECT_EQ(clock.ContentTimeForStreamTime(S(85)), S(60));
  ASSERT_TRUE(clock.BreakAtStreamTime(S(85)).has_value());
  EXPECT_EQ(clock.BreakAtStreamTime(S(85))->ad_break.id, "mid");

  clock.SetProviderMapping(nullptr);
  EXPECT_FALSE(clock.ProviderOwnsMapping());
}

TEST(AdClockTest, DefaultClockIsTheIdentity) {
  const AdClock clock;
  EXPECT_EQ(clock.Model(), AdModel::kNone);
  ExpectRows(clock,
             {{0, 0, 0, std::nullopt, 0}, {77, 77, 77, std::nullopt, 0}});
}

}
}
