#include "penumbra/desktop/rtp_packet.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace penumbra::desktop {
namespace {

constexpr size_t kFixedHeaderBytes = 12;
constexpr int kMaxForwardJump = 3000;
constexpr int kMaxBackwardJump = 100;

uint32_t ReadBigEndian32(std::span<const uint8_t> bytes, size_t offset) {
  return (static_cast<uint32_t>(bytes[offset]) << 24) |
         (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
         (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
         static_cast<uint32_t>(bytes[offset + 3]);
}

}

absl::StatusOr<RtpPacket> ParseRtpPacket(std::span<const uint8_t> datagram) {
  if (datagram.size() < kFixedHeaderBytes) {
    return absl::InvalidArgumentError(
        "the RTP packet is shorter than its header");
  }
  if ((datagram[0] >> 6) != 2) {
    return absl::InvalidArgumentError("the RTP version is not 2");
  }
  const bool padding = (datagram[0] & 0x20) != 0;
  const bool extension = (datagram[0] & 0x10) != 0;
  const size_t csrc_count = datagram[0] & 0x0f;
  size_t header_bytes = kFixedHeaderBytes + (csrc_count * 4);
  if (datagram.size() < header_bytes) {
    return absl::InvalidArgumentError(
        "the RTP contributing sources are truncated");
  }
  if (extension) {
    if (datagram.size() < header_bytes + 4) {
      return absl::InvalidArgumentError(
          "the RTP header extension is truncated");
    }
    const size_t words =
        (static_cast<size_t>(datagram[header_bytes + 2]) << 8) |
        datagram[header_bytes + 3];
    header_bytes += 4 + (words * 4);
    if (datagram.size() < header_bytes) {
      return absl::InvalidArgumentError(
          "the RTP header extension is truncated");
    }
  }
  size_t payload_end = datagram.size();
  if (padding) {
    const size_t pad = datagram.back();
    if (pad == 0 || pad > payload_end - header_bytes) {
      return absl::InvalidArgumentError("the RTP padding length is invalid");
    }
    payload_end -= pad;
  }
  RtpPacket packet;
  packet.marker = (datagram[1] & 0x80) != 0;
  packet.payload_type = datagram[1] & 0x7f;
  packet.sequence = static_cast<uint16_t>((datagram[2] << 8) | datagram[3]);
  packet.timestamp = ReadBigEndian32(datagram, 4);
  packet.ssrc = ReadBigEndian32(datagram, 8);
  packet.payload = datagram.subspan(header_bytes, payload_end - header_bytes);
  return packet;
}

RtpReorderer::RtpReorderer(RtpReorderOptions options) : options_(options) {}

void RtpReorderer::Reset() {
  started_ = false;
  next_ = 0;
  gap_since_ = absl::ZeroDuration();
  held_.clear();
}

void RtpReorderer::Deliver(std::span<const uint8_t> payload,
                           std::vector<uint8_t>& out) {
  out.insert(out.end(), payload.begin(), payload.end());
  ++statistics_.delivered;
}

void RtpReorderer::DrainConsecutive(absl::Duration now,
                                    std::vector<uint8_t>& out) {
  for (auto it = held_.begin(); it != held_.end() && it->first == next_;
       it = held_.begin()) {
    Deliver(it->second, out);
    held_.erase(it);
    ++next_;
  }
  gap_since_ = now;
}

void RtpReorderer::SkipToOldestHeld(absl::Duration now,
                                    std::vector<uint8_t>& out) {
  if (held_.empty()) {
    return;
  }
  statistics_.lost += held_.begin()->first - next_;
  next_ = held_.begin()->first;
  DrainConsecutive(now, out);
}

void RtpReorderer::Push(const RtpPacket& packet, absl::Duration now,
                        std::vector<uint8_t>& out) {
  if (!started_) {
    started_ = true;
    next_ = static_cast<uint64_t>(packet.sequence) + 0x10000;
    Deliver(packet.payload, out);
    ++next_;
    return;
  }
  const auto delta = static_cast<int16_t>(
      static_cast<uint16_t>(packet.sequence - static_cast<uint16_t>(next_)));
  if (delta > kMaxForwardJump || delta < -kMaxBackwardJump) {
    held_.clear();
    next_ = (next_ & ~uint64_t{0xffff}) + 0x10000 + packet.sequence;
    ++statistics_.resynchronised;
    Deliver(packet.payload, out);
    ++next_;
    return;
  }
  if (delta < 0) {
    ++statistics_.late;
    return;
  }
  const uint64_t extended = next_ + static_cast<uint64_t>(delta);
  if (delta == 0) {
    Deliver(packet.payload, out);
    ++next_;
    DrainConsecutive(now, out);
    return;
  }
  if (held_.empty()) {
    gap_since_ = now;
  }
  const bool inserted =
      held_
          .try_emplace(extended, std::vector<uint8_t>(packet.payload.begin(),
                                                      packet.payload.end()))
          .second;
  if (!inserted) {
    ++statistics_.late;
    return;
  }
  ++statistics_.reordered;
  if (held_.size() > options_.max_held_packets) {
    SkipToOldestHeld(now, out);
  }
}

void RtpReorderer::Expire(absl::Duration now, std::vector<uint8_t>& out) {
  while (!held_.empty() && now - gap_since_ >= options_.max_wait) {
    SkipToOldestHeld(now, out);
  }
}

std::optional<absl::Duration> RtpReorderer::NextDeadline() const {
  if (held_.empty()) {
    return std::nullopt;
  }
  return gap_since_ + options_.max_wait;
}

}
