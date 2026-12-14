#include "penumbra/protocol/rtp_packet.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace penumbra::protocol {
namespace {

constexpr uint8_t kRtpVersion = 2;
constexpr uint8_t kRtcpSenderReport = 200;
constexpr uint8_t kRtcpGoodbye = 203;
constexpr std::size_t kRtcpHeaderSize = 4;
constexpr std::size_t kSenderInfoSize = 20;
constexpr uint8_t kMinRtcpPacketType = 192;
constexpr uint8_t kMaxRtcpPacketType = 223;

uint16_t ReadU16(std::span<const uint8_t> bytes, std::size_t offset) {
  return static_cast<uint16_t>((bytes[offset] << 8) | bytes[offset + 1]);
}

uint32_t ReadU32(std::span<const uint8_t> bytes, std::size_t offset) {
  return (static_cast<uint32_t>(bytes[offset]) << 24) |
         (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
         (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
         static_cast<uint32_t>(bytes[offset + 3]);
}

}

std::optional<RtpPacketView> ParseRtpPacket(std::span<const uint8_t> datagram) {
  if (datagram.size() < kRtpFixedHeaderSize) {
    return std::nullopt;
  }
  const uint8_t first = datagram[0];
  if ((first >> 6) != kRtpVersion) {
    return std::nullopt;
  }
  const bool padding = (first & 0x20) != 0;
  const bool extension = (first & 0x10) != 0;
  const std::size_t csrc_count = first & 0x0F;
  std::size_t header_size = kRtpFixedHeaderSize + (csrc_count * 4);
  if (datagram.size() < header_size) {
    return std::nullopt;
  }
  if (extension) {
    if (datagram.size() < header_size + 4) {
      return std::nullopt;
    }
    const std::size_t words = ReadU16(datagram, header_size + 2);
    header_size += 4 + (words * 4);
    if (datagram.size() < header_size) {
      return std::nullopt;
    }
  }
  std::size_t end = datagram.size();
  if (padding) {
    const std::size_t padding_size = datagram[datagram.size() - 1];
    if (padding_size == 0 || padding_size > end - header_size) {
      return std::nullopt;
    }
    end -= padding_size;
  }
  RtpPacketView packet;
  packet.marker = (datagram[1] & 0x80) != 0;
  packet.payload_type = datagram[1] & 0x7F;
  packet.sequence = ReadU16(datagram, 2);
  packet.timestamp = ReadU32(datagram, 4);
  packet.ssrc = ReadU32(datagram, 8);
  packet.payload = datagram.subspan(header_size, end - header_size);
  return packet;
}

std::optional<RtcpSummary> ParseRtcpCompound(
    std::span<const uint8_t> datagram) {
  if (datagram.size() < kRtcpHeaderSize) {
    return std::nullopt;
  }
  RtcpSummary summary;
  std::size_t offset = 0;
  while (offset < datagram.size()) {
    if (datagram.size() - offset < kRtcpHeaderSize) {
      summary.truncated = true;
      break;
    }
    const uint8_t first = datagram[offset];
    const uint8_t type = datagram[offset + 1];
    if ((first >> 6) != kRtpVersion || type < kMinRtcpPacketType ||
        type > kMaxRtcpPacketType) {
      if (summary.packet_count == 0) {
        return std::nullopt;
      }
      summary.truncated = true;
      break;
    }
    const std::size_t length =
        (static_cast<std::size_t>(ReadU16(datagram, offset + 2)) + 1) * 4;
    if (length > datagram.size() - offset) {
      summary.truncated = true;
      break;
    }
    const std::span<const uint8_t> body = datagram.subspan(offset, length);
    if (type == kRtcpSenderReport &&
        length >= kRtcpHeaderSize + 4 + kSenderInfoSize) {
      RtcpSenderReport report;
      report.ssrc = ReadU32(body, 4);
      report.ntp_seconds = ReadU32(body, 8);
      report.ntp_fraction = ReadU32(body, 12);
      report.rtp_timestamp = ReadU32(body, 16);
      report.packet_count = ReadU32(body, 20);
      report.octet_count = ReadU32(body, 24);
      if (summary.sender_reports.size() < kMaxRtcpReportsPerPacket) {
        summary.sender_reports.push_back(report);
      }
    } else if (type == kRtcpGoodbye) {
      summary.goodbye = true;
    }
    ++summary.packet_count;
    offset += length;
  }
  if (summary.packet_count == 0) {
    return std::nullopt;
  }
  return summary;
}

}
