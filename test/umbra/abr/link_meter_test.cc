#include "umbra/abr/link_meter.h"

#include <cstdint>
#include <optional>

#include "absl/time/time.h"
#include "gtest/gtest.h"

namespace umbra::abr {
namespace {

constexpr std::uint64_t kMinimum = 16384;
constexpr std::uint64_t kQuarter = 250000;

absl::Duration Ms(std::int64_t milliseconds) {
  return absl::Milliseconds(milliseconds);
}

LinkTransferTiming Timing(std::int64_t request_ms, std::int64_t response_ms,
                          std::int64_t completion_ms) {
  return {.request_start = Ms(request_ms),
          .response_start = Ms(response_ms),
          .completion = Ms(completion_ms),
          .cache_hit = false};
}

TEST(LinkMeterTest, ASingleTransferIsMeasuredFromItsResponseToItsLastByte) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 500000, Ms(400));
  meter.OnBytes(1, 500000, Ms(1000));

  const std::optional<LinkSample> sample =
      meter.OnComplete(1, Timing(-50, 0, 1000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
  EXPECT_EQ(sample->time_to_first_byte, Ms(50));
  EXPECT_EQ(meter.PendingBytes(), 0U);
  EXPECT_EQ(meter.ActiveTransfers(), 0U);
}

TEST(LinkMeterTest, OverlappingTransfersShareOneBusyInterval) {
  LinkMeter meter(kMinimum);
  for (std::int64_t second = 1; second <= 4; ++second) {
    for (std::uint64_t transfer = 1; transfer <= 4; ++transfer) {
      meter.OnBytes(transfer, kQuarter, Ms(second * 1000));
    }
  }

  EXPECT_FALSE(meter.OnComplete(1, Timing(0, 0, 4000)).has_value());
  EXPECT_FALSE(meter.OnComplete(2, Timing(0, 0, 4000)).has_value());
  EXPECT_FALSE(meter.OnComplete(3, Timing(0, 0, 4000)).has_value());
  const std::optional<LinkSample> sample =
      meter.OnComplete(4, Timing(0, 0, 4000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, kQuarter * 16);
  EXPECT_EQ(sample->busy_time, Ms(4000));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, LateNetworkTimingReplacesProvisionalChunkTiming) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(500));
  meter.OnBytes(2, 100000, Ms(600));
  LinkTransferTiming first = Timing(0, 450, 650);
  first.network_interval = LinkInterval{.start = Ms(300), .end = Ms(400)};
  EXPECT_FALSE(meter.OnComplete(1, first).has_value());

  LinkTransferTiming second = Timing(0, 550, 700);
  second.network_interval = LinkInterval{.start = Ms(50), .end = Ms(250)};
  const auto sample = meter.OnComplete(2, second);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 200000U);
  EXPECT_EQ(sample->busy_time, Ms(300));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, EqualNetworkEndpointsUseDeliveryTiming) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(150));
  auto timing = Timing(50, 100, 200);
  timing.coarse_timing = true;
  timing.network_interval = LinkInterval{.start = Ms(100), .end = Ms(100)};

  const auto sample = meter.OnComplete(1, timing);

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 100000U);
  EXPECT_EQ(sample->busy_time, Ms(100));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, NetworkIntervalCanStartAtDispatchWithoutChangingLatency) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(250));
  auto timing = Timing(50, 200, 300);
  timing.coarse_timing = true;
  timing.network_interval = LinkInterval{.start = Ms(50), .end = Ms(225)};

  const auto sample = meter.OnComplete(1, timing);

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->busy_time, Ms(175));
  EXPECT_EQ(sample->time_to_first_byte, Ms(150));
}

TEST(LinkMeterTest, OverlappingBodiesIncludeTheLastNetworkTail) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(700));
  meter.OnBytes(2, 100000, Ms(720));
  LinkTransferTiming first = Timing(0, 450, 750);
  first.network_interval = LinkInterval{.start = Ms(100), .end = Ms(400)};
  EXPECT_FALSE(meter.OnComplete(1, first).has_value());
  meter.OnBytes(2, 100000, Ms(800));
  LinkTransferTiming second = Timing(0, 550, 850);
  second.network_interval = LinkInterval{.start = Ms(250), .end = Ms(600)};
  const auto combined = meter.OnComplete(2, second);
  ASSERT_TRUE(combined.has_value());
  EXPECT_EQ(combined->bytes, 300000U);
  EXPECT_EQ(combined->busy_time, Ms(500));

  meter.OnBytes(3, 100000, Ms(1000));
  LinkTransferTiming third = Timing(850, 950, 1050);
  third.network_interval = LinkInterval{.start = Ms(860), .end = Ms(920)};
  const auto following = meter.OnComplete(3, third);
  ASSERT_TRUE(following.has_value());
  EXPECT_EQ(following->bytes, 100000U);
  EXPECT_EQ(following->busy_time, Ms(60));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, CoarseDeliveryWithoutTimingWaitsForTheMeasuredTail) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(300));
  meter.OnBytes(2, 100000, Ms(420));
  auto fallback = Timing(0, 100, 400);
  fallback.coarse_timing = true;
  EXPECT_FALSE(meter.OnComplete(1, fallback).has_value());

  meter.OnBytes(3, 100000, Ms(425));
  auto second = Timing(0, 250, 430);
  second.network_interval = LinkInterval{.start = Ms(200), .end = Ms(415)};
  const auto sample = meter.OnComplete(2, second);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 200000U);
  EXPECT_EQ(sample->busy_time, Ms(315));
  EXPECT_EQ(meter.PendingBytes(), 100000U);

  auto third = Timing(410, 425, 500);
  third.network_interval = LinkInterval{.start = Ms(415), .end = Ms(490)};
  const auto following = meter.OnComplete(3, third);
  ASSERT_TRUE(following.has_value());
  EXPECT_EQ(following->bytes, 100000U);
  EXPECT_EQ(following->busy_time, Ms(75));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, BodyThatCrossedBeforeTheWindowIsNotCountedInIt) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(500));
  auto first = Timing(0, 300, 550);
  first.coarse_timing = true;
  first.network_interval = LinkInterval{.start = Ms(300), .end = Ms(400)};
  ASSERT_TRUE(meter.OnComplete(1, first).has_value());

  meter.OnBytes(2, 100000, Ms(600));
  auto drained = Timing(0, 50, 601);
  drained.coarse_timing = true;
  drained.network_interval = LinkInterval{.start = Ms(50), .end = Ms(250)};
  EXPECT_FALSE(meter.OnComplete(2, drained).has_value());
  EXPECT_EQ(meter.PendingBytes(), 0U);

  meter.OnBytes(3, 100000, Ms(900));
  auto following = Timing(700, 800, 950);
  following.coarse_timing = true;
  following.network_interval = LinkInterval{.start = Ms(800), .end = Ms(900)};
  const auto sample = meter.OnComplete(3, following);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 100000U);
  EXPECT_EQ(sample->busy_time, Ms(100));
  EXPECT_EQ(sample->time_to_first_byte, Ms(100));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, BodyStraddlingTheWindowStartKeepsItsShareOfTheBytes) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(500));
  auto first = Timing(0, 300, 550);
  first.coarse_timing = true;
  first.network_interval = LinkInterval{.start = Ms(300), .end = Ms(400)};
  ASSERT_TRUE(meter.OnComplete(1, first).has_value());

  meter.OnBytes(2, 100000, Ms(700));
  auto straddling = Timing(150, 200, 701);
  straddling.coarse_timing = true;
  straddling.network_interval = LinkInterval{.start = Ms(200), .end = Ms(600)};
  const auto sample = meter.OnComplete(2, straddling);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 50000U);
  EXPECT_EQ(sample->busy_time, Ms(200));
  EXPECT_EQ(sample->time_to_first_byte, Ms(50));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, CoarseDeliveryStraddlingTheWindowStartKeepsItsShare) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(350));
  meter.OnBytes(2, 60000, Ms(380));
  auto first = Timing(0, 300, 400);
  first.coarse_timing = true;
  EXPECT_FALSE(meter.OnComplete(1, first).has_value());
  meter.OnBytes(3, 40000, Ms(390));
  auto second = Timing(0, 320, 420);
  second.coarse_timing = true;
  const auto combined = meter.OnComplete(2, second);
  ASSERT_TRUE(combined.has_value());
  EXPECT_EQ(combined->bytes, 160000U);
  EXPECT_EQ(combined->busy_time, Ms(120));
  EXPECT_EQ(meter.PendingBytes(), 40000U);

  meter.OnBytes(3, 40000, Ms(450));
  auto third = Timing(350, 380, 460);
  third.coarse_timing = true;
  const auto sample = meter.OnComplete(3, third);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 40000U);
  EXPECT_EQ(sample->busy_time, Ms(40));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, AbandonedContributorReleasesTheWaitingWindow) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(300));
  meter.OnBytes(2, 50000, Ms(320));
  auto first = Timing(0, 100, 400);
  first.coarse_timing = true;
  first.network_interval = LinkInterval{.start = Ms(100), .end = Ms(350)};
  EXPECT_FALSE(meter.OnComplete(1, first).has_value());
  meter.OnAbandoned(2, Ms(450));
  EXPECT_EQ(meter.ActiveTransfers(), 0U);

  meter.OnBytes(3, 100000, Ms(700));
  auto following = Timing(500, 600, 710);
  following.coarse_timing = true;
  following.network_interval = LinkInterval{.start = Ms(600), .end = Ms(700)};
  const auto sample = meter.OnComplete(3, following);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 250000U);
  EXPECT_EQ(sample->busy_time, Ms(450));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, CachedContributorReleasesTheWaitingWindowWithoutItsBytes) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(300));
  meter.OnBytes(2, 50000, Ms(320));
  auto first = Timing(0, 100, 400);
  first.coarse_timing = true;
  first.network_interval = LinkInterval{.start = Ms(100), .end = Ms(350)};
  EXPECT_FALSE(meter.OnComplete(1, first).has_value());
  auto cached = Timing(0, 310, 410);
  cached.coarse_timing = true;
  cached.cache_hit = true;
  const auto sample = meter.OnComplete(2, cached);
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 100000U);
  EXPECT_EQ(sample->busy_time, Ms(250));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, IdleTimeBetweenTransfersIsNotBusyTime) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 1000000, Ms(1000));
  ASSERT_TRUE(meter.OnComplete(1, Timing(0, 0, 1000)).has_value());

  meter.OnBytes(2, 1000000, Ms(6000));
  const std::optional<LinkSample> second =
      meter.OnComplete(2, Timing(5000, 5000, 6000));

  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(second->busy_time, Ms(1000));
}

TEST(LinkMeterTest, SmallTransfersMergeUntilTheMinimumIsReached) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 8192, Ms(100));
  EXPECT_FALSE(meter.OnComplete(1, Timing(0, 0, 100)).has_value());
  EXPECT_EQ(meter.PendingBytes(), 8192U);

  meter.OnBytes(2, 8192, Ms(300));
  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(200, 200, 300));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 16384U);
  EXPECT_EQ(sample->busy_time, Ms(200));
}

TEST(LinkMeterTest, CacheHitsAddNeitherBytesNorTime) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(1));
  meter.OnBytes(2, 1000000, Ms(1000));
  EXPECT_FALSE(meter
                   .OnComplete(1, {.request_start = Ms(0),
                                   .response_start = Ms(0),
                                   .completion = Ms(1),
                                   .cache_hit = true})
                   .has_value());

  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(0, 0, 1000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

TEST(LinkMeterTest, AnExcludedTransferAddsNeitherBytesNorTime) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(1));
  meter.OnBytes(2, 1000000, Ms(1000));
  EXPECT_FALSE(meter.OnExcluded(1).has_value());
  EXPECT_EQ(meter.ActiveTransfers(), 1U);

  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(0, 0, 1000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

TEST(LinkMeterTest, ExcludingAnUnknownTransferChangesNothing) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 100000, Ms(1));
  EXPECT_FALSE(meter.OnExcluded(7).has_value());
  EXPECT_EQ(meter.PendingBytes(), 100000U);
}

LinkTransferTiming CacheHit(std::int64_t completion_ms) {
  return {.request_start = Ms(0),
          .response_start = Ms(0),
          .completion = Ms(completion_ms),
          .cache_hit = true};
}

TEST(LinkMeterTest, ACacheHitThatCompletesAfterANetworkTransferLeavesNoBytes) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(100));
  meter.OnBytes(2, 1000000, Ms(1000));

  EXPECT_FALSE(meter.OnComplete(2, Timing(500, 500, 1000)).has_value());
  EXPECT_EQ(meter.ActiveTransfers(), 1U);
  const std::optional<LinkSample> sample = meter.OnComplete(1, CacheHit(1100));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(500));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, ACacheHitThatCompletesBeforeANetworkTransferLeavesNoBytes) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(100));
  meter.OnBytes(2, 1000000, Ms(1000));

  EXPECT_FALSE(meter.OnComplete(1, CacheHit(200)).has_value());
  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(500, 500, 1000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(500));
}

TEST(LinkMeterTest, CacheHitsAloneNeverProduceASample) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(100));
  meter.OnBytes(2, 4000000, Ms(150));

  EXPECT_FALSE(meter.OnComplete(1, CacheHit(200)).has_value());
  EXPECT_FALSE(meter.OnComplete(2, CacheHit(250)).has_value());
  EXPECT_EQ(meter.PendingBytes(), 0U);
  EXPECT_EQ(meter.ActiveTransfers(), 0U);
}

TEST(LinkMeterTest, ACacheHitHeldByTwoClosedWindowsLeavesNoBytesInEither) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(100));
  meter.OnBytes(2, 1000000, Ms(1000));
  EXPECT_FALSE(meter.OnComplete(2, Timing(500, 500, 1000)).has_value());
  meter.OnBytes(1, 3000000, Ms(1500));
  meter.OnBytes(3, 2000000, Ms(2000));
  EXPECT_FALSE(meter.OnComplete(3, Timing(1500, 1500, 2000)).has_value());

  const std::optional<LinkSample> sample = meter.OnComplete(1, CacheHit(2100));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 3000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
  EXPECT_EQ(sample->time_to_first_byte, Ms(0));
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, WhatRemainsAfterACacheHitLeavesAWindowJoinsTheNextSample) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 4000000, Ms(100));
  meter.OnBytes(2, 8000, Ms(1000));
  EXPECT_FALSE(meter.OnComplete(2, Timing(500, 500, 1000)).has_value());
  EXPECT_FALSE(meter.OnComplete(1, CacheHit(1100)).has_value());
  EXPECT_EQ(meter.PendingBytes(), 8000U);

  meter.OnBytes(3, 10000, Ms(2000));
  const std::optional<LinkSample> sample =
      meter.OnComplete(3, Timing(1500, 1500, 2000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 18000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

TEST(LinkMeterTest, AnAbandonedTransferIsNoLongerWaitedFor) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 500000, Ms(500));
  meter.OnBytes(2, 500000, Ms(1500));
  EXPECT_FALSE(meter.OnComplete(2, Timing(1000, 1000, 2000)).has_value());
  meter.OnAbandoned(1, Ms(2100));

  meter.OnBytes(3, 500000, Ms(3000));
  const std::optional<LinkSample> sample =
      meter.OnComplete(3, Timing(2500, 2500, 3000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1500000U);
  EXPECT_EQ(sample->busy_time, Ms(2100));
}

TEST(LinkMeterTest, AnAbandonedTransferKeepsItsBytesAndItsBusyTime) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 600000, Ms(500));
  meter.OnAbandoned(1, Ms(1000));
  EXPECT_EQ(meter.ActiveTransfers(), 0U);

  meter.OnBytes(2, 400000, Ms(3000));
  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(2000, 2000, 3000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1500));
}

TEST(LinkMeterTest, AResponseStartBeforeTheFirstChunkCountsAsBusy) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 1000000, Ms(600));

  const std::optional<LinkSample> sample =
      meter.OnComplete(1, Timing(0, 100, 1100));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

TEST(LinkMeterTest, TimeBeforeThePreviousSampleIsNotCountedAgain) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 1000000, Ms(1000));
  meter.OnBytes(2, 500000, Ms(1000));
  EXPECT_FALSE(meter.OnComplete(1, Timing(0, 0, 2000)).has_value());

  meter.OnBytes(2, 500000, Ms(3000));
  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(0, 500, 3000));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 2000000U);
  EXPECT_EQ(sample->busy_time, Ms(3000));
}

TEST(LinkMeterTest, ActiveTransfersCountAsBusyUntilTheWindowCloses) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 500000, Ms(500));
  meter.OnBytes(2, 500000, Ms(1500));

  EXPECT_FALSE(meter.OnComplete(2, Timing(1000, 1000, 2000)).has_value());
  EXPECT_EQ(meter.ActiveTransfers(), 1U);
  EXPECT_EQ(meter.PendingBytes(), 1000000U);

  const std::optional<LinkSample> sample =
      meter.OnComplete(1, Timing(0, 500, 2500));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1500));
  EXPECT_EQ(sample->time_to_first_byte, Ms(0));
  EXPECT_EQ(meter.ActiveTransfers(), 0U);
  EXPECT_EQ(meter.PendingBytes(), 0U);
}

TEST(LinkMeterTest, AWindowWithoutBusyTimeYieldsNoSample) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 1000000, Ms(1000));

  EXPECT_FALSE(meter.OnComplete(1, Timing(1000, 1000, 1000)).has_value());
  EXPECT_EQ(meter.PendingBytes(), 1000000U);

  meter.OnBytes(2, 1000000, Ms(2000));
  const std::optional<LinkSample> sample =
      meter.OnComplete(2, Timing(1000, 1000, 2000));
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 2000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

TEST(LinkMeterTest, AResponseStartAfterCompletionFallsBackToTheFirstChunk) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 1000000, Ms(200));

  const std::optional<LinkSample> sample =
      meter.OnComplete(1, Timing(0, 5000, 1200));

  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->busy_time, Ms(1000));
  EXPECT_EQ(sample->time_to_first_byte, Ms(5000));
}

TEST(LinkMeterTest, ResetForgetsEverything) {
  LinkMeter meter(kMinimum);
  meter.OnBytes(1, 8192, Ms(100));
  meter.OnBytes(2, 8192, Ms(100));
  meter.Reset();

  EXPECT_EQ(meter.PendingBytes(), 0U);
  EXPECT_EQ(meter.ActiveTransfers(), 0U);
  meter.OnBytes(3, 1000000, Ms(50));
  const std::optional<LinkSample> sample =
      meter.OnComplete(3, Timing(0, 0, 1000));
  ASSERT_TRUE(sample.has_value());
  EXPECT_EQ(sample->bytes, 1000000U);
  EXPECT_EQ(sample->busy_time, Ms(1000));
}

}
}
