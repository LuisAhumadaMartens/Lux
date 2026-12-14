#include "penumbra/desktop/rtp_packet.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "absl/time/time.h"
#include "gtest/gtest.h"

namespace penumbra::desktop {
namespace {

std::vector<uint8_t> Payload(uint8_t seed) {
  std::vector<uint8_t> bytes(kTransportPacketBytes, seed);
  bytes[0] = 0x47;
  return bytes;
}

std::vector<uint8_t> Datagram(uint16_t sequence,
                              const std::vector<uint8_t>& payload,
                              uint8_t first = 0x80, uint8_t second = 33) {
  std::vector<uint8_t> bytes = {first,
                                second,
                                static_cast<uint8_t>(sequence >> 8),
                                static_cast<uint8_t>(sequence & 0xff),
                                0x00,
                                0x00,
                                0x03,
                                0xe8,
                                0xde,
                                0xad,
                                0xbe,
                                0xef};
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  return bytes;
}

RtpPacket PacketOf(uint16_t sequence, const std::vector<uint8_t>& payload) {
  RtpPacket packet;
  packet.payload_type = kRtpMpegTransportPayloadType;
  packet.sequence = sequence;
  packet.payload = payload;
  return packet;
}

TEST(RtpPacketTest, ParsesTheFixedHeader) {
  const std::vector<uint8_t> payload = Payload(1);
  std::vector<uint8_t> datagram = Datagram(0x1234, payload, 0x80, 0x80 | 33);
  const auto parsed = ParseRtpPacket(datagram);
  ASSERT_TRUE(parsed.ok());
  EXPECT_TRUE(parsed->marker);
  EXPECT_EQ(parsed->payload_type, 33);
  EXPECT_EQ(parsed->sequence, 0x1234);
  EXPECT_EQ(parsed->timestamp, 1000U);
  EXPECT_EQ(parsed->ssrc, 0xdeadbeefU);
  EXPECT_EQ(
      std::vector<uint8_t>(parsed->payload.begin(), parsed->payload.end()),
      payload);
}

TEST(RtpPacketTest, SkipsContributingSourcesAndHeaderExtensions) {
  const std::vector<uint8_t> payload = Payload(2);
  std::vector<uint8_t> datagram = Datagram(7, {}, 0x80 | 0x10 | 0x02, 33);
  datagram.insert(datagram.end(), {1, 2, 3, 4, 5, 6, 7, 8});
  datagram.insert(datagram.end(), {0xbe, 0xde, 0x00, 0x02});
  datagram.insert(datagram.end(), {9, 9, 9, 9, 8, 8, 8, 8});
  datagram.insert(datagram.end(), payload.begin(), payload.end());
  const auto parsed = ParseRtpPacket(datagram);
  ASSERT_TRUE(parsed.ok());
  EXPECT_EQ(parsed->payload.size(), kTransportPacketBytes);
  EXPECT_EQ(parsed->payload[1], 2);
}

TEST(RtpPacketTest, RemovesPadding) {
  std::vector<uint8_t> datagram = Datagram(7, Payload(3), 0x80 | 0x20, 33);
  datagram.insert(datagram.end(), {0, 0, 3});
  const auto parsed = ParseRtpPacket(datagram);
  ASSERT_TRUE(parsed.ok());
  EXPECT_EQ(parsed->payload.size(), kTransportPacketBytes);
}

TEST(RtpPacketTest, RejectsMalformedPackets) {
  EXPECT_FALSE(ParseRtpPacket(std::vector<uint8_t>(11, 0x80)).ok());
  EXPECT_FALSE(ParseRtpPacket(Datagram(1, Payload(1), 0x40, 33)).ok());
  EXPECT_FALSE(ParseRtpPacket(Datagram(1, {}, 0x80 | 0x0f, 33)).ok());
  EXPECT_FALSE(ParseRtpPacket(Datagram(1, {}, 0x80 | 0x10, 33)).ok());
  std::vector<uint8_t> extension = Datagram(1, {}, 0x80 | 0x10, 33);
  extension.insert(extension.end(), {0xbe, 0xde, 0x00, 0x04, 1, 2});
  EXPECT_FALSE(ParseRtpPacket(extension).ok());
  std::vector<uint8_t> zero_padding = Datagram(1, Payload(1), 0x80 | 0x20, 33);
  zero_padding.back() = 0;
  EXPECT_FALSE(ParseRtpPacket(zero_padding).ok());
  std::vector<uint8_t> long_padding = Datagram(1, Payload(1), 0x80 | 0x20, 33);
  long_padding.back() = 255;
  EXPECT_FALSE(ParseRtpPacket(long_padding).ok());
}

class RtpReordererTest : public ::testing::Test {
 protected:
  void Push(uint16_t sequence, absl::Duration at = absl::ZeroDuration()) {
    payloads_.push_back(Payload(static_cast<uint8_t>(sequence)));
    reorderer_.Push(PacketOf(sequence, payloads_.back()), at, out_);
  }

  [[nodiscard]] std::vector<uint8_t> Delivered() const {
    std::vector<uint8_t> sequence;
    for (size_t offset = 1; offset < out_.size();
         offset += kTransportPacketBytes) {
      sequence.push_back(out_[offset]);
    }
    return sequence;
  }

  RtpReorderer reorderer_;
  std::vector<std::vector<uint8_t>> payloads_;
  std::vector<uint8_t> out_;
};

TEST_F(RtpReordererTest, DeliversInOrderPacketsImmediately) {
  for (uint16_t sequence = 10; sequence < 14; ++sequence) {
    Push(sequence);
  }
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{10, 11, 12, 13}));
  EXPECT_EQ(reorderer_.Statistics().lost, 0U);
  EXPECT_FALSE(reorderer_.NextDeadline().has_value());
}

TEST_F(RtpReordererTest, RestoresOrderWithinTheWindow) {
  Push(1);
  Push(3);
  Push(4);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{1}));
  Push(2);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{1, 2, 3, 4}));
  EXPECT_EQ(reorderer_.Statistics().reordered, 2U);
  EXPECT_EQ(reorderer_.Statistics().lost, 0U);
}

TEST_F(RtpReordererTest, SkipsAGapOnceTheWaitExpires) {
  Push(1, absl::Milliseconds(0));
  Push(3, absl::Milliseconds(10));
  Push(4, absl::Milliseconds(12));
  ASSERT_TRUE(reorderer_.NextDeadline().has_value());
  EXPECT_EQ(*reorderer_.NextDeadline(), absl::Milliseconds(50));
  reorderer_.Expire(absl::Milliseconds(49), out_);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{1}));
  reorderer_.Expire(absl::Milliseconds(50), out_);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{1, 3, 4}));
  EXPECT_EQ(reorderer_.Statistics().lost, 1U);
  EXPECT_FALSE(reorderer_.NextDeadline().has_value());
}

TEST_F(RtpReordererTest, SkipsAGapWhenTooManyPacketsAreHeld) {
  RtpReorderer small({.max_held_packets = 3, .max_wait = absl::Seconds(1)});
  std::vector<uint8_t> out;
  for (const uint16_t sequence :
       {uint16_t{1}, uint16_t{3}, uint16_t{4}, uint16_t{5}, uint16_t{6}}) {
    payloads_.push_back(Payload(static_cast<uint8_t>(sequence)));
    small.Push(PacketOf(sequence, payloads_.back()), absl::ZeroDuration(), out);
  }
  EXPECT_EQ(out.size(), 5 * kTransportPacketBytes);
  EXPECT_EQ(small.Statistics().lost, 1U);
}

TEST_F(RtpReordererTest, DropsLateAndDuplicatePackets) {
  Push(1);
  Push(2);
  Push(2);
  Push(1);
  Push(4);
  Push(4);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{1, 2}));
  EXPECT_EQ(reorderer_.Statistics().late, 3U);
}

TEST_F(RtpReordererTest, FollowsSequenceNumbersAcrossTheWrap) {
  Push(65534);
  Push(0);
  Push(65535);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{254, 255, 0}));
  Push(1);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{254, 255, 0, 1}));
  EXPECT_EQ(reorderer_.Statistics().lost, 0U);
}

TEST_F(RtpReordererTest, ResynchronisesAfterALargeJump) {
  Push(100);
  Push(101);
  Push(20000);
  Push(20001);
  EXPECT_EQ(reorderer_.Statistics().resynchronised, 1U);
  EXPECT_EQ(Delivered().size(), 4U);
  Push(100);
  EXPECT_EQ(reorderer_.Statistics().resynchronised, 2U);
}

TEST_F(RtpReordererTest, ResetStartsANewSequence) {
  Push(10);
  Push(12);
  reorderer_.Reset();
  Push(500);
  Push(501);
  EXPECT_EQ(Delivered(), (std::vector<uint8_t>{10, 244, 245}));
  EXPECT_FALSE(reorderer_.NextDeadline().has_value());
}

}
}
