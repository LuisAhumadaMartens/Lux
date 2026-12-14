#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "test_support.h"
#include "ts_builder.h"
#include "umbra/demux/ts_demuxer.h"

namespace umbra::demux::test {
namespace {

constexpr size_t kTsPacketsPerDatagram = 7;
constexpr int64_t kDatagramIntervalUs = 2000;
constexpr int64_t kReorderWindowUs = 200000;
constexpr uint16_t kFirstSequence = 65500;
constexpr uint32_t kVideoTrack = 0x101;
constexpr uint32_t kAudioTrack = 0x102;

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

struct Datagram {
  uint16_t sequence = 0;
  Bytes payload;
  bool video = false;
};

std::vector<Datagram> Packetise(const Synthetic& stream) {
  std::vector<Datagram> datagrams;
  for (size_t first = 0; first < stream.packets.size();
       first += kTsPacketsPerDatagram) {
    Datagram datagram;
    datagram.sequence =
        static_cast<uint16_t>(kFirstSequence + datagrams.size());
    const size_t last =
        std::min(first + kTsPacketsPerDatagram, stream.packets.size());
    for (size_t index = first; index < last; ++index) {
      const Bytes& packet = stream.packets[index];
      const auto pid =
          static_cast<uint16_t>(((packet[1] & 0x1FU) << 8U) | packet[2]);
      datagram.video = datagram.video || pid == kVideoTrack;
      datagram.payload.insert(datagram.payload.end(), packet.begin(),
                              packet.end());
    }
    datagrams.push_back(std::move(datagram));
  }
  return datagrams;
}

struct Arrival {
  int64_t at_us = 0;
  size_t datagram = 0;
};

struct Delivery {
  Bytes bytes;
  size_t releases_after_loss = 0;
  uint64_t lost = 0;
  penumbra::protocol::JitterBufferStats stats;
};

Delivery Deliver(const std::vector<Datagram>& datagrams,
                 std::vector<Arrival> arrivals) {
  std::ranges::stable_sort(arrivals, [](const Arrival& a, const Arrival& b) {
    return a.at_us < b.at_us;
  });
  penumbra::protocol::JitterBuffer buffer(
      {.reorder_window_us = kReorderWindowUs, .max_packets = 4096});
  Delivery delivery;
  const auto take =
      [&delivery](const std::vector<penumbra::protocol::JitterRelease>& list) {
        for (const penumbra::protocol::JitterRelease& release : list) {
          delivery.bytes.insert(delivery.bytes.end(),
                                release.packet.payload.begin(),
                                release.packet.payload.end());
          delivery.lost += release.lost_before;
          delivery.releases_after_loss += release.discontinuity ? 1 : 0;
        }
      };
  for (const Arrival& arrival : arrivals) {
    const Datagram& datagram = datagrams[arrival.datagram];
    buffer.Push({.sequence = datagram.sequence,
                 .timestamp = static_cast<uint32_t>(arrival.datagram) * 180,
                 .arrival_us = arrival.at_us,
                 .payload = datagram.payload});
    take(buffer.Release(arrival.at_us));
  }
  take(buffer.Flush());
  delivery.stats = buffer.Stats();
  return delivery;
}

struct Demuxed {
  RecordingOutput output;
  TsDemuxerStats stats;
  bool ok = false;
};

void Demux(const Bytes& bytes, Demuxed& result) {
  TsDemuxer demuxer(result.output);
  demuxer.SetSourceInfo(std::nullopt, false);
  result.ok = DriveBytes(demuxer, bytes, 1316).status.ok();
  result.stats = demuxer.Stats();
}

size_t Discontinuities(const std::vector<penumbra::EncodedSample>& samples) {
  return static_cast<size_t>(
      std::ranges::count_if(samples, [](const penumbra::EncodedSample& sample) {
        return sample.discontinuity;
      }));
}

void ExpectIncreasingDecodeTimes(
    const std::vector<penumbra::EncodedSample>& samples) {
  for (size_t index = 1; index < samples.size(); ++index) {
    EXPECT_GT(samples[index].dts.value, samples[index - 1].dts.value) << index;
  }
}

SyntheticSpec Spec() {
  SyntheticSpec spec;
  spec.frames = 300;
  spec.gop = 30;
  return spec;
}

TEST(TsRtpJitterTest, ReorderedAndDuplicatedDatagramsDemuxAsTheSentStream) {
  const Synthetic stream = BuildSynthetic(Spec());
  const std::vector<Datagram> datagrams = Packetise(stream);
  Lcg random(0x7E57);
  std::vector<Arrival> arrivals;
  for (size_t index = 0; index < datagrams.size(); ++index) {
    const auto sent = static_cast<int64_t>(index) * kDatagramIntervalUs;
    const auto jitter = static_cast<int64_t>(random.Next() % 9000);
    arrivals.push_back({sent + jitter, index});
    if (random.Next() % 100 < 3) {
      arrivals.push_back({sent + jitter + 1500, index});
    }
  }
  const Delivery delivery = Deliver(datagrams, arrivals);
  EXPECT_GT(delivery.stats.reordered, 0U);
  EXPECT_GT(delivery.stats.duplicates, 0U);
  EXPECT_EQ(delivery.lost, 0U);
  EXPECT_EQ(delivery.bytes, Flatten(stream.packets));

  Demuxed demuxed;
  Demux(delivery.bytes, demuxed);
  ASSERT_TRUE(demuxed.ok);
  EXPECT_EQ(demuxed.stats.continuity_errors, 0U);
  const auto video = demuxed.output.SamplesOf(kVideoTrack);
  EXPECT_EQ(video.size(), Spec().frames);
  EXPECT_EQ(Discontinuities(demuxed.output.samples), 0U);
  ExpectIncreasingDecodeTimes(video);
}

TEST(TsRtpJitterTest, EachLostVideoDatagramIsOneDiscontinuityInTheVideoTrack) {
  const Synthetic stream = BuildSynthetic(Spec());
  const std::vector<Datagram> datagrams = Packetise(stream);
  std::set<size_t> dropped;
  for (size_t index = 40; index + 40 < datagrams.size(); index += 47) {
    size_t victim = index;
    while (!datagrams[victim].video) {
      ++victim;
    }
    dropped.insert(victim);
  }
  ASSERT_GE(dropped.size(), 5U);
  Lcg random(0x10557);
  std::vector<Arrival> arrivals;
  for (size_t index = 0; index < datagrams.size(); ++index) {
    if (dropped.contains(index)) {
      continue;
    }
    const auto sent = static_cast<int64_t>(index) * kDatagramIntervalUs;
    arrivals.push_back(
        {sent + static_cast<int64_t>(random.Next() % 9000), index});
  }
  const Delivery delivery = Deliver(datagrams, arrivals);
  EXPECT_EQ(delivery.lost, dropped.size());
  EXPECT_EQ(delivery.releases_after_loss, dropped.size());
  EXPECT_GT(delivery.stats.reordered, 0U);
  ASSERT_EQ(delivery.bytes.size() % 188, 0U);
  for (size_t offset = 0; offset < delivery.bytes.size(); offset += 188) {
    ASSERT_EQ(delivery.bytes[offset], 0x47) << offset;
  }

  Demuxed demuxed;
  Demux(delivery.bytes, demuxed);
  ASSERT_TRUE(demuxed.ok);
  EXPECT_EQ(demuxed.stats.sync_losses, 0U);
  EXPECT_GE(demuxed.stats.continuity_errors, dropped.size());
  const auto video = demuxed.output.SamplesOf(kVideoTrack);
  EXPECT_EQ(Discontinuities(video), dropped.size());
  EXPECT_LT(video.size(), Spec().frames);
  EXPECT_GE(video.size(), Spec().frames - (3 * dropped.size()));
  ExpectIncreasingDecodeTimes(video);
  ExpectIncreasingDecodeTimes(demuxed.output.SamplesOf(kAudioTrack));
}

TEST(TsRtpJitterTest, RandomLossNeverStopsTheDemuxerOrReordersItsOutput) {
  const Synthetic stream = BuildSynthetic(Spec());
  const std::vector<Datagram> datagrams = Packetise(stream);
  Lcg random(0x5EED);
  std::vector<Arrival> arrivals;
  for (size_t index = 0; index < datagrams.size(); ++index) {
    const uint32_t roll = random.Next() % 100;
    if (roll < 4) {
      continue;
    }
    const auto sent = static_cast<int64_t>(index) * kDatagramIntervalUs;
    auto jitter = static_cast<int64_t>(random.Next() % 9000);
    if (roll >= 97) {
      jitter += kReorderWindowUs * 2;
    }
    arrivals.push_back({sent + jitter, index});
  }
  const Delivery delivery = Deliver(datagrams, arrivals);
  EXPECT_GT(delivery.lost, 0U);
  EXPECT_GT(delivery.stats.late, 0U);
  ASSERT_EQ(delivery.bytes.size() % 188, 0U);

  Demuxed demuxed;
  Demux(delivery.bytes, demuxed);
  ASSERT_TRUE(demuxed.ok);
  EXPECT_EQ(demuxed.stats.sync_losses, 0U);
  EXPECT_GT(demuxed.stats.continuity_errors, 0U);
  const auto video = demuxed.output.SamplesOf(kVideoTrack);
  EXPECT_GT(Discontinuities(video), 0U);
  EXPECT_LE(Discontinuities(video), delivery.releases_after_loss);
  EXPECT_GT(video.size(), Spec().frames / 2);
  ExpectIncreasingDecodeTimes(video);
  ExpectIncreasingDecodeTimes(demuxed.output.SamplesOf(kAudioTrack));
}

}
}
