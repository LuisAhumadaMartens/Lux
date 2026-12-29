#include "umbra/ads/ad_timeline.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/interstitial_content_breaks.h"
#include "umbra/ads/interstitial_schedule.h"
#include "umbra/manifest/presentation.h"

namespace umbra::ads {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

MediaTime S(int64_t seconds) { return MediaTime::FromSeconds(seconds); }
TimeDelta D(int64_t seconds) { return TimeDelta::FromSeconds(seconds); }

StreamBreak Stream(std::string id, int64_t start, int64_t duration) {
  return StreamBreak{.id = std::move(id),
                     .stream_start = S(start),
                     .ad_duration = D(duration)};
}

ContentBreak Content(std::string id, int64_t start, int64_t duration,
                     int64_t advance) {
  return ContentBreak{.id = std::move(id),
                      .content_start = S(start),
                      .ad_duration = D(duration),
                      .content_advance = D(advance)};
}

struct Mapping {
  int64_t stream;
  int64_t content;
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

TEST(AdTimelineTest, StitchedVodWithPreMidAndPostRolls) {
  auto timeline = AdTimeline::FromStreamBreaks(
      {Stream("pre", 0, 15), Stream("mid", 75, 30), Stream("post", 225, 15)});
  ASSERT_TRUE(timeline.ok()) << timeline.status();
  const std::vector<Mapping> golden = {
      {0, 0},     {14, 0},    {15, 0},    {16, 1},   {74, 59},
      {75, 60},   {104, 60},  {105, 60},  {106, 61}, {224, 179},
      {225, 180}, {239, 180}, {240, 180},
  };
  for (const Mapping& row : golden) {
    EXPECT_EQ(timeline->ContentTimeForStreamTime(S(row.stream)), S(row.content))
        << row.stream;
  }
  EXPECT_EQ(timeline->TotalAdDuration(), D(60));
  ASSERT_EQ(timeline->Breaks().size(), 3U);
  EXPECT_EQ(timeline->Breaks()[0].content_start, S(0));
  EXPECT_EQ(timeline->Breaks()[1].content_start, S(60));
  EXPECT_EQ(timeline->Breaks()[2].content_start, S(180));
  EXPECT_EQ(timeline->Breaks()[2].stream_end, S(240));
}

TEST(AdTimelineTest, StitchedContentToStreamUsesTheBoundaryPreference) {
  auto timeline = AdTimeline::FromStreamBreaks(
      {Stream("pre", 0, 15), Stream("mid", 75, 30)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(0)), S(15));
  EXPECT_EQ(timeline->StreamTimeForContentTime(
                S(0), BoundaryPreference::kBeforeBreak),
            S(0));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(60)), S(105));
  EXPECT_EQ(timeline->StreamTimeForContentTime(
                S(60), BoundaryPreference::kBeforeBreak),
            S(75));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(59)), S(74));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(61)), S(106));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(120)), S(165));
}

TEST(AdTimelineTest, NoBreaksIsTheIdentity) {
  auto timeline = AdTimeline::FromStreamBreaks({});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(42)), S(42));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(42)), S(42));
  EXPECT_EQ(timeline->TotalAdDuration(), D(0));
  EXPECT_FALSE(timeline->PreviousBreakForStreamTime(S(42)).has_value());
  EXPECT_FALSE(timeline->BreakAtStreamTime(S(42)).has_value());
}

TEST(AdTimelineTest, NonFiniteTimesPassThrough) {
  auto timeline = AdTimeline::FromStreamBreaks({Stream("mid", 10, 5)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->ContentTimeForStreamTime(MediaTime::Unknown()),
            MediaTime::Unknown());
  EXPECT_EQ(timeline->ContentTimeForStreamTime(MediaTime::Infinite()),
            MediaTime::Infinite());
  EXPECT_EQ(timeline->StreamTimeForContentTime(MediaTime::Unknown()),
            MediaTime::Unknown());
  EXPECT_FALSE(
      timeline->PreviousBreakForStreamTime(MediaTime::Unknown()).has_value());
}

TEST(AdTimelineTest, PreviousBreakAndPositionInBreak) {
  auto timeline = AdTimeline::FromStreamBreaks(
      {Stream("pre", 0, 15), Stream("mid", 75, 30)});
  ASSERT_TRUE(timeline.ok());
  auto previous = timeline->PreviousBreakForStreamTime(S(50));
  ASSERT_TRUE(previous.has_value());
  EXPECT_EQ(previous->id, "pre");
  previous = timeline->PreviousBreakForStreamTime(S(75));
  ASSERT_TRUE(previous.has_value());
  EXPECT_EQ(previous->id, "mid");
  EXPECT_FALSE(timeline->PreviousBreakForStreamTime(S(-1)).has_value());

  auto inside = timeline->BreakAtStreamTime(S(80));
  ASSERT_TRUE(inside.has_value());
  EXPECT_EQ(inside->ad_break.id, "mid");
  EXPECT_EQ(inside->offset, D(5));
  EXPECT_FALSE(timeline->BreakAtStreamTime(S(105)).has_value());
  EXPECT_FALSE(timeline->BreakAtStreamTime(S(50)).has_value());
  ASSERT_TRUE(timeline->BreakAtStreamTime(S(0)).has_value());
  EXPECT_EQ(timeline->BreakAtStreamTime(S(0))->offset, D(0));
}

TEST(AdTimelineTest, StitchedLiveContentTimeIsStreamTime) {
  auto timeline = AdTimeline::FromLiveStreamBreaks(
      {Stream("a", 100, 30), Stream("b", 400, 60)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_TRUE(timeline->ContentEqualsStream());
  for (const int64_t t : {0, 99, 100, 115, 130, 399, 400, 459, 460, 1000}) {
    EXPECT_EQ(timeline->ContentTimeForStreamTime(S(t)), S(t)) << t;
    EXPECT_EQ(timeline->StreamTimeForContentTime(S(t)), S(t)) << t;
  }
  auto inside = timeline->BreakAtStreamTime(S(420));
  ASSERT_TRUE(inside.has_value());
  EXPECT_EQ(inside->ad_break.id, "b");
  EXPECT_EQ(inside->offset, D(20));
  EXPECT_EQ(timeline->PreviousBreakForStreamTime(S(300))->id, "a");
}

TEST(AdTimelineTest, InterstitialInsertLeavesContentTimeUnchanged) {
  auto timeline = AdTimeline::FromContentBreaks({Content("ad", 60, 30, 0)});
  ASSERT_TRUE(timeline.ok());
  ASSERT_EQ(timeline->Breaks().size(), 1U);
  EXPECT_EQ(timeline->Breaks()[0].stream_start, S(60));
  EXPECT_EQ(timeline->Breaks()[0].stream_end, S(90));
  const std::vector<Mapping> golden = {
      {0, 0}, {59, 59}, {60, 60}, {75, 60}, {90, 60}, {91, 61}, {150, 120},
  };
  for (const Mapping& row : golden) {
    EXPECT_EQ(timeline->ContentTimeForStreamTime(S(row.stream)), S(row.content))
        << row.stream;
  }
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(60)), S(90));
  EXPECT_EQ(timeline->StreamTimeForContentTime(
                S(60), BoundaryPreference::kBeforeBreak),
            S(60));
}

TEST(AdTimelineTest, InterstitialReplaceSkipsPrimaryContent) {
  auto timeline = AdTimeline::FromContentBreaks({Content("ad", 60, 30, 30)});
  ASSERT_TRUE(timeline.ok());
  const std::vector<Mapping> golden = {
      {59, 59}, {60, 60}, {89, 60}, {90, 90}, {91, 91}, {150, 150},
  };
  for (const Mapping& row : golden) {
    EXPECT_EQ(timeline->ContentTimeForStreamTime(S(row.stream)), S(row.content))
        << row.stream;
  }
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(75)), S(90));
  EXPECT_EQ(timeline->StreamTimeForContentTime(
                S(75), BoundaryPreference::kBeforeBreak),
            S(60));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(90)), S(90));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(120)), S(120));
}

TEST(AdTimelineTest, InterstitialReplaceShorterThanTheAssetShiftsLaterTimes) {
  auto timeline = AdTimeline::FromContentBreaks(
      {Content("a", 30, 20, 10), Content("b", 100, 5, 0)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->Breaks()[0].stream_end, S(50));
  EXPECT_EQ(timeline->Breaks()[0].content_resume, S(40));
  EXPECT_EQ(timeline->Breaks()[1].stream_start, S(110));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(50)), S(40));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(109)), S(99));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(116)), S(101));
  EXPECT_EQ(timeline->TotalAdDuration(), D(25));
}

TEST(AdTimelineTest, InvalidBreaksAreRejected) {
  EXPECT_FALSE(
      AdTimeline::FromStreamBreaks({Stream("a", 10, 10), Stream("b", 15, 10)})
          .ok());
  EXPECT_FALSE(AdTimeline::FromContentBreaks(
                   {Content("a", 10, 10, 20), Content("b", 25, 10, 0)})
                   .ok());
  EXPECT_FALSE(AdTimeline::FromStreamBreaks(
                   {StreamBreak{"a", MediaTime::Unknown(), D(1)}})
                   .ok());
  EXPECT_FALSE(AdTimeline::FromStreamBreaks(
                   {StreamBreak{"a", S(1), TimeDelta::Unknown()}})
                   .ok());
  EXPECT_FALSE(AdTimeline::FromStreamBreaks({Stream("a", -1, 1)}).ok());
  EXPECT_FALSE(AdTimeline::FromContentBreaks(
                   {ContentBreak{"a", S(1), D(1), TimeDelta::Infinite()}})
                   .ok());
}

TEST(AdTimelineTest, UnsortedBreaksAreOrderedByStart) {
  auto timeline = AdTimeline::FromStreamBreaks(
      {Stream("late", 100, 10), Stream("early", 20, 10)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->Breaks()[0].id, "early");
  EXPECT_EQ(timeline->Breaks()[1].id, "late");
  EXPECT_EQ(timeline->Breaks()[1].content_start, S(90));
}

TEST(AdTimelineTest, BreaksWithTheSameStartKeepTheirSubmissionOrder) {
  std::vector<StreamBreak> stream_breaks;
  std::vector<ContentBreak> content_breaks;
  for (int i = 0; i < 50; ++i) {
    stream_breaks.push_back(Stream(std::to_string(i), 10, 0));
    content_breaks.push_back(Content(std::to_string(i), 10, 1, 0));
  }
  stream_breaks.push_back(Stream("final", 10, 3));
  content_breaks.push_back(Content("final", 10, 3, 3));
  auto stream = AdTimeline::FromStreamBreaks(std::move(stream_breaks));
  auto content = AdTimeline::FromContentBreaks(std::move(content_breaks));
  ASSERT_TRUE(stream.ok());
  ASSERT_TRUE(content.ok());
  ASSERT_EQ(stream->Breaks().size(), 51U);
  ASSERT_EQ(content->Breaks().size(), 51U);
  for (std::size_t i = 0; i < 50; ++i) {
    EXPECT_EQ(stream->Breaks()[i].id, std::to_string(i));
    EXPECT_EQ(content->Breaks()[i].id, std::to_string(i));
  }
  EXPECT_EQ(stream->Breaks().back().id, "final");
  EXPECT_EQ(content->Breaks().back().id, "final");
}

TEST(AdTimelineTest, BackToBackBreaksCollapseToOneContentInstant) {
  auto timeline =
      AdTimeline::FromStreamBreaks({Stream("a", 10, 5), Stream("b", 15, 5)});
  ASSERT_TRUE(timeline.ok());
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(12)), S(10));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(17)), S(10));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(20)), S(10));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(21)), S(11));
  EXPECT_EQ(timeline->StreamTimeForContentTime(S(10)), S(20));
  EXPECT_EQ(timeline->StreamTimeForContentTime(
                S(10), BoundaryPreference::kBeforeBreak),
            S(10));
}

bool InAnyBreak(const AdTimeline& timeline, MediaTime stream_time) {
  return timeline.BreakAtStreamTime(stream_time).has_value();
}

bool InAnyReplacedRange(const AdTimeline& timeline, MediaTime content_time) {
  return std::ranges::any_of(timeline.Breaks(),
                             [content_time](const TimelineBreak& entry) {
                               return content_time >= entry.content_start &&
                                      content_time < entry.content_resume;
                             });
}

void ExpectMappingsInvertOutsideBreaks(const AdTimeline& timeline,
                                       int64_t horizon_ms) {
  MediaTime previous_content = MediaTime::NegativeInfinite();
  for (int64_t ms = 0; ms <= horizon_ms; ms += 250) {
    const MediaTime stream = MediaTime::FromMilliseconds(ms);
    const MediaTime content = timeline.ContentTimeForStreamTime(stream);
    EXPECT_GE(content, previous_content) << ms;
    previous_content = content;
    if (!InAnyBreak(timeline, stream)) {
      EXPECT_EQ(timeline.StreamTimeForContentTime(content), stream) << ms;
      EXPECT_EQ(timeline.StreamTimeForContentTime(
                    content, BoundaryPreference::kBeforeBreak) <= stream,
                true)
          << ms;
    }
  }
  MediaTime previous_stream = MediaTime::NegativeInfinite();
  for (int64_t ms = 0; ms <= horizon_ms; ms += 250) {
    const MediaTime content = MediaTime::FromMilliseconds(ms);
    const MediaTime stream = timeline.StreamTimeForContentTime(content);
    EXPECT_GE(stream, previous_stream) << ms;
    previous_stream = stream;
    if (!InAnyReplacedRange(timeline, content)) {
      EXPECT_EQ(timeline.ContentTimeForStreamTime(stream), content) << ms;
    }
  }
}

TEST(AdTimelineTest, PropertyMappingsInvertOutsideAdRangesForStitchedLayouts) {
  Lcg random(0x5eed);
  for (int round = 0; round < 200; ++round) {
    std::vector<StreamBreak> breaks;
    int64_t cursor = random.Next(20'000);
    const int count = static_cast<int>(random.Next(8));
    for (int i = 0; i < count; ++i) {
      const int64_t duration = random.Next(30'000);
      breaks.push_back(
          StreamBreak{.id = "b" + std::to_string(i),
                      .stream_start = MediaTime::FromMilliseconds(cursor),
                      .ad_duration = TimeDelta::FromMilliseconds(duration)});
      cursor += duration + random.Next(60'000);
    }
    auto timeline = AdTimeline::FromStreamBreaks(std::move(breaks));
    ASSERT_TRUE(timeline.ok()) << timeline.status();
    ExpectMappingsInvertOutsideBreaks(*timeline, cursor + 60'000);
  }
}

TEST(AdTimelineTest,
     PropertyMappingsInvertOutsideAdRangesForInterstitialLayouts) {
  Lcg random(0xface);
  for (int round = 0; round < 200; ++round) {
    std::vector<ContentBreak> breaks;
    int64_t cursor = random.Next(20'000);
    const int count = static_cast<int>(random.Next(8));
    for (int i = 0; i < count; ++i) {
      const int64_t duration = random.Next(30'000);
      const int64_t advance = random.Next(3) == 0 ? 0 : random.Next(40'000);
      breaks.push_back(ContentBreak{
          .id = "b" + std::to_string(i),
          .content_start = MediaTime::FromMilliseconds(cursor),
          .ad_duration = TimeDelta::FromMilliseconds(duration),
          .content_advance = TimeDelta::FromMilliseconds(advance)});
      cursor += advance + random.Next(60'000);
    }
    auto timeline = AdTimeline::FromContentBreaks(std::move(breaks));
    ASSERT_TRUE(timeline.ok()) << timeline.status();
    ExpectMappingsInvertOutsideBreaks(*timeline, cursor + 120'000);
  }
}

InterstitialScheduleOptions Options() {
  InterstitialScheduleOptions options;
  options.join = S(0);
  return options;
}

manifest::AdBreak Interstitial(std::string id, int64_t start,
                               std::optional<TimeDelta> duration,
                               std::optional<TimeDelta> resume_offset,
                               std::optional<TimeDelta> playout_limit) {
  manifest::AdBreak ad_break;
  ad_break.id = std::move(id);
  ad_break.start = S(start);
  ad_break.duration = duration.value_or(TimeDelta::Unknown());
  ad_break.resume_offset = resume_offset;
  ad_break.playout_limit = playout_limit;
  manifest::HlsInterstitial interstitial;
  interstitial.asset_uri = "https://ads.example/asset.m3u8";
  ad_break.interstitial = std::move(interstitial);
  return ad_break;
}

TEST(AdTimelineTest, InterstitialScheduleBecomesContentBreaks) {
  const std::vector<manifest::AdBreak> breaks = {
      Interstitial("replace", 30, D(10), std::nullopt, std::nullopt),
      Interstitial("insert", 100, D(20), D(0), std::nullopt),
      Interstitial("limited", 200, D(60), std::nullopt, D(15)),
  };
  const InterstitialSchedule schedule =
      ScheduleInterstitials(breaks, {}, Options());
  ASSERT_EQ(schedule.entries.size(), 3U);
  const InterstitialContentBreaks converted =
      ContentBreaksFromInterstitials(schedule);
  EXPECT_TRUE(converted.warnings.empty());
  ASSERT_EQ(converted.breaks.size(), 3U);
  EXPECT_EQ(converted.breaks[0].ad_duration, D(10));
  EXPECT_EQ(converted.breaks[0].content_advance, D(10));
  EXPECT_EQ(converted.breaks[1].ad_duration, D(20));
  EXPECT_EQ(converted.breaks[1].content_advance, D(0));
  EXPECT_EQ(converted.breaks[2].ad_duration, D(15));
  EXPECT_EQ(converted.breaks[2].content_advance, D(15));

  auto timeline = AdTimeline::FromContentBreaks(converted.breaks);
  ASSERT_TRUE(timeline.ok()) << timeline.status();
  EXPECT_EQ(timeline->Breaks()[1].stream_start, S(100));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(125)), S(105));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(220)), S(200));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(235)), S(215));
  EXPECT_EQ(timeline->ContentTimeForStreamTime(S(240)), S(220));
}

TEST(AdTimelineTest,
     InterstitialsWithoutDurationOrInsideReplacedContentAreSkipped) {
  const std::vector<manifest::AdBreak> breaks = {
      Interstitial("replace", 30, D(20), std::nullopt, std::nullopt),
      Interstitial("inside", 40, D(5), D(0), std::nullopt),
      Interstitial("unknown", 100, std::nullopt, std::nullopt, std::nullopt),
  };
  const InterstitialSchedule schedule =
      ScheduleInterstitials(breaks, {}, Options());
  const InterstitialContentBreaks converted =
      ContentBreaksFromInterstitials(schedule);
  ASSERT_EQ(converted.breaks.size(), 1U);
  EXPECT_EQ(converted.breaks[0].id, "replace");
  ASSERT_EQ(converted.warnings.size(), 2U);
  EXPECT_NE(converted.warnings[0].find("inside"), std::string::npos);
  EXPECT_NE(converted.warnings[1].find("unknown"), std::string::npos);
}

struct ElementRow {
  int64_t stream;
  int64_t current;
  int64_t content;
  const char* ad_break;
  int64_t offset;
};

void ExpectElementTimes(AdModel model, const AdTimeline& timeline,
                        const std::vector<ElementRow>& golden) {
  for (const ElementRow& row : golden) {
    ElementTimes times =
        ElementTimesForStreamTime(model, timeline, S(row.stream));
    EXPECT_EQ(times.current_time, S(row.current)) << row.stream;
    EXPECT_EQ(times.content_time, S(row.content)) << row.stream;
    if (row.ad_break == nullptr) {
      EXPECT_FALSE(times.current_break.has_value()) << row.stream;
      continue;
    }
    ASSERT_TRUE(times.current_break.has_value()) << row.stream;
    EXPECT_EQ(times.current_break->ad_break.id, row.ad_break) << row.stream;
    EXPECT_EQ(times.current_break->offset, D(row.offset)) << row.stream;
  }
}

TEST(AdModelTimesTest, ClientSideReportsContentTimeAndNoStreamBreak) {
  const AdTimeline timeline;
  ExpectElementTimes(AdModel::kClientSide, timeline,
                     {{0, 0, 0, nullptr, 0},
                      {60, 60, 60, nullptr, 0},
                      {120, 120, 120, nullptr, 0}});
  EXPECT_EQ(ElementDuration(AdModel::kClientSide, timeline, D(180)), D(180));
  EXPECT_EQ(StreamTimeForCurrentTime(AdModel::kClientSide, timeline, S(90)),
            S(90));
}

TEST(AdModelTimesTest, ServerGuidedInsertReportsContentTime) {
  auto timeline = AdTimeline::FromContentBreaks({Content("ad", 60, 30, 0)});
  ASSERT_TRUE(timeline.ok());
  ExpectElementTimes(AdModel::kServerGuided, *timeline,
                     {{0, 0, 0, nullptr, 0},
                      {59, 59, 59, nullptr, 0},
                      {60, 60, 60, "ad", 0},
                      {75, 60, 60, "ad", 15},
                      {90, 60, 60, nullptr, 0},
                      {150, 120, 120, nullptr, 0}});
  EXPECT_EQ(ElementDuration(AdModel::kServerGuided, *timeline, D(210)), D(180));
  EXPECT_EQ(ContentDuration(*timeline, D(210)), D(180));
  EXPECT_EQ(StreamTimeForCurrentTime(AdModel::kServerGuided, *timeline, S(60)),
            S(90));
  EXPECT_EQ(StreamTimeForCurrentTime(AdModel::kServerGuided, *timeline, S(60),
                                     BoundaryPreference::kBeforeBreak),
            S(60));
  EXPECT_EQ(StreamTimeForCurrentTime(AdModel::kServerGuided, *timeline, S(120)),
            S(150));
}

TEST(AdModelTimesTest, ServerGuidedReplaceReportsTheResumedContentTime) {
  auto timeline = AdTimeline::FromContentBreaks({Content("ad", 60, 30, 30)});
  ASSERT_TRUE(timeline.ok());
  ExpectElementTimes(AdModel::kServerGuided, *timeline,
                     {{59, 59, 59, nullptr, 0},
                      {70, 60, 60, "ad", 10},
                      {90, 90, 90, nullptr, 0},
                      {100, 100, 100, nullptr, 0}});
  EXPECT_EQ(ElementDuration(AdModel::kServerGuided, *timeline, D(180)), D(180));
}

TEST(AdModelTimesTest, StitchedReportsPresentationTimeAndContentTimeApart) {
  auto timeline = AdTimeline::FromStreamBreaks(
      {Stream("pre", 0, 15), Stream("mid", 75, 30), Stream("post", 225, 15)});
  ASSERT_TRUE(timeline.ok());
  ExpectElementTimes(AdModel::kStitched, *timeline,
                     {{0, 0, 0, "pre", 0},
                      {14, 14, 0, "pre", 14},
                      {16, 16, 1, nullptr, 0},
                      {90, 90, 60, "mid", 15},
                      {106, 106, 61, nullptr, 0},
                      {230, 230, 180, "post", 5}});
  EXPECT_EQ(ElementDuration(AdModel::kStitched, *timeline, D(240)), D(240));
  EXPECT_EQ(ContentDuration(*timeline, D(240)), D(180));
  EXPECT_EQ(StreamTimeForCurrentTime(AdModel::kStitched, *timeline, S(90)),
            S(90));
}

TEST(AdModelTimesTest, StitchedLiveContentTimeEqualsPresentationTime) {
  auto timeline = AdTimeline::FromLiveStreamBreaks({Stream("live", 100, 30)});
  ASSERT_TRUE(timeline.ok());
  ExpectElementTimes(AdModel::kStitched, *timeline,
                     {{90, 90, 90, nullptr, 0},
                      {110, 110, 110, "live", 10},
                      {140, 140, 140, nullptr, 0}});
  EXPECT_EQ(
      ElementDuration(AdModel::kStitched, *timeline, TimeDelta::Infinite()),
      TimeDelta::Infinite());
  EXPECT_EQ(ContentDuration(*timeline, TimeDelta::Infinite()),
            TimeDelta::Infinite());
}

TEST(AdModelTimesTest, CurrentTimeNeverRunsBackwardsAcrossBreaks) {
  auto stitched = AdTimeline::FromStreamBreaks(
      {Stream("pre", 0, 15), Stream("mid", 75, 30), Stream("post", 225, 15)});
  auto guided = AdTimeline::FromContentBreaks(
      {Content("insert", 30, 20, 0), Content("replace", 120, 30, 15)});
  ASSERT_TRUE(stitched.ok());
  ASSERT_TRUE(guided.ok());
  for (const AdModel model :
       {AdModel::kClientSide, AdModel::kServerGuided, AdModel::kStitched}) {
    const AdTimeline& timeline =
        model == AdModel::kStitched ? *stitched : *guided;
    MediaTime previous_current = MediaTime::Zero();
    MediaTime previous_content = MediaTime::Zero();
    for (int64_t ms = 0; ms <= 260000; ms += 250) {
      const ElementTimes times = ElementTimesForStreamTime(
          model, timeline, MediaTime::FromMilliseconds(ms));
      EXPECT_GE(times.current_time, previous_current) << ms;
      EXPECT_GE(times.content_time, previous_content) << ms;
      previous_current = times.current_time;
      previous_content = times.content_time;
    }
  }
}

TEST(AdModelTimesTest, NonFiniteTimesPassThroughEveryModel) {
  auto timeline = AdTimeline::FromStreamBreaks({Stream("mid", 60, 30)});
  ASSERT_TRUE(timeline.ok());
  for (const AdModel model :
       {AdModel::kClientSide, AdModel::kServerGuided, AdModel::kStitched}) {
    const ElementTimes times =
        ElementTimesForStreamTime(model, *timeline, MediaTime::Unknown());
    EXPECT_TRUE(times.current_time.is_unknown());
    EXPECT_TRUE(times.content_time.is_unknown());
    EXPECT_TRUE(
        ElementDuration(model, *timeline, TimeDelta::Unknown()).is_unknown());
  }
}

}
}
