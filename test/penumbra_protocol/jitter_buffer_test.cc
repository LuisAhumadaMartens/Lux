#include "penumbra/protocol/jitter_buffer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

constexpr int64_t kWindowUs = 200000;

JitterPacket Packet(uint16_t sequence, int64_t arrival_us) {
  JitterPacket packet;
  packet.sequence = sequence;
  packet.timestamp = static_cast<uint32_t>(sequence) * 3000;
  packet.arrival_us = arrival_us;
  packet.payload = {static_cast<uint8_t>(sequence)};
  return packet;
}

JitterBuffer MakeBuffer(std::size_t max_packets = 1024) {
  JitterBufferConfig config;
  config.reorder_window_us = kWindowUs;
  config.max_packets = max_packets;
  config.resynchronise_distance = 3000;
  return JitterBuffer(config);
}

std::vector<uint16_t> Sequences(const std::vector<JitterRelease>& releases) {
  std::vector<uint16_t> sequences;
  sequences.reserve(releases.size());
  for (const JitterRelease& release : releases) {
    sequences.push_back(release.packet.sequence);
  }
  return sequences;
}

TEST(JitterBufferTest, ReleasesInOrderPacketsImmediately) {
  JitterBuffer buffer = MakeBuffer();
  for (uint16_t sequence = 10; sequence < 14; ++sequence) {
    EXPECT_EQ(buffer.Push(Packet(sequence, 0)), JitterPushResult::kQueued);
  }
  const auto releases = buffer.Release(0);
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{10, 11, 12, 13}));
  for (const JitterRelease& release : releases) {
    EXPECT_EQ(release.lost_before, 0U);
    EXPECT_FALSE(release.discontinuity);
  }
  EXPECT_EQ(buffer.Depth(), 0U);
  EXPECT_FALSE(buffer.NextDeadlineUs().has_value());
}

TEST(JitterBufferTest, RestoresOrderWithinTheReorderWindow) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(1, 0));
  buffer.Push(Packet(3, 1000));
  buffer.Push(Packet(4, 2000));
  EXPECT_EQ(Sequences(buffer.Release(2000)), (std::vector<uint16_t>{1}));
  EXPECT_EQ(buffer.NextDeadlineUs(), 1000 + kWindowUs);
  buffer.Push(Packet(2, 5000));
  const auto releases = buffer.Release(5000);
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{2, 3, 4}));
  for (const JitterRelease& release : releases) {
    EXPECT_FALSE(release.discontinuity);
  }
  EXPECT_EQ(buffer.Stats().reordered, 1U);
  EXPECT_EQ(buffer.Stats().lost, 0U);
}

TEST(JitterBufferTest, DeclaresAGapLostOnceTheWindowExpires) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(1, 0));
  buffer.Push(Packet(4, 1000));
  buffer.Push(Packet(5, 1500));
  EXPECT_EQ(Sequences(buffer.Release(1000)), (std::vector<uint16_t>{1}));
  EXPECT_TRUE(buffer.Release(1000 + kWindowUs - 1).empty());
  const auto releases = buffer.Release(1000 + kWindowUs);
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{4, 5}));
  EXPECT_EQ(releases[0].lost_before, 2U);
  EXPECT_TRUE(releases[0].discontinuity);
  EXPECT_EQ(releases[1].lost_before, 0U);
  EXPECT_FALSE(releases[1].discontinuity);
  EXPECT_EQ(buffer.Stats().lost, 2U);
}

TEST(JitterBufferTest, DropsDuplicatesAndLatePackets) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(1, 0));
  buffer.Push(Packet(3, 10));
  EXPECT_EQ(buffer.Push(Packet(3, 20)), JitterPushResult::kDuplicate);
  EXPECT_EQ(buffer.Push(Packet(1, 30)), JitterPushResult::kDuplicate);
  EXPECT_EQ(Sequences(buffer.Release(30)), (std::vector<uint16_t>{1}));
  EXPECT_EQ(buffer.Push(Packet(1, 40)), JitterPushResult::kLate);
  EXPECT_EQ(Sequences(buffer.Release(kWindowUs + 10)),
            (std::vector<uint16_t>{3}));
  EXPECT_EQ(buffer.Push(Packet(2, kWindowUs + 20)), JitterPushResult::kLate);
  EXPECT_EQ(buffer.Stats().duplicates, 2U);
  EXPECT_EQ(buffer.Stats().late, 2U);
  EXPECT_EQ(buffer.Stats().received, 6U);
  EXPECT_EQ(buffer.Stats().released, 2U);
}

TEST(JitterBufferTest, FollowsTheSequenceNumberAcrossAWrap) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(65534, 0));
  buffer.Push(Packet(1, 10));
  buffer.Push(Packet(0, 20));
  buffer.Push(Packet(65535, 30));
  const auto releases = buffer.Release(30);
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{65534, 65535, 0, 1}));
  for (const JitterRelease& release : releases) {
    EXPECT_EQ(release.lost_before, 0U);
  }
}

TEST(JitterBufferTest, ReportsLossAcrossAWrap) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(65534, 0));
  buffer.Push(Packet(2, 10));
  static_cast<void>(buffer.Release(10));
  const auto releases = buffer.Release(kWindowUs + 10);
  ASSERT_EQ(releases.size(), 1U);
  EXPECT_EQ(releases[0].packet.sequence, 2);
  EXPECT_EQ(releases[0].lost_before, 3U);
}

TEST(JitterBufferTest, ResynchronisesAfterALargeJump) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(100, 0));
  buffer.Push(Packet(102, 10));
  EXPECT_EQ(buffer.Push(Packet(20000, 20)), JitterPushResult::kResynchronised);
  buffer.Push(Packet(20001, 30));
  const auto releases = buffer.Release(30);
  EXPECT_EQ(Sequences(releases),
            (std::vector<uint16_t>{100, 102, 20000, 20001}));
  EXPECT_EQ(releases[1].lost_before, 1U);
  EXPECT_FALSE(releases[2].lost_before > 0);
  EXPECT_TRUE(releases[2].discontinuity);
  EXPECT_FALSE(releases[3].discontinuity);
  EXPECT_EQ(buffer.Stats().resynchronisations, 1U);
}

TEST(JitterBufferTest, ReleasesTheOldestPacketWhenTheBufferOverflows) {
  JitterBuffer buffer = MakeBuffer(3);
  buffer.Push(Packet(1, 0));
  static_cast<void>(buffer.Release(0));
  for (uint16_t sequence = 3; sequence < 8; ++sequence) {
    buffer.Push(Packet(sequence, 10));
  }
  const auto releases = buffer.Release(10);
  ASSERT_FALSE(releases.empty());
  EXPECT_EQ(releases[0].packet.sequence, 3);
  EXPECT_EQ(releases[0].lost_before, 1U);
  EXPECT_LE(buffer.Depth(), 3U);
  EXPECT_GE(buffer.Stats().overflow_releases, 1U);
}

TEST(JitterBufferTest, FlushEmitsEverythingInOrderAndKeepsCounting) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(1, 0));
  static_cast<void>(buffer.Release(0));
  buffer.Push(Packet(5, 10));
  buffer.Push(Packet(3, 20));
  const auto releases = buffer.Flush();
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{3, 5}));
  EXPECT_EQ(releases[0].lost_before, 1U);
  EXPECT_EQ(releases[1].lost_before, 1U);
  EXPECT_EQ(buffer.Depth(), 0U);
  EXPECT_EQ(buffer.Push(Packet(4, 30)), JitterPushResult::kLate);
  EXPECT_EQ(buffer.Push(Packet(6, 40)), JitterPushResult::kQueued);
  const auto next = buffer.Release(40);
  ASSERT_EQ(next.size(), 1U);
  EXPECT_EQ(next[0].lost_before, 0U);
}

TEST(JitterBufferTest, ResetForgetsTheStream) {
  JitterBuffer buffer = MakeBuffer();
  buffer.Push(Packet(500, 0));
  buffer.Reset();
  EXPECT_EQ(buffer.Depth(), 0U);
  EXPECT_EQ(buffer.Stats().received, 0U);
  EXPECT_EQ(buffer.Push(Packet(7, 0)), JitterPushResult::kQueued);
  EXPECT_EQ(Sequences(buffer.Release(0)), (std::vector<uint16_t>{7}));
}

TEST(JitterBufferTest, ClampsDegenerateConfiguration) {
  JitterBufferConfig config;
  config.reorder_window_us = -5;
  config.max_packets = 0;
  config.resynchronise_distance = 0;
  JitterBuffer buffer(config);
  buffer.Push(Packet(1, 0));
  EXPECT_EQ(buffer.Push(Packet(3, 0)), JitterPushResult::kResynchronised);
  const auto releases = buffer.Release(0);
  EXPECT_EQ(Sequences(releases), (std::vector<uint16_t>{1, 3}));
  EXPECT_TRUE(releases[1].discontinuity);
}

class Lcg {
 public:
  explicit Lcg(uint64_t seed) : state_(seed) {}
  uint32_t Next() {
    state_ = (state_ * 6364136223846793005ULL) + 1442695040888963407ULL;
    return static_cast<uint32_t>(state_ >> 33);
  }

 private:
  uint64_t state_;
};

TEST(JitterBufferTest, LossAndReorderSimulationYieldsContinuousOrderedOutput) {
  constexpr int kPackets = 20000;
  constexpr int64_t kIntervalUs = 2000;
  Lcg random(0x5EED);
  std::vector<std::pair<int64_t, uint16_t>> arrivals;
  std::set<uint16_t> delivered;
  for (int index = 0; index < kPackets; ++index) {
    const auto sequence = static_cast<uint16_t>(65000 + index);
    const uint32_t roll = random.Next() % 100;
    if (roll < 5) {
      continue;
    }
    const auto sent = static_cast<int64_t>(index) * kIntervalUs;
    auto jitter = static_cast<int64_t>(random.Next() % 6000);
    if (roll >= 95) {
      jitter += 40000;
    }
    arrivals.emplace_back(sent + jitter, sequence);
    delivered.insert(sequence);
    if (roll >= 90 && roll < 93) {
      arrivals.emplace_back(sent + jitter + 3000, sequence);
    }
  }
  std::ranges::stable_sort(
      arrivals, [](const auto& a, const auto& b) { return a.first < b.first; });
  JitterBuffer buffer = MakeBuffer();
  std::vector<JitterRelease> output;
  for (const auto& [arrival_us, sequence] : arrivals) {
    buffer.Push(Packet(sequence, arrival_us));
    for (JitterRelease& release : buffer.Release(arrival_us)) {
      output.push_back(std::move(release));
    }
  }
  for (JitterRelease& release : buffer.Flush()) {
    output.push_back(std::move(release));
  }
  ASSERT_FALSE(output.empty());
  int64_t previous = -1;
  uint64_t lost = 0;
  for (const JitterRelease& release : output) {
    const int64_t extended = release.packet.sequence < 65000
                                 ? release.packet.sequence + 65536
                                 : release.packet.sequence;
    EXPECT_GT(extended, previous);
    if (previous >= 0) {
      EXPECT_EQ(static_cast<int64_t>(release.lost_before),
                extended - previous - 1);
      EXPECT_EQ(release.discontinuity, release.lost_before > 0);
    }
    previous = extended;
    lost += release.lost_before;
  }
  const JitterBufferStats& stats = buffer.Stats();
  EXPECT_EQ(stats.released, output.size());
  EXPECT_EQ(stats.lost, lost);
  EXPECT_EQ(stats.released + stats.late + stats.duplicates, stats.received);
  EXPECT_GT(stats.duplicates, 0U);
  EXPECT_GT(stats.reordered, 0U);
  EXPECT_GE(stats.released, delivered.size() * 9 / 10);
}

}
}
